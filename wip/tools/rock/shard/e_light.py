def edit(p,pairs):
    t=open(p,encoding='utf-8',newline='').read(); nl='\r\n' if '\r\n' in t else '\n'
    for a,b in pairs:
        a=a.replace('\n',nl); b=b.replace('\n',nl)
        assert t.count(a)==1,(p,t.count(a),a); t=t.replace(a,b)
    open(p,'w',encoding='utf-8',newline='').write(t)
edit('CaveMesh.cpp',[
("// Regularization is useful on folded surfaces but preserves a dense grid\n",
"""// Light belongs to the side a triangle shows. Where the rock is thinner than its cells a point can carry the light of the
// other side. Such a corner gets the light of its triangle, on a copy of the point.
size_t FaceLight(MeshData& mesh)
{
  size_t turned=0;
  auto& at=mesh.vertices;
  for (size_t k=0;k+2<mesh.indices.size();k+=3) {
    const auto a=at[mesh.indices[k]].position, b=at[mesh.indices[k+1]].position, c=at[mesh.indices[k+2]].position;
    const auto face=glm::cross(b-a,c-a);
    const float length=glm::length(face);
    if (!(length>1e-9f)) continue;
    for (int e=0;e<3;++e) {
      auto& i=mesh.indices[k+e];
      if (glm::dot(face,at[i].normal)>=0) continue;
      auto own=at[i];
      own.normal=face/length;
      i=uint32_t(at.size());
      at.push_back(own);
      ++turned;
    }
  }
  return turned;
}

// Regularization is useful on folded surfaces but preserves a dense grid
"""),
("    if (turn) { // the simplifier is done with the seams\n","    if (!std::getenv(\"CL_OLD\") && !std::getenv(\"CL_NOFACE\")) FaceLight(mesh);\n    if (turn) { // the simplifier is done with the seams\n"),
])
t=open('AdaptiveTerrain.h',encoding='utf-8',newline='').read()
a="if (std::max({size.x,size.y,size.z})>most*v ||"; assert t.count(a)==1
t=t.replace(a,"if (std::min({size.x,size.y,size.z})>most*v ||"); open('AdaptiveTerrain.h','w',encoding='utf-8',newline='').write(t)
