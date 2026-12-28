// Included inside Brush.cpp's private namespace. Keep the unmodified
// intersection lines for editing even when a bevel removes an edge.
bool JoinCut(CutEdge& dst, const CutEdge& src)
{
  if (dst.owner != src.owner || dst.other != src.other || dst.concave != src.concave ||
      glm::dot(dst.sideA,src.sideA) < .99999f || glm::dot(dst.sideB,src.sideB) < .99999f)
    return false;
  if (glm::distance(dst.b,src.a) < .0001f) dst.b = src.b;
  else if (glm::distance(dst.a,src.b) < .0001f) dst.a = src.a;
  else return false;
  return true;
}

void FindCuts(BrushIsland& island, const manifold::MeshGL64& mesh, const std::map<uint32_t,uint32_t>& owners)
{
  if (mesh.numProp != 3 || !mesh.mergeFromVert.empty()) { island.cutsLimited = true; return; }
  auto position = [&](size_t i) {
    const auto* p = &mesh.vertProperties[3*i];
    return glm::dvec3(p[0],p[1],p[2]);
  };
  struct HalfEdge { uint32_t owner; glm::dvec3 normal; };
  std::unordered_map<uint64_t,HalfEdge> edges;
  for (size_t r = 0; r < mesh.runOriginalID.size(); ++r) {
    const auto owner = owners.at(mesh.runOriginalID[r]);
    for (size_t i = mesh.runIndex[r]; i < mesh.runIndex[r+1]; i += 3) {
      const auto* tri = &mesh.triVerts[i];
      const auto p = position(tri[0]);
      const auto cross = glm::cross(position(tri[1])-p, position(tri[2])-p);
      if (glm::length(cross) < 1.e-12) continue;
      const auto normal = glm::normalize(cross);
      for (int k = 0; k < 3; ++k) {
        const auto u = tri[k], v = tri[(k+1)%3];
        const auto key = (std::min(u,v) << 32) | std::max(u,v);
        auto [it, inserted] = edges.try_emplace(key, HalfEdge{owner,normal});
        if (inserted) continue;
        const auto other = it->second;
        edges.erase(it);
        // The cuts of the rock have no bevels of their own.
        if (other.owner == owner || ((owner | other.owner) & kOtherSide) || std::abs(glm::dot(normal,other.normal)) > .9999) continue;
        auto a = position(u), b = position(v);
        if (glm::distance(a,b) < .001) continue;
        const auto t = glm::normalize(b-a);
        auto sideA = glm::cross(normal,t), sideB = glm::cross(t,other.normal);
        const bool concave = glm::dot(sideA,other.normal) > 0;
        if (owner > other.owner) { std::swap(a,b); std::swap(sideA,sideB); }
        CutEdge cut{std::min(owner,other.owner), std::max(owner,other.owner),
                    glm::vec3(a),glm::vec3(b),glm::vec3(sideA),glm::vec3(sideB),concave,0};
        // Triangle splits do not create separate selectable edges.
        for (size_t j = 0; j < island.cuts.size();) {
          if (JoinCut(cut,island.cuts[j])) {
            island.cuts[j] = island.cuts.back();
            island.cuts.pop_back();
            j = 0;
          } else ++j;
        }
        if (island.cuts.size() >= 256) { island.cutsLimited = true; return; }
        island.cuts.push_back(cut);
      }
    }
  }
}

// The fillet is concave in the cutter's cross section, so a convex hull
// would replace the arc with its chord. Extrude in the actual face basis.
Manifold CutWedge(const CutEdge& edge, float lo, float hi, float width, int segments)
{
  const auto axis = glm::normalize(edge.b-edge.a);
  const int n = BevelSegments(segments);
  if (n > 1) {
    manifold::SimplePolygon section{{-1.,-1.}};
    const auto cosine = glm::dot(edge.sideA,edge.sideB);
    for (int i=0; i<=n; ++i) {
      const auto p = TurnWeights(i,n,cosine);
      section.push_back({p.x,p.y});
    }
    auto column = [](glm::vec3 v){return manifold::vec3(v.x,v.y,v.z);};
    auto wedge = Manifold::Extrude({section},hi-lo).Transform({
        column(width*edge.sideA),column(width*edge.sideB),column(axis),column(edge.a+lo*axis)}).AsOriginal();
    if (wedge.Status()==Manifold::Error::NoError && !wedge.IsEmpty()) return wedge;
  }
  std::vector<manifold::vec3> points;
  for (float t : {lo,hi}) {
    const auto p = edge.a + t * axis;
    for (auto offset : {edge.sideA, edge.sideB, -(edge.sideA+edge.sideB)}) {
      const auto q = p + width * offset;
      points.emplace_back(q.x,q.y,q.z);
    }
  }
  return Manifold::Hull(points).AsOriginal();
}

void ApplyCutBevels(BrushIsland& island, Manifold& world, std::map<uint32_t,uint32_t>& owners)
{
  // Do not allocate an unbounded half-edge table on a complex island.
  if (world.NumTri() > 32768) { island.cutsLimited = true; return; }
  FindCuts(island,world.GetMeshGL64(),owners);
  std::map<uint32_t,const Object*> byId;
  for (const auto& object : island.inputs) byId[object.id] = &object;
  size_t applied = 0;
  for (auto& edge : island.cuts) {
    const auto& owner = *byId.at(edge.owner);
    const auto& peer = *byId.at(edge.other);
    const auto extent = glm::min(BrushSize(owner),BrushSize(peer));
    edge.limit = .45f * std::min({glm::distance(edge.a,edge.b),extent.x,extent.y,extent.z});
    const auto local = glm::transpose(RotationMatrix(owner.transform.rotationDeg));
    const auto a = local * (edge.a-owner.transform.position), b = local * (edge.b-owner.transform.position);
    for (const auto& cut : owner.cutBevels.entries) {
      if (!MatchesCut(cut,edge.other,a,b)) continue;
      const float w = BevelWidth(cut.width,edge.limit);
      if (!w) continue;
      if (applied >= 64) { island.cutsLimited = true; break; }
      // Restrict a split edge to the authored interval. Both inward directions
      // come from the actual adjacent triangles, including subtractive faces.
      const auto dir = glm::normalize(b-a);
      float lo = glm::dot(cut.a-a,dir), hi = glm::dot(cut.b-a,dir);
      if (lo > hi) std::swap(lo,hi);
      auto wedge = CutWedge(edge,std::max(lo,0.f),std::min(hi,glm::length(b-a)),w,cut.segments);
      if (wedge.Status() != Manifold::Error::NoError || wedge.IsEmpty()) continue;
      auto result = edge.concave ? world + wedge : world - wedge;
      if (result.Status() != Manifold::Error::NoError || result.IsEmpty() || result.NumTri() > 65536) {
        island.cutsLimited = true;
        continue;
      }
      owners.emplace(wedge.OriginalID(),owner.id);
      world = std::move(result);
      ++applied;
      break;
    }
  }
}
