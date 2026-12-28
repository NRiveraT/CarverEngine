#include "CaveMesh.h"
#include "AdaptiveTerrain.h"
#include "DualContour.h"

#include <carver/Exterior.h>
#include <carver/PassageGeometry.h>

#include <TaskScheduler.h>
#include <meshoptimizer.h>
#include <SDL3/SDL_cpuinfo.h>
#include <engine/scene/LightSeams.h>
#include <engine/scene/TerrainCoverage.h>
#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <atomic>
#include <bit>
#include <exception>
#include <mutex>
#include <random>
#include <stdexcept>
#include <cmath>
#include <unordered_set>

namespace cave::carver {
namespace {

using Clock = std::chrono::steady_clock;
double Ms(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); }

constexpr int kS = kChunkCells + 2;  // samples per axis: global c*32-1 .. c*32+32
constexpr int kC = kChunkCells + 1;  // cells per axis
inline int SIdx(int i, int j, int k) { return (k * kS + j) * kS + i; }
inline int CIdx(int i, int j, int k) { return (k * kC + j) * kC + i; }

constexpr int kCorner[8][3] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0}, {0, 0, 1}, {1, 0, 1}, {0, 1, 1}, {1, 1, 1}};
constexpr int kEdge[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};

// Prefer the diagonal with the better worst triangle. A projected fold
// loses to either valid split, regardless of the length of the diagonal.
float TriangleQuality(glm::vec3 a, glm::vec3 b, glm::vec3 c, int axis, bool reverse)
{
  const auto ab=b-a, ac=c-a, bc=c-b;
  const auto cross=glm::cross(ab,ac);
  const float sum=glm::dot(ab,ab)+glm::dot(ac,ac)+glm::dot(bc,bc);
  if (sum<=0) return 0;
  const float score=glm::dot(cross,cross)/(sum*sum);
  return (reverse ? -cross[axis] : cross[axis]) < 0 ? -score : score;
}

constexpr size_t kMaxCollisionIndices = 4096 * 3;

// Runs work(from, to) over all items in pieces that do not depend on each other, on every thread that is free. The pieces
// are the same for any number of threads, so the chunk is too.
struct Pieces {
  const ChunkHelp& help;
  template <class Work> void operator()(size_t count, size_t piece, const Work& work) const
  {
    const auto pieces=uint32_t((count+piece-1)/piece);
    const auto run=[&](uint32_t i) { if (!help.Stopped()) work(i*piece,std::min(count,(i+1)*piece)); };
    if (!help.scheduler || pieces<2) {
      for (uint32_t i=0;i<pieces;++i) run(i);
      return;
    }
    const Near* near=Near::current;
    std::exception_ptr error;
    std::mutex lock;
    enki::TaskSet set(pieces,[&](enki::TaskSetPartition range,uint32_t) {
      struct Here { const Near* old=Near::current; ~Here() { Near::current=old; } } here;
      Near::current=near;
      try { for (uint32_t i=range.start;i<range.end;++i) run(i); }
      catch (...) { std::lock_guard hold(lock); error=std::current_exception(); }
    });
    set.m_Priority=enki::TASK_PRIORITY_HIGH;
    help.scheduler->AddTaskSetToPipe(&set);
    // Only pieces while waiting. Whole chunks have a lower priority: one of them would hold this chunk up.
    help.scheduler->WaitforTask(&set,enki::TASK_PRIORITY_HIGH);
    if (error) std::rethrow_exception(error);
  }
};

// Position error alone is a poor proxy for shading error. A thin fillet
// can fit within the tolerance while its normals turn through a right
// angle. Preserve the sampled profile where a single grid edge already
// spans more than 15 degrees. Use the same positions and field normals
// on both sides of a chunk seam.
// "exact": the mesh has points on its edges, each side with its own light.
size_t SimplifySurface(const MeshData& mesh, uint32_t* dst, float error, unsigned options,
                       const std::vector<unsigned char>& sculptLocks, bool exact)
{
  const auto& vertices=mesh.vertices;
  const auto& src=mesh.indices;
  if (exact) {
    // The light is part of the shape. Its copies along an edge make a seam, which the simplifier only shortens.
    auto lock=TerrainCoverageLocks(mesh,src);
    lock.resize(vertices.size());
    for (size_t i=0;i<sculptLocks.size();++i) lock[i]|=sculptLocks[i];
    const float* at=&vertices.front().position.x;
    constexpr float light=64; // metres that a whole unit of normal is worth
    const float w=light/meshopt_simplifyScale(at,vertices.size(),sizeof(Vertex));
    const float weights[3]={w,w,w};
    size_t n=0;
    for (int round=0;round<4;++round) {
      n=meshopt_simplifyWithAttributes(dst,src.data(),src.size(),at,vertices.size(),sizeof(Vertex),
          &vertices.front().normal.x,sizeof(Vertex),weights,3,lock.data(),0,error,options,nullptr);
      if (LockFolds(vertices,src,{dst,n},lock).empty()) break;
    }
    return n;
  }
  std::vector<unsigned char> lock(vertices.size());
  // A sculpt may be smaller than the global error target. Keep the
  // edited leaves through simplification. ReducePlanes can still remove
  // coplanar interiors afterwards without changing the silhouette.
  const bool edited=std::any_of(sculptLocks.begin(),sculptLocks.end(),[](auto b){return b!=0;});
  if (edited) lock=sculptLocks;
  bool bent=edited,hasGradient=false;
  for (size_t i=0;i<src.size();i+=3) {
    for (unsigned k=0;k<3;++k) {
      const auto a=src[i+k], b=src[i+(k+1)%3];
      const bool gradient=vertices[a].texcoord!=vertices[b].texcoord;
      hasGradient|=gradient;
      if (gradient || glm::dot(vertices[a].normal,vertices[b].normal)<.965926f) {
        lock[a]=lock[b]=meshopt_SimplifyVertex_Lock;
        bent=true;
      }
    }
  }
  const auto* positions=&vertices.front().position.x;
  if (bent) {
    const size_t n=meshopt_simplifyWithAttributes(dst,src.data(),src.size(),positions,vertices.size(),
        sizeof(Vertex),nullptr,0,nullptr,0,lock.data(),0,error,options,nullptr);
    // Do not push a previously reducible chunk past the collision
    // simplifier's input ceiling on densely folded surfaces.
    if (n<=2*kMaxCollisionIndices) return n;
    if (hasGradient || edited) {
      // Retry without curvature locks, retaining all material boundaries
      // and the edited surface. Collision may reuse the render indices.
      lock=TerrainCoverageLocks(mesh,src);
      if (edited) {
        lock.resize(vertices.size());
        for (size_t i=0;i<lock.size();++i) lock[i]|=sculptLocks[i];
      }
      return meshopt_simplifyWithAttributes(dst,src.data(),src.size(),positions,vertices.size(),
          sizeof(Vertex),nullptr,0,nullptr,0,lock.data(),0,error,options,nullptr);
    }
  }
  return meshopt_simplify(dst,src.data(),src.size(),positions,vertices.size(),sizeof(Vertex),0,error,options,nullptr);
}

// Regularization is useful on folded surfaces but preserves a dense grid
// even on flat floors. A second pass only removes planar interiors. A
// small regularizer keeps the new diagonals local for centroid painting.
// Lock any vertex whose one-ring includes a crease or a change of slope.
void ReducePlanes(ChunkMesh& chunk,float voxel,std::vector<uint32_t>& scratch)
{
  auto& mesh=chunk.mesh;
  if (mesh.indices.size()<96) return;
  std::vector<unsigned char> lock(mesh.vertices.size());
  for (size_t i=0;i<mesh.indices.size();i+=3) {
    for (int e=0;e<3;++e) {
      const auto a=mesh.indices[i+e], b=mesh.indices[i+(e+1)%3];
      const auto& u=mesh.vertices[a];
      const auto& w=mesh.vertices[b];
      const auto delta=w.position-u.position;
      if (u.texcoord!=w.texcoord || glm::dot(u.normal,w.normal)<.99999f ||
          std::abs(glm::dot(delta,u.normal))>voxel*.0001f ||
          std::abs(glm::dot(delta,w.normal))>voxel*.0001f)
        lock[a]=lock[b]=meshopt_SimplifyVertex_Lock;
    }
  }
  if (std::count(lock.begin(),lock.end(),0)<16) return;
  // Treat each material as an open mesh. LockBorder now protects both
  // the chunk seam and the two sides of every material boundary.
  scratch.resize(mesh.indices.size());
  size_t written=0;
  auto append=[&](size_t first,size_t count) {
    const auto* src=mesh.indices.data()+first;
    auto* dst=scratch.data()+written;
    size_t n=0;
    if (count>=96) {
      const unsigned options=meshopt_SimplifyLockBorder|meshopt_SimplifyErrorAbsolute|
                             meshopt_SimplifyRegularizeLight|meshopt_SimplifySparse;
      n=meshopt_simplifyWithAttributes(dst,src,count,&mesh.vertices.front().position.x,
          mesh.vertices.size(),sizeof(Vertex),nullptr,0,nullptr,0,lock.data(),0,voxel*.23f,options,nullptr);
    }
    if (!n || n%3 || n>=count) {
      std::copy_n(src,count,dst);
      n=count;
    }
    written+=n;
  };
  if (chunk.terrainSlots.empty()) append(0,mesh.indices.size());
  for (auto& run:chunk.terrainSlots) {
    const auto start=written;
    append(run.first,run.count);
    run.first=uint32_t(start);
    run.count=uint32_t(written-start);
  }
  if (written<mesh.indices.size()) mesh.indices.assign(scratch.begin(),scratch.begin()+written);
}

// One bounded attempt per changed chunk, on the existing meshing worker.
// Never relax the error budget to hit the target. Curved surfaces and cutouts
// that fail the field check retain the original collision topology.
void BuildCollision(ChunkMesh& chunk,const CaveSdf& sdf,float voxel,const Pieces& pieces)
{
  const auto& mesh=chunk.mesh;
  const auto& verts=mesh.vertices;
  const float tolerance=std::min(.02f,voxel*.08f);
  const size_t target=mesh.indices.size()/6*3;
  if (target>=24 && target<=kMaxCollisionIndices) {
    float error=0;
    std::vector<uint32_t> reduced(mesh.indices.size());
    const auto n=meshopt_simplify(reduced.data(),mesh.indices.data(),mesh.indices.size(),
        &verts.front().position.x,verts.size(),sizeof(Vertex),target,tolerance,
        meshopt_SimplifyLockBorder|meshopt_SimplifyErrorAbsolute,&error);
    bool valid=n && n%3==0 && n<mesh.indices.size() && n<=kMaxCollisionIndices &&
               std::isfinite(error) && error<=tolerance;
    std::atomic<bool> fits{valid};
    if (valid) pieces(n/3,64,[&](size_t from,size_t to) {
      for (size_t i=from;fits && i<to;++i) {
        auto a=reduced[3*i], b=reduced[3*i+1], c=reduced[3*i+2];
        if (std::max({a,b,c})>=verts.size()) { fits=false; break; }
        const auto x=verts[a].position, y=verts[b].position, z=verts[c].position;
        const auto face=glm::cross(y-x,z-x);
        if (!(glm::dot(face,verts[a].normal)>0 && glm::dot(face,verts[b].normal)>0 &&
              glm::dot(face,verts[c].normal)>0)) { fits=false; break; }
        for (auto p : {(x+y+z)/3.f,(x+y)*.5f,(y+z)*.5f,(z+x)*.5f})
          if (!(std::abs(sdf.Eval(p))<=tolerance)) { fits=false; break; }
      }
    });
    if (fits) chunk.collisionIndices.assign(reduced.begin(),reduced.begin()+n);
  }

  chunk.collisionHash=CollisionFingerprint(chunk);
}

}  // namespace

uint64_t CollisionFingerprint(const ChunkMesh& chunk)
{
  // Hash position bits and topology, excluding normals and material names.
  uint64_t h=1469598103934665603ull;
  auto add=[&](uint32_t word){h=(h^word)*1099511628211ull;};
  for (const auto& v:chunk.mesh.vertices)
    for (int axis=0;axis<3;++axis) add(std::bit_cast<uint32_t>(v.position[axis]));
  for (auto index:chunk.CollisionIndices()) add(index);
  return h ? h : 1;
}

Aabb ChunkBounds(const ChunkKey& key, float v)
{
  const glm::vec3 lo = glm::vec3(key.x, key.y, key.z) * static_cast<float>(kChunkCells) * v;
  return {lo, lo + glm::vec3(static_cast<float>(kChunkCells) * v)};
}

// Group by base slot once after simplification. Raster and bake use the same
// bounded ranges. Paint stamps can still override the result.
static void AssignTerrainSlots(const CaveSdf& sdf, ChunkMesh& chunk, const Pieces& pieces)
{
  if (!sdf.HasMaterials()) return;
  auto& m = chunk.mesh;
  std::vector<const std::string*> found(m.indices.size() / 3);
  pieces(found.size(), 64, [&](size_t from, size_t to) {
    for (size_t t = from; t < to; ++t) {
      const auto a = m.vertices[m.indices[3 * t]].position;
      const auto b = m.vertices[m.indices[3 * t + 1]].position;
      const auto c = m.vertices[m.indices[3 * t + 2]].position;
      found[t] = &sdf.TerrainMaterial((a + b + c) / 3.f);
    }
  });
  if (pieces.help.Stopped()) return;
  std::map<std::string, std::vector<uint32_t>> groups;
  for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
    auto& list = groups[*found[i / 3]];
    list.insert(list.end(), m.indices.begin() + i, m.indices.begin() + i + 3);
  }
  if (groups.size() == 1 && groups.begin()->first.empty()) return;
  m.indices.clear();
  for (const auto& [material, list] : groups) {
    chunk.terrainSlots.push_back({uint32_t(m.indices.size()), uint32_t(list.size()), material});
    m.indices.insert(m.indices.end(), list.begin(), list.end());
  }
}

// A continuous field in world space, sampled before simplification. Holding
// the same stencil at duplicated seam vertices also works across detail tiers.
// Texture coordinates are otherwise unused on generated triplanar rock.
// "exact": points on true edges, or none. Where two materials meet at an edge the line follows the edge: a sample with another
// material counts only if it lies on the same surface as the point. All are read just inside the rock, so each side knows its own.
static void AssignCoverage(const CaveSdf& sdf,ChunkMesh& chunk,const Aabb& box,float width,const PaintField* paint,const std::vector<unsigned char>& exact,float voxel,const Pieces& pieces)
{
  if (!(width>0)) return;
  const bool painted=paint && !paint->Stamps().empty() &&
    std::any_of(paint->Stamps().begin(),paint->Stamps().end(),[&](const auto& s){return box.Distance(s.center)<=s.radius;});
  const auto padded=box.Inflated(width);
  const bool assigned=sdf.HasMaterials(padded);
  if (!painted && !assigned) return;
  auto& palette=chunk.palette;
  const float inside=.04f*voxel;
  // First what every point is made of. Then the palette, in the order of the points: it must not depend on the threads.
  auto& vertices=chunk.mesh.vertices;
  std::vector<std::vector<std::pair<std::string,float>>> parts(vertices.size());
  pieces(vertices.size(),64,[&](size_t from,size_t to) {
   for (size_t x=from;x<to;++x) {
    const auto& v=vertices[x];
    const auto add=[&](const std::string& name,float w) { if (w>0 && !name.empty()) parts[x].emplace_back(name,w); };
    // Paint composites from the top down. Apply its remaining transparency
    // to every contributing terrain layer, including the default rock.
    float remaining=1;
    if (painted) {
      auto layers=paint->Sample(v.position,v.normal,"");
      remaining=layers.at("");
      for (const auto& [name,w]:layers) add(name,w);
    }
    if (assigned && remaining>0) {
      const auto n=glm::dot(v.normal,v.normal)>1e-12f ? glm::normalize(v.normal) : glm::vec3(0,1,0);
      const auto axis=std::abs(n.y)>.85f ? glm::vec3(1,0,0) : glm::vec3(0,1,0);
      const auto u=glm::normalize(glm::cross(n,axis))*(.45f*width);
      const auto t=glm::cross(n,u);
      // A tent filter in the surface tangent plane. No screen derivatives
      // or triangle centres enter the edge position.
      const bool drawn=!exact.empty() && exact[x];
      const auto in=drawn ? inside*n : glm::vec3(0);
      const auto most=[](const CaveSdf::MaterialShares& s) {
        return *std::max_element(s.begin(),s.end(),[](const auto& a,const auto& b){return a.second<b.second;})->first;
      };
      CaveSdf::MaterialShares at[9];
      float share[9], sum=0;
      sdf.TerrainMaterials(v.position-in,at[4]);
      const auto own=most(at[4]);
      for (int k=0;k<9;++k) {
        const int i=k/3-1, j=k%3-1;
        share[k]=float((i?1:2)*(j?1:2))/16.f;
        if (k!=4) {
          const auto off=float(i)*u+float(j)*t;
          sdf.TerrainMaterials(v.position+off-in,at[k]);
          if (drawn && most(at[k])!=own) {
            const auto p=v.position+off;
            const auto g=sdf.Gradient(p,.04f*voxel);
            if (std::abs(sdf.Eval(p))>.15f*glm::length(off) || glm::dot(-g,n)<.8f*glm::length(g)) share[k]=0;
          }
        }
        sum+=share[k];
      }
      for (int k=0;k<9;++k) if (share[k]>0)
        for (const auto& [name,part]:at[k]) add(*name,remaining*part*share[k]/sum);
    }
   }
  });
  for (size_t x=0;x<vertices.size();++x) {
    glm::vec2 weights(0);
    for (const auto& [name,w]:parts[x]) {
      const int index=palette.Index(name);
      if (index>=0) weights[index]+=w;
    }
    if (palette.overflow) break;
    // Match the compact eight-bit coverage in lighting pages exactly.
    weights=glm::round(glm::clamp(weights,0.f,1.f)*255.f);
    // Resolve a half-byte tie by material name, independent of the order
    // in which the two chunks discovered their local palette.
    if (!palette.names[1].empty() && palette.names[1]<palette.names[0])
      weights.x=std::min(weights.x,255.f-weights.y);
    else weights.y=std::min(weights.y,255.f-weights.x);
    vertices[x].texcoord=glm::packHalf2x16(weights/255.f);
  }
  if (palette.overflow) {
    // Use the existing explicit ranges intact if this tile is too diverse.
    for (auto& v:chunk.mesh.vertices) v.texcoord=0;
  } else if (!palette.names[1].empty() && palette.names[1]<palette.names[0]) {
    std::swap(palette.names[0],palette.names[1]);
    for (auto& v:chunk.mesh.vertices) v.texcoord=(v.texcoord<<16)|(v.texcoord>>16);
  }
}

ChunkMesh BuildChunk(const CaveSdf& sdf, const CarverParams& params, const ChunkKey& key, RegenStats* stats, bool keepDebug,
                     bool cullBricks, bool allowRefinement,const PaintField* paint,bool buildCollision,const ChunkHelp& help)
{
  const Pieces pieces{help};
  const float v = params.voxelSize;
  const glm::ivec3 base = glm::ivec3(key.x, key.y, key.z) * kChunkCells - glm::ivec3(1);
  auto worldOf = [&](int i, int j, int k) { return glm::vec3(base + glm::ivec3(i, j, k)) * v; };
  ChunkMesh out;
  // Materials are read across their transition as well. CaveMesher::Prepare widens the edits by the same two distances.
  const float across = sdf.HasMaterials() ? params.materialTransition : 0.f;
  Near near = sdf.NearBox(Aabb{worldOf(0,0,0), worldOf(kS-1,kS-1,kS-1)}.Inflated(Near::reach*v+across), 20.f*v);
  struct Reset { const Near* old = Near::current; ~Reset() { Near::current = old; } } reset;
  Near::current = &near;
  const terrain_detail::BrickMask detail(allowRefinement ? &sdf : nullptr,key,v);
  using Detail=terrain_detail::Lattice;
  const float surfaceStep=detail.quarterActive ? .25f*v : detail.active ? .5f*v : v;
  // Neither a steep landmass nor constrained transition samples obey the
  // unit-distance bound. Never fill a detail brick with its centre value.
  cullBricks=cullBricks && !detail.active;

  // 1. Sample, brick by brick; far bricks are filled with their centre value.
  const auto t0 = Clock::now();
  auto finish = [&]() { out.buildMs = Ms(t0, Clock::now()); };
  std::vector<float> d(kS * kS * kS);
  uint64_t evaluated = 0;
  // A filled sample must never be a corner of a cell the surface crosses
  // (every such corner is within one cell diagonal, sqrt(3) v, of the surface):
  // bricks are chunk-local, so a filled corner would make neighbouring chunks
  // compute different border vertices and crack.
  // Plus whatever the elements here may overestimate (wall path sections).
  const Aabb chunkSamples{worldOf(0, 0, 0), worldOf(kS - 1, kS - 1, kS - 1)};
  const float margin = 2.0f * v + params.noiseAmp + sdf.ExtraCullMargin(chunkSamples);
  for (int bk = 0; bk < kS; bk += kBrick)
    for (int bj = 0; bj < kS; bj += kBrick)
      for (int bi = 0; bi < kS; bi += kBrick) {
        const int ni = std::min(kBrick, kS - bi), nj = std::min(kBrick, kS - bj), nk = std::min(kBrick, kS - bk);
        const glm::vec3 lo = worldOf(bi, bj, bk), hi = worldOf(bi + ni - 1, bj + nj - 1, bk + nk - 1);
        const float dc = sdf.Eval((lo + hi) * 0.5f);
        ++evaluated;
        const bool far = cullBricks && std::abs(dc) > 0.5f * glm::length(hi - lo) + margin;
        for (int k = bk; k < bk + nk; ++k)
          for (int j = bj; j < bj + nj; ++j)
            for (int i = bi; i < bi + ni; ++i) d[SIdx(i, j, k)] = far ? dc : sdf.Eval(worldOf(i, j, k));
        if (far) {
          ++out.bricksSkipped;
        } else {
          ++out.bricksEvaluated;
          evaluated += static_cast<uint64_t>(ni) * nj * nk;
          if (keepDebug) out.evaluatedBricks.push_back({lo, hi});
        }
      }
  const auto t1 = Clock::now();
  if (stats) {
    stats->sdfMs += Ms(t0, t1);
    stats->samplesEvaluated += evaluated;
  }
  bool anyOpen = false, anyRock = false;
  for (float x : d) (x < 0.0f ? anyOpen : anyRock) = true;
  if (!detail.active && (!anyOpen || !anyRock)) {
    finish();
    return out;
  }

  std::unique_ptr<Detail> fine;
  if (detail.active) fine=std::make_unique<Detail>(detail,sdf,d,base,v);

  // 2. One vertex per crossing leaf. Both tiers use the same solver. The
  // parent of a split cell is never emitted as overlapping render geometry.
  // First the cells are listed, then everything that reads the field is done for many of them at once.
  std::vector<int> cellVertex(kC * kC * kC, -1);
  MeshData& mesh = out.mesh;
  std::vector<unsigned char> sculptLocks;
  // A place where the surface crosses an edge of the grid. Up to four cells share it.
  struct Crossing {
    glm::vec3 from, to;
    float a, b;          // the samples at both ends
    glm::vec3 p, n;      // where the field itself crosses, and the way out of the rock there
    glm::vec3 at;        // a place on the side of the rock that p belongs to
    bool plane;          // not on an edge
    RockEdge edge;
  };
  struct Cell {
    glm::vec3 lo;
    float step;
    int count=0;
    unsigned char edge[12];
    float t[12];         // where a straight line between the samples crosses
    int crossing[12];
    bool exact=false;
    float blur=0;        // how much the light flows around a rounded edge
    float turn=0;        // see CellPlanes
  };
  std::vector<Crossing> crossings;
  std::vector<Cell> cells;
  std::unordered_map<uint32_t,int> crossingAt;
  // Rock without exact edges keeps the average of the crossings, as it always had.
  const bool exact=sdf.ExactIn(chunkSamples);
  if (exact) crossingAt.reserve(6000);
  // An edge of the grid by its lower end in quarter cells, its direction and its length.
  const auto edgeKey=[](glm::ivec3 at,int axis,int level) { return uint32_t(at.x)|uint32_t(at.y)<<8|uint32_t(at.z)<<16|uint32_t(axis)<<24|uint32_t(level)<<26; };
  auto makeVertex = [&](glm::ivec3 at, int level, glm::vec3 cellMin, float step, const float (&cd)[8], bool edited) -> int {
    int mask=0;
    for (int c=0;c<8;++c) if (cd[c]<0) mask|=1<<c;
    if (mask==0 || mask==255) return -1;
    if (fine && mesh.vertices.size()>=Detail::maxVertices) throw terrain_detail::Limit{};
    Cell cell;
    cell.lo=cellMin;
    cell.step=step;
    for (int e=0;e<12;++e) {
      const float a=cd[kEdge[e][0]], b=cd[kEdge[e][1]];
      if ((a<0)==(b<0)) continue;
      if (exact) {
        const auto& corner=kCorner[kEdge[e][0]];
        const auto start=at+glm::ivec3(corner[0],corner[1],corner[2])*(4>>level);
        const auto [found,fresh]=crossingAt.try_emplace(edgeKey(start,e/4,level),int(crossings.size()));
        if (fresh) {
          auto end=start;
          end[e/4]+=4>>level;
          crossings.push_back({glm::vec3(4*base+start)*(.25f*v),glm::vec3(4*base+end)*(.25f*v),a,b,{},{},{},true,{}});
        }
        cell.crossing[cell.count]=found->second;
      }
      cell.t[cell.count]=a/(a-b);
      cell.edge[cell.count++]=static_cast<unsigned char>(e);
    }
    cells.push_back(cell);
    mesh.vertices.push_back({});
    if (params.simplify && detail.hasSculptMask)
      sculptLocks.push_back(edited ? meshopt_SimplifyVertex_Lock : 0);
    return static_cast<int>(mesh.vertices.size())-1;
  };

  auto splitHalf=[&](glm::ivec3 child) -> int {
    ++fine->subdivided;
    Detail::Patch patch;
    float values[27];
    for (int z=0;z<=2;++z) for (int y=0;y<=2;++y) for (int x=0;x<=2;++x) {
      const glm::ivec3 offset(x,y,z);
      const int at=Detail::Patch::Corner(offset);
      values[at]=fine->QuarterGet(child*2+offset);
      if (values[at]<0) patch.open|=1u<<at;
    }
    if (patch.open==0 || patch.open==((1u<<27)-1)) return -1;
    if (fine->patches.size()>=Detail::maxPatches) throw terrain_detail::Limit{};
    for (int i=0;i<8;++i) {
      const glm::ivec3 offset(kCorner[i][0],kCorner[i][1],kCorner[i][2]);
      float corners[8];
      for (int j=0;j<8;++j) {
        const glm::ivec3 c(kCorner[j][0],kCorner[j][1],kCorner[j][2]);
        corners[j]=values[Detail::Patch::Corner(offset+c)];
      }
      const auto point=glm::vec3((fine->base+child)*2+offset)*(.25f*v);
      patch.vertex[i]=makeVertex(child*2+offset,2,point,.25f*v,corners,true);
    }
    const int handle=-2-int(fine->patches.size());
    fine->patches.push_back(patch);
    return handle;
  };

  for (int k=0;k<kC;++k)
    for (int j=0;j<kC;++j)
      for (int i=0;i<kC;++i) {
        float cd[8];
        const glm::ivec3 parent(i,j,k);
        if (fine && detail.Split(parent)) {
          ++fine->subdivided;
          const bool edited=detail.Edited(parent);
          for (const auto& sub:kCorner) {
            const auto child=parent*2+glm::ivec3(sub[0],sub[1],sub[2]);
            if (detail.Quarter(parent)) {
              fine->vertices[Detail::Cell(child)]=splitHalf(child);
              continue;
            }
            for (int c=0;c<8;++c)
              cd[c]=fine->Get(child+glm::ivec3(kCorner[c][0],kCorner[c][1],kCorner[c][2]));
            fine->vertices[Detail::Cell(child)]=makeVertex(child*2,1,fine->World(child),fine->step,cd,edited);
          }
        } else {
          for (int c=0;c<8;++c) cd[c]=d[SIdx(i+kCorner[c][0],j+kCorner[c][1],k+kCorner[c][2])];
          cellVertex[CIdx(i,j,k)]=makeVertex(parent*4,0,worldOf(i,j,k),v,cd,false);
        }
      }
  if (fine && stats) {
    stats->refinedCells+=fine->subdivided;
    stats->samplesEvaluated+=fine->evaluated;
  }

  // Everything from here on reads beside the surface.
  sdf.Divide(near, 4.f*v, std::max(4.f*v, params.materialTransition));
  // The slope at a place whose value is f. Beside an edge the four reads lie on two sides, which their mean gives away:
  // then closer to the point. False where even that is not on one side.
  const auto slope=[&](glm::vec3 p,float f,float step,glm::vec3& g) {
    for (const float reach:{.02f,.005f,.0012f}) {
      float mean=0;
      g=sdf.Slope(p,reach*step,&mean);
      if (std::abs(mean-f)<.04f*reach*step) return true;
    }
    return false;
  };
  struct ThinIsSharp {
    explicit ThinIsSharp(float step) { Rounding::narrow=step; }
    ~ThinIsSharp() { Rounding::narrow=0; }
  };
  pieces(crossings.size(),64,[&](size_t from,size_t to) {
    for (size_t i=from;i<to;++i) {
      auto& c=crossings[i];
      const float step=glm::distance(c.from,c.to);
      const auto at=[&](float t) { return c.from+(c.to-c.from)*t; };
      float t=c.a/(c.a-c.b);
      c.edge=sdf.EdgeAt(at(t));
      // The field may bend between the two samples: at an edge the straight line between them misses the surface.
      const float line=t, close=.001f*step;
      float lo=0, hi=1, flo=c.a, fhi=c.b, f=0;
      for (int n=0;n<16;++n) {
        f=sdf.Eval(at(t));
        if (std::abs(f)<=close) break;
        if ((f<0)==(c.a<0)) { lo=t; flo=f; } else { hi=t; fhi=f; }
        t=n%2 ? .5f*(lo+hi) : glm::clamp(lo+(hi-lo)*flo/(flo-fhi),lo+.02f*(hi-lo),hi-.02f*(hi-lo));
      }
      // Beside a finer grid a sample is a mean of its neighbours and the field may not cross here at all.
      const bool lost=std::abs(f)>.05f*step;
      c.p=at(lost ? line : t);
      glm::vec3 g;
      c.at=c.p;
      if (lost || c.edge.rough) g=sdf.Slope(c.p,.5f*step);
      else {
        // The side of the edge that it belongs to, without a rounding that is thinner than the cell.
        const ThinIsSharp sharp(step);
        const float side=sdf.Eval(c.p);
        c.plane=slope(c.p,side,step,g);
        if (c.plane && glm::dot(g,g)>1e-6f) c.at-=g*(side/glm::dot(g,g));
      }
      const float length=glm::length(g);
      c.n=length>1e-6f ? -g/length : glm::vec3(0);
    }
  });
  constexpr float sameSide=.866f; // 30 degrees
  pieces(cells.size(),64,[&](size_t from,size_t to) {
    for (size_t i=from;i<to;++i) {
      auto& cell=cells[i];
      auto& vertex=mesh.vertices[i];
      const auto corner=[&](int c) { return glm::vec3(kCorner[c][0],kCorner[c][1],kCorner[c][2]); };
      // An edge between two rocks belongs to both: one of them is enough.
      if (exact) for (int k=0;k<cell.count;++k) cell.exact|=crossings[cell.crossing[k]].edge.exact;
      glm::vec3 mass(0);
      if (cell.exact) {
        bool rough=false;
        for (int k=0;k<cell.count;++k) {
          mass+=crossings[cell.crossing[k]].p;
          rough|=crossings[cell.crossing[k]].edge.rough;
        }
        CellPlanes planes(mass/float(cell.count));
        glm::vec3 all(0);
        for (int k=0;k<cell.count;++k) {
          const auto& c=crossings[cell.crossing[k]];
          if (c.plane) planes.Add(c.at,c.n);
          else for (int axis=0;axis<3;++axis) { glm::vec3 n(0); n[axis]=1; planes.Add(c.p,n); } // this place is on the edge itself
          all+=c.n;
        }
        const float length=glm::length(all);
        vertex.normal=length>1e-6f ? all/length : glm::vec3(0,1,0);
        float turn=1;
        for (int k=0;k<cell.count;++k) for (int j=0;j<k;++j) turn=std::min(turn,glm::dot(crossings[cell.crossing[k]].n,crossings[cell.crossing[j]].n));
        // The rock may stick out of a cell between the samples, into the next one. A cell that sees two sides of an edge has
        // to have its point there, or it cuts the edge off. With a small turn only if the next cell has no surface itself.
        const auto reaches=[&](glm::vec3 p) {
          const auto side=glm::floor((p-cell.lo)/cell.step);
          if (glm::any(glm::greaterThan(glm::abs((p-cell.lo)/cell.step-.5f),glm::vec3(1)))) return false;
          if (turn<sameSide) return true;
          int open=0;
          for (int c=0;c<8;++c) open+=sdf.Eval(cell.lo+(side+corner(c))*cell.step)<0;
          return open==0 || open==8;
        };
        const glm::vec3 slack(1e-3f*cell.step);
        CellPlanes::Point point;
        bool crease=false;
        if (rough) point=planes.Solve(cell.lo-slack,cell.lo+cell.step+slack);
        else {
          const ThinIsSharp sharp(cell.step);
          for (int round=0;;++round) {
            point=planes.Solve(cell.lo-slack,cell.lo+cell.step+slack);
            const auto inside=point;
            for (int k=0;k<point.count;++k) if (reaches(point.beyond[k])) { point.p=point.beyond[k]; point.turn=1; break; }
            if (point.turn==0) break;
            const float f=sdf.Eval(point.p);
            if (std::abs(f)<.005f*cell.step) break;
            if (round==3) { if (std::abs(f)>.15f*cell.step) point=inside; break; }
            // A rounding wears the edge off in the middle between its sides. Anything else is a side that no sample has seen.
            glm::vec3 g;
            const bool plane=slope(point.p,f,cell.step,g);
            const float steep=glm::length(g);
            if (!plane || steep<1e-6f || -glm::dot(g,vertex.normal)>.8f*steep) break;
            planes.Add(point.p-g*(f/(steep*steep)),g/steep);
          }
          // Four reads around a place on a crease have a mean that is not the value there. A curve is no crease.
          float mean=0;
          const float around=.05f*cell.step;
          sdf.Slope(point.p,around,&mean);
          crease=std::abs(mean-sdf.Eval(point.p))>.04f*around;
        }
        // From the sharp edge to the surface itself. How far that is tells the radius of the rounding, see Rounded in Terrain.cpp.
        // A fillet thinner than the cell is left out: its few points would lie on a zigzag line beside the joint.
        float off=0;
        for (int k=0;k<3 && !rough;++k) {
          float f=sdf.Eval(point.p);
          bool filled=false;
          if (f>.001f*cell.step) {
            const ThinIsSharp sharp(cell.step);
            const float bare=sdf.Eval(point.p);
            filled=bare<f-.001f*cell.step;
            if (filled) f=bare;
          }
          const ThinIsSharp sharp(filled ? cell.step : 0);
          if (!k) off=std::abs(f);
          if (std::abs(f)<.001f*cell.step) break;
          const auto g=sdf.Slope(point.p,.02f*cell.step);
          if (glm::dot(g,g)<.1f) break;
          point.p-=g*glm::clamp(f/glm::dot(g,g),-.5f*cell.step,.5f*cell.step);
        }
        vertex.position=point.p;
        cell.turn=point.turn;
        {
          // Beside an edge the side counts, also where its thin rounding begins. On the edge the middle between the sides.
          const ThinIsSharp sharp(crease || rough ? 0 : cell.step);
          const auto out=sdf.Slope(point.p,(rough ? .5f : .05f)*cell.step);
          if (glm::dot(out,out)>1e-4f) vertex.normal=-glm::normalize(out);
        }
        // From half a cell to a whole one the light begins to flow around it. A thinner one would only smear the flat sides.
        cell.blur=!crease ? 1 : turn<sameSide ? glm::clamp(10*off/((1-turn)*cell.step)-1.5f,0.f,1.f) : 0;
        continue;
      }
      for (int k=0;k<cell.count;++k) {
        const auto a=cell.lo+corner(kEdge[cell.edge[k]][0])*cell.step, b=cell.lo+corner(kEdge[cell.edge[k]][1])*cell.step;
        mass+=a+(b-a)*cell.t[k];
      }
      vertex.position=mass/float(cell.count); // Surface Nets
      const auto g=sdf.Gradient(vertex.position,.5f*cell.step);
      const float length=glm::length(g);
      vertex.normal=length>1e-6f ? -g/length : glm::vec3(0,1,0);
    }
  });
  if (help.Stopped()) { finish(); return {}; }
  // The light is split along an edge. Each triangle belongs to one crossing, so it knows its side: a corner takes the
  // mean of the slopes in its cell that belong to the same side. The same choice gives the same copy of the point.
  struct Copy { uint32_t sides; int vertex, next; };
  std::vector<Copy> copies;
  std::vector<std::pair<int,glm::vec3>> ownNormal;
  std::vector<int> firstCopy(exact ? cells.size() : 0,-1);
  const auto lit=[&](int id,int crossing) {
    const auto& cell=cells[id];
    if (!cell.exact || cell.blur>=1) return id;
    const auto& own=crossings[crossing];
    if (own.n==glm::vec3(0)) return id;
    uint32_t sides=0;
    glm::vec3 side(0);
    // A coarser cell beside a finer one does not know this crossing itself: then the side nearest to it counts.
    float same=-1;
    for (int k=0;k<cell.count;++k) same=std::max(same,glm::dot(crossings[cell.crossing[k]].n,own.n));
    same=std::min(sameSide,same-1e-4f);
    for (int k=0;k<cell.count;++k) {
      const auto& c=crossings[cell.crossing[k]];
      if (glm::dot(c.n,own.n)>same) { sides|=1u<<k; side+=c.n; }
    }
    for (int k=firstCopy[id];k>=0;k=copies[k].next) if (copies[k].sides==sides) return copies[k].vertex;
    const auto normal=glm::normalize(glm::mix(side/glm::length(side),mesh.vertices[id].normal,cell.blur));
    int vertex=id;
    // The point keeps the mean of all sides until its first triangle needs it.
    if (firstCopy[id]<0) ownNormal.push_back({id,normal});
    else {
      vertex=int(mesh.vertices.size());
      mesh.vertices.push_back({mesh.vertices[id].position,normal});
      if (!sculptLocks.empty()) sculptLocks.push_back(sculptLocks[id]);
    }
    copies.push_back({sides,vertex,firstCopy[id]});
    firstCopy[id]=int(copies.size())-1;
    return vertex;
  };

  const bool exterior = sdf.Terrain() != nullptr;
  auto emitFace = [&](int (&q)[4], int a, bool open0, glm::ivec3 at, int level) {
    if (fine && mesh.indices.size()+6>Detail::maxIndices) throw terrain_detail::Limit{};
    for (const auto vertex:q)
      if (vertex<0) throw std::logic_error("Surface edge lacks an incident crossing cell.");
    if (open0) std::swap(q[1], q[3]);  // open side is -a: reverse
    const glm::vec3& v0 = mesh.vertices[q[0]].position;
    const glm::vec3& v1 = mesh.vertices[q[1]].position;
    const glm::vec3& v2 = mesh.vertices[q[2]].position;
    const glm::vec3& v3 = mesh.vertices[q[3]].position;
    auto quality=[&](glm::vec3 x,glm::vec3 y,glm::vec3 z) {
      return TriangleQuality(x,y,z,a,open0);
    };
    const float q02=std::min(quality(v0,v1,v2),quality(v0,v2,v3));
    const float q13=std::min(quality(v0,v1,v3),quality(v1,v2,v3));
    auto emit = [&](int x, int y, int z) {
      const glm::vec3 &a = mesh.vertices[x].position, &b = mesh.vertices[y].position, &c = mesh.vertices[z].position;
      if (glm::cross(b-a,c-a)==glm::vec3(0)) return;
      if (exterior && sdf.OnExteriorCutoff((a + b + c) / 3.0f, 1.5f * v)) return;  // the patch's limiting sphere
      mesh.indices.insert(mesh.indices.end(), {uint32_t(x), uint32_t(y), uint32_t(z)});
    };
    bool split02=q02>q13 || (q02==q13 && glm::distance(v0,v2)<=glm::distance(v1,v3));
    int corners[4]={q[0],q[1],q[2],q[3]};
    if (exact) {
      // Across an edge only one diagonal lies on the surface, the one along the edge.
      const float along02=std::min(cells[q[0]].turn,cells[q[2]].turn), along13=std::min(cells[q[1]].turn,cells[q[3]].turn);
      if (std::abs(along02-along13)>.1f && (q02>0)==(q13>0)) split02=along02>along13;
      const int crossing=crossingAt.at(edgeKey(at,a,level));
      for (int& corner:corners) corner=lit(corner,crossing);
    }
    if (split02) {
      emit(corners[0], corners[1], corners[2]);
      emit(corners[0], corners[2], corners[3]);
    } else {
      emit(corners[0], corners[1], corners[3]);
      emit(corners[1], corners[2], corners[3]);
    }
  };

  // Subdivide just the half-edges incident to a crossing patch. A
  // quarter edge on a transition uses the half vertex on the far side,
  // exactly as the half-to-base transition below reuses its parent.
  auto emitQuarters=[&](glm::ivec3 p,int axis,glm::ivec3 ea,glm::ivec3 eb,glm::ivec3 ec) {
    for (const auto& sub:kCorner) {
      const auto r=p*2+glm::ivec3(sub[0],sub[1],sub[2]);
      const glm::ivec3 leaf[4]={r-eb-ec,r-ec,r,r-eb};
      int ring[4];
      bool crossing=false,first=false;
      for (int n=0;n<4;++n) {
        const auto half=leaf[n]/2;
        const int handle=fine->vertices[Detail::Cell(half)];
        if (handle>=-1) {
          ring[n]=handle;
          continue;
        }
        const auto& patch=fine->patches[-2-handle];
        const auto offset=leaf[n]-half*2;
        ring[n]=patch.vertex[offset.x+2*offset.y+4*offset.z];
        const auto local=r-half*2;
        first=patch.Open(local);
        crossing=first!=patch.Open(local+ea);
      }
      if (crossing) emitFace(ring,axis,first,r,2);
    }
  };

  // 3. The owning origin is still in 1..32 on the base grid. Subdivide an
  // edge only when a touching leaf splits. A coarse cell on the far side of
  // a split face supplies the SAME vertex to two children: one of the quad's
  // triangles collapses, leaving a triangle fan with no hanging vertices.
  for (int k=1;k<=kChunkCells;++k)
    for (int j=1;j<=kChunkCells;++j)
      for (int i=1;i<=kChunkCells;++i) {
        const glm::ivec3 s(i,j,k);
        const bool open0=d[SIdx(i,j,k)]<0;
        for (int a=0;a<3;++a) {
          glm::ivec3 ea(0),eb(0),ec(0);
          ea[a]=1;
          eb[(a+1)%3]=1;
          ec[(a+2)%3]=1;
          const glm::ivec3 cells[4]={s-eb-ec,s-ec,s,s-eb};
          if (fine && (detail.Split(cells[0]) || detail.Split(cells[1]) ||
                       detail.Split(cells[2]) || detail.Split(cells[3]))) {
            for (const auto& sub:kCorner) {
              const auto p=s*2+glm::ivec3(sub[0],sub[1],sub[2]);
              const glm::ivec3 leaves[4]={p-eb-ec,p-ec,p,p-eb};
              // Some subedges may lie entirely inside coarse cells. Only
              // genuine fine edges have both endpoint samples in the cache.
              bool hasFine=false;
              int q[4];
              for (int n=0;n<4;++n) {
                const auto parent=leaves[n]/2;
                if (detail.Split(parent)) {
                  hasFine=true;
                  q[n]=fine->vertices[Detail::Cell(leaves[n])];
                } else {
                  q[n]=cellVertex[CIdx(parent.x,parent.y,parent.z)];
                }
              }
              if (!hasFine) continue;
              if (q[0]<-1 || q[1]<-1 || q[2]<-1 || q[3]<-1) {
                emitQuarters(p,a,ea,eb,ec);
                continue;
              }
              const bool first=fine->values[Detail::Sample(p)]<0;
              if (first!=(fine->values[Detail::Sample(p+ea)]<0)) emitFace(q,a,first,p*2,1);
            }
          } else {
            const auto end=s+ea;
            if (open0==(d[SIdx(end.x,end.y,end.z)]<0)) continue;
            int q[4];
            for (int n=0;n<4;++n) q[n]=cellVertex[CIdx(cells[n].x,cells[n].y,cells[n].z)];
            emitFace(q,a,open0,s*4,0);
          }
        }
      }
  fine.reset(); // release the bounded scratch lattice before simplification
  for (const auto& [id,normal]:ownNormal) mesh.vertices[id].normal=normal;
  std::vector<unsigned char> onEdges(exact ? mesh.vertices.size() : 0);
  for (size_t i=0;i<cells.size() && exact;++i) onEdges[i]=cells[i].exact;
  for (const auto& copy:copies) onEdges[copy.vertex]=1;
  const auto t2 = Clock::now();
  out.rawTriangles = static_cast<uint32_t>(mesh.indices.size() / 3);
  if (stats) stats->extractMs += Ms(t1, t2);

  if (keepDebug) {
    out.raw = mesh;
    // Border vertices: on an edge without a partner, i.e. the chunk's open
    // boundary, which meshopt_SimplifyLockBorder keeps fixed. Vertices at one
    // place count as one: the two sides of an edge differ only in their light.
    std::vector<uint32_t> at(mesh.indices.size());
    if (!at.empty())
      meshopt_generateShadowIndexBuffer(at.data(), mesh.indices.data(), mesh.indices.size(), &mesh.vertices.front().position,
                                        mesh.vertices.size(), sizeof(glm::vec3), sizeof(Vertex));
    std::unordered_map<uint64_t, int> edges;
    for (size_t t = 0; t + 2 < at.size(); t += 3)
      for (int e = 0; e < 3; ++e) ++edges[(uint64_t(at[t + e]) << 32) | at[t + (e + 1) % 3]];
    std::unordered_set<uint32_t> border;
    for (const auto& [k, n] : edges)
      if (!edges.count((k << 32) | (k >> 32))) {
        border.insert(static_cast<uint32_t>(k >> 32));
        border.insert(static_cast<uint32_t>(k & 0xffffffffu));
      }
    for (uint32_t i : border) out.lockedVertices.push_back(mesh.vertices[i].position);
  }

  if (!mesh.indices.empty())
    AssignCoverage(sdf,out,chunkSamples.Inflated(v),params.materialTransition,paint,onEdges,v,pieces);
  if (help.Stopped()) { finish(); return {}; }

  // 4. meshoptimizer.
  if (!mesh.indices.empty()) {
    if (params.simplify) {
      unsigned options = meshopt_SimplifyLockBorder | meshopt_SimplifyErrorAbsolute;
      if (params.simplifyRegularize == Regularize::Light) options |= meshopt_SimplifyRegularizeLight;
      if (params.simplifyRegularize == Regularize::Full) options |= meshopt_SimplifyRegularize;
      std::vector<uint32_t> simplified(mesh.indices.size());
      // A local edit should not halve the error tolerance of the rest
      // of a previously coarse chunk.
      const float simplifyStep=detail.terrainActive ? .5f*v : v;
      simplified.resize(SimplifySurface(mesh,simplified.data(),params.simplifyError*simplifyStep,options,sculptLocks,exact));
      mesh.indices.swap(simplified);
      // Preserve material boundaries. A planar path can still carry a
      // different slot from the flat land that surrounds it.
      AssignTerrainSlots(sdf,out,pieces);
      if (params.simplifyError>0) ReducePlanes(out,surfaceStep,simplified);
    } else AssignTerrainSlots(sdf,out,pieces);
    if (exact) { // the simplifier is done with the seams
      std::vector<uint32_t> remap(mesh.vertices.size());
      const auto count=meshopt_generateVertexRemap(remap.data(),mesh.indices.data(),mesh.indices.size(),mesh.vertices.data(),mesh.vertices.size(),sizeof(Vertex));
      std::vector<Vertex> welded(count);
      meshopt_remapVertexBuffer(welded.data(),mesh.vertices.data(),mesh.vertices.size(),sizeof(Vertex),remap.data());
      meshopt_remapIndexBuffer(mesh.indices.data(),mesh.indices.data(),mesh.indices.size(),remap.data());
      mesh.vertices.swap(welded);
    }
    std::vector<uint32_t> ordered(mesh.indices.size());
    if (out.terrainSlots.size()>1) {
      for (auto& run:out.terrainSlots)
        meshopt_optimizeVertexCache(ordered.data()+run.first,mesh.indices.data()+run.first,run.count,mesh.vertices.size());
    } else meshopt_optimizeVertexCache(ordered.data(),mesh.indices.data(),mesh.indices.size(),mesh.vertices.size());
    mesh.indices.swap(ordered);
    std::vector<Vertex> compact(mesh.vertices.size());
    compact.resize(meshopt_optimizeVertexFetch(compact.data(), mesh.indices.data(), mesh.indices.size(), mesh.vertices.data(),
                                               mesh.vertices.size(), sizeof(Vertex)));
    mesh.vertices.swap(compact);
    if (detail.active) mesh.vertices.shrink_to_fit();
    if (buildCollision) BuildCollision(out,sdf,surfaceStep,pieces);
  }
  if (stats) {
    stats->simplifyMs += Ms(t2, Clock::now());
    stats->rawTriangles += out.rawTriangles;
    stats->finalTriangles += mesh.indices.size() / 3;
  }
  finish();
  return out;
}

// ---------------------------------------------------------------------------
// A build in flight. Everything heavy, including compiling the SDF and
// working out what changed, runs on the worker threads: the outer `prepare`
// task does that, then runs the per-chunk task set and waits for it.
struct CaveMesher::Job {
  std::string error,params;
  std::unordered_map<uint32_t,ElementState> next;
  SdfCache cache;
  std::atomic<size_t> retained{0};
  std::atomic<bool> rejected{false};
  std::atomic<bool> workerError{false};
  bool bounded = false, preview = false;
  // A forecast builds "list", a sample of the "total" chunks, and only counts what comes out.
  bool measure = false;
  size_t total = 0;
  std::atomic<size_t> filled{0};
  Clock::time_point sampling, sampled;
  std::function<void(ChunkMesh&)> onChunk;
  bool detail = false, fallback = false;
  Layout layout;
  PaintField paint;
  bool keepDebug = false;
  std::unique_ptr<CaveSdf> sdf;
  std::vector<Aabb> dirty;
  bool full = false; // parameters changed: every old chunk is dropped on apply
  std::vector<ChunkKey> list,sourceCandidates;
  std::vector<ChunkMesh> results;
  std::vector<RegenStats> per;
  std::unique_ptr<enki::TaskSet> prepare;
  std::unique_ptr<enki::TaskSet> chunks;
  Clock::time_point start;
};

CaveMesher::CaveMesher() : scheduler_(std::make_unique<enki::TaskScheduler>()) { scheduler_->Initialize(); }

CaveMesher::~CaveMesher()
{
  if (job_) scheduler_->WaitforTask(job_->prepare.get());
}

void CaveMesher::SetKeepDebug(bool keep)
{
  if (keep == keepDebug_) return;
  keepDebug_ = keep;
  paramsJson_.clear();  // next build is a full one, so every chunk gets (or drops) its debug data
}

void CaveMesher::Clear()
{
  if (job_) {
    scheduler_->WaitforTask(job_->prepare.get());
    job_.reset();
  }
  changed_.clear();
  for (const auto& [k, c] : chunks_) changed_.push_back(k);
  chunks_.clear();
  elements_.clear();
  sourceCandidates_.clear();
  error_.clear();
  cache_={};
  lastSdf_.reset();
  previousPaint_.clear();
  paramsJson_.clear();
}

RockLimits RockLimits::Of(size_t memory)
{
  const size_t bytes=std::clamp<size_t>(memory/32,kTerrainBytes,size_t(1)<<30);
  return {bytes,bytes/(kTerrainBytes/kTerrainChunks)};
}

const RockLimits& RockLimits::Here()
{
  static const RockLimits limits=Of(size_t(std::max(SDL_GetSystemRAM(),0))<<20);
  return limits;
}

static std::string TooMuchRock(const char* what)
{
  return std::string("This rock needs more than the ")+what+" that this computer allows. Choose a coarser density in World Settings or make the rock smaller.";
}
static std::string TooManyChunks() { return TooMuchRock((std::to_string(RockLimits::Here().chunks)+" chunks").c_str()); }
static std::string TooManyBytes() { return TooMuchRock((std::to_string(RockLimits::Here().bytes>>20)+" MB").c_str()); }

bool CaveMesher::Begin(const Layout& layout,bool preview,const std::vector<PaintStamp>& paint)
{
  return Start(layout,preview ? Purpose::Preview : Purpose::Build,paint);
}

bool CaveMesher::BeginForecast(const Layout& layout,const std::vector<PaintStamp>& paint)
{
  return Start(layout,Purpose::Forecast,paint);
}

bool CaveMesher::Start(const Layout& layout,Purpose purpose,const std::vector<PaintStamp>& paint)
{
  if (job_) return false;
  auto job = std::make_unique<Job>();
  const bool preview = purpose != Purpose::Build;
  job->measure = purpose == Purpose::Forecast;
  if (purpose != Purpose::Preview) job->onChunk = onChunk;
  job->start = Clock::now();
  job->layout = layout;  // a snapshot: the editor keeps editing its own copy
  job->preview = preview;
  for (const auto& stamp:paint)
    if (!job->paint.Add(stamp)) {job->error="Invalid paint or paint budget exceeded."; break;}
  job->keepDebug = keepDebug_ && !preview;
  Job* j = job.get();
  job->prepare = std::make_unique<enki::TaskSet>(1, [this, j](enki::TaskSetPartition, uint32_t) {
    if (!j->error.empty()) return;
    for (;;) {
      try {
        Prepare(*j);
        if (j->list.empty()) return;
        scheduler_->AddTaskSetToPipe(j->chunks.get());
        scheduler_->WaitforTask(j->chunks.get());
        j->sampled = Clock::now();
        if ((j->preview && !j->measure) || !j->detail || !j->rejected || j->workerError) return;
      } catch (const std::length_error& e) {
        if ((j->preview && !j->measure) || !j->detail) { j->error=e.what(); return; }
      } catch (const std::bad_alloc& e) {
        if ((j->preview && !j->measure) || !j->detail) { j->error=e.what(); return; }
      } catch (const std::exception& e) {
        j->error = e.what();
        return;
      }
      // A single local fallback could strand a half-resolution edge on
      // the wrong neighbour. Discard the staged generation and retry once
      // on the original grid. The published render/collision pair is live
      // until Apply commits one complete result.
      j->fallback=true;
      j->detail=false;
      j->chunks.reset();
      j->results.clear();
      j->list.clear();
      j->sourceCandidates.clear();
      j->per.clear();
      j->next.clear();
      j->sdf.reset();
      j->cache={};
      j->dirty.clear();
      j->retained=j->filled=0;
      j->rejected=false;
    }
  });
  job_ = std::move(job);
  scheduler_->AddTaskSetToPipe(job_->prepare.get());
  return true;
}

// Only commit the new cache and stamps alongside a successful mesh.
static size_t MeshBytes(const ChunkMesh& c)
{
  return c.palette.names[0].capacity()+c.palette.names[1].capacity()+sizeof(TerrainPalette)+
         (c.mesh.vertices.capacity() + c.raw.vertices.capacity()) * sizeof(Vertex) +
         (c.mesh.indices.capacity() + c.raw.indices.capacity() + c.collisionIndices.capacity()) * sizeof(uint32_t) + c.evaluatedBricks.capacity() * sizeof(Aabb) +
         c.lockedVertices.capacity() * sizeof(glm::vec3) + c.terrainSlots.capacity() * (sizeof(PaintRun) + 192);
}

void CaveMesher::Prepare(Job& job)
{
  const Layout& layout = job.layout;
  if (!(layout.params.materialTransition>=0 && layout.params.materialTransition<=8))
    throw std::invalid_argument("Terrain material transition must be between 0 and 8 metres.");
  if (!(layout.params.voxelSize >= .01f && layout.params.voxelSize <= 100.f))
    throw std::invalid_argument("Invalid Carver voxel size.");
  const std::shared_ptr<const TerrainGrid> oldTerrain = cache_.terrain;
  job.cache = cache_;
  job.sdf = std::make_unique<CaveSdf>(layout, &job.cache);
  const auto* land=job.sdf->Land();
  const bool sculpt=job.sdf->HasSculpt();
  job.bounded = job.preview || boundAll_ || land != nullptr || !layout.shapes.empty() || sculpt;
  const bool terrainDetail=!job.fallback && land && std::any_of(land->Forms().begin(),land->Forms().end(),
      [](const auto& f){return f.settings.refine;});
  job.detail=terrainDetail || (!job.fallback && sculpt);

  // What changed since the last build?
  auto& next = job.next;
  auto inflatedOf = [&](uint32_t id) {
    for (const SdfElement& e : job.sdf->Elements())
      if (e.id == id) return e.inflated;
    return Aabb{};
  };
  // Sparse edits are diffed by world footprint separately. Including
  // their payload here would dirty the entire object on each dab.
  auto sourceJson=[](const auto& object) {
    auto source=object;
    source.sculpt={};
    source.order=0; // only matters among neighbours, see SdfElement::turn
    return json(source).dump();
  };
  // A chamber's shape also depends on its passages through the auto dome start.
  for (const Chamber& c : layout.chambers)
    next[c.id] = {inflatedOf(c.id), sourceJson(c) + "#ds=" + std::to_string(EffectiveDomeStart(layout, c))};
  // A passage's shape also depends on what its ends are attached to: key on its full path.
  for (const Passage& p : layout.passages) next[p.id] = {inflatedOf(p.id), sourceJson(p) + json(PassagePath(layout, p)).dump()};
  // Shapes and exterior patches carry their own key.
  for (const SdfElement& e : job.sdf->Elements()) {
    if (!e.key) continue;
    auto bounds=e.inflated;
    if (terrainDetail) {
      if (auto f=land->Find(e.id); f && f->settings.refine)
        bounds=bounds.Inflated((kBrick+2)*layout.params.voxelSize);
    }
    next[e.id] = {bounds, "#k=" + std::to_string(e.key)};
  }
  for (const SdfElement& e : job.sdf->Elements())
    if (e.turn) if (const auto it=next.find(e.id); it!=next.end()) it->second.json += "#t=" + std::to_string(e.turn);

  job.params = json(layout.params).dump()+json(layout.background).dump();
  if (layout.orderedShapes) job.params += "ordered";
  if (job.sdf->HasMaterials()) job.params+="#slots";
  // Changing the background can reverse or remove surfaces far outside the edited shape.
  if (job.sdf->HasLandmass()) job.params += "land";
  else if (job.sdf->StandaloneSolids()) job.params += "standalone";
  else if (job.sdf->HasShells())
    job.params += std::string(job.sdf->Terrain() ? "mixed" : "exposed") + json(layout.exterior).dump();
  auto& dirty = job.dirty;
  // After a coarse retry, a subsequent detail build must replace the
  // entire base generation, even when only one form has been edited.
  if (job.fallback) job.params+="#base";
  if (job.fallback || job.measure || job.params != paramsJson_) {
    job.full = true;
    for (const auto& [id, s] : next) dirty.push_back(s.inflated);
  } else {
    for (const auto& [id, s] : elements_) {
      auto it = next.find(id);
      if (it == next.end() || it->second.json != s.json) dirty.push_back(s.inflated);
    }
    for (const auto& [id, s] : next) {
      auto it = elements_.find(id);
      if (it == elements_.end() || it->second.json != s.json) dirty.push_back(s.inflated);
    }
  }
  const bool reuseSource=!job.full && dirty.empty() && !sourceCandidates_.empty();
  const float sculptPad=terrain_detail::BrickMask::sculptPadCells*layout.params.voxelSize;
  const size_t firstSculpt=dirty.size();
  job.sdf->SculptDirty(job.full ? nullptr : lastSdf_.get(),dirty,sculptPad);
  if (land && !job.full) {
    // A graded path samples land at both ends of its vertical reach
    // window. An edit to that support can switch the grade on or off
    // above/below the actual stroke. Keep the XZ footprint local.
    for (size_t i=firstSculpt;i<dirty.size();++i) {
      const auto support=dirty[i];
      for (const auto& f:land->Forms()) {
        if (f.settings.kind!=TerrainKind::SurfacePath || f.settings.solidPath || !support.Overlaps(f.bounds)) continue;
        const float reach=2.f*f.settings.reach;
        dirty[i].min.y=std::min(dirty[i].min.y,support.min.y-reach);
        dirty[i].max.y=std::max(dirty[i].max.y,support.max.y+reach);
      }
    }
  }
  if (!job.full && layout.params.materialTransition>0) {
    // Only grow the affected region. Material reach cannot create surface
    // outside the geometry and must not expand the candidate chunk budget.
    if (job.sdf->HasMaterials())
      for (auto& box:dirty) if (box.Valid()) box=box.Inflated(layout.params.materialTransition);
    const auto& now=job.paint.Stamps();
    size_t prefix=0;
    while (prefix<now.size() && prefix<previousPaint_.size() && now[prefix]==previousPaint_[prefix]) ++prefix;
    auto touch=[&](const auto& list) {
      for (size_t i=prefix;i<list.size();++i) {
        const auto& s=list[i];
        const float pad=s.radius+2.f*layout.params.voxelSize;
        dirty.push_back({s.center-pad,s.center+pad});
      }
    };
    touch(previousPaint_);
    touch(now);
  }
  // Where the ground changed, the exterior patches over it (their keys
  // leave the terrain out). Only a band around the ground: above and below
  // it the field keeps its sign, and no surface there moves.
  if (oldTerrain && job.cache.terrain && oldTerrain != job.cache.terrain && !job.full) {
    const float v = layout.params.voxelSize;
    const float pad = layout.params.blend + layout.params.noiseAmp + 2.0f * v;
    const float yPad = pad / job.cache.terrain->AirScale() + 1.0f;
    for (const TerrainGrid::Change& c : job.cache.terrain->Diff(*oldTerrain, kChunkCells * v))
      for (const SdfElement& e : job.sdf->Elements()) {
        if (!job.sdf->HasShells() && !(e.id & kExteriorIdBit)) continue;
        Aabb box{glm::vec3(c.lo.x - pad, c.hMin - yPad, c.lo.y - pad), glm::vec3(c.hi.x + pad, c.hMax + yPad, c.hi.y + pad)};
        box.min = glm::max(box.min, e.inflated.min);
        box.max = glm::min(box.max, e.inflated.max);
        if (glm::all(glm::lessThanEqual(box.min, box.max))) dirty.push_back(box);
      }
  }

  job.sdf->ExpandSmoothDirty(dirty);
  // Chunks that read the field in a dirty box: their samples (global c*32-1 .. c*32+32) and Near::reach around them.
  const float v = layout.params.voxelSize, reads = Near::reach*v;
  std::unordered_set<ChunkKey, ChunkKeyHash> keys;
  // A forecast may look at more than can be built, to say how much is missing.
  const size_t most = RockLimits::Here().chunks*(job.measure ? 8 : 1);
  auto add = [&](ChunkKey key) {
    keys.insert(key);
    if (job.bounded && keys.size() > most) throw std::length_error(TooManyChunks());
  };
  size_t scanned = 0;
  auto collect = [&](const Aabb& box, const TerrainField::Form* form) {
    if (!box.Valid()) return;
    const auto [cmin,cmax] = TerrainChunkSpan::From(box,v);
    const auto span = cmax-cmin+glm::ivec3(1);
    const uint64_t columns = uint64_t(span.x)*span.z;
    const size_t scanLimit = 32*most;
    // Measure only the landmass that owns this box. Never reject a path,
    // chamber, sculpt cut or attached brush by a neighbouring cap's height.
    // Fall back to padded dense enumeration on small or unsupported spans.
    const bool sparse = form && form->settings.kind == TerrainKind::Landmass &&
                        columns && columns <= 2*most && span.y >= 3 &&
                        span.y <= int(scanLimit / columns) && columns*span.y >= 64 &&
                        layout.params.blend >= 0 && layout.params.noiseAmp >= 0;
    if (!sparse) {
      for (int z=cmin.z;z<=cmax.z;++z)
        for (int y=cmin.y;y<=cmax.y;++y)
          for (int x=cmin.x;x<=cmax.x;++x) add({x,y,z});
      return;
    }
    scanned += size_t(columns)*span.y;
    if (scanned > 3*scanLimit)
      throw std::length_error(TooManyChunks());
    for (int z=cmin.z;z<=cmax.z;++z)
      for (int x=cmin.x;x<=cmax.x;++x) {
        const auto column = TerrainColumn::Measure(*form,x,z,v,terrainDetail);
        for (int y=cmin.y;y<=cmax.y;++y)
          if (!column.Empty(y,v)) add({x,y,z});
      }
  };
  if (job.bounded && !dirty.empty()) {
    // Land is a max union. A sign change on a lattice edge requires a
    // crossing in at least one operand, or an operation acting on that
    // edge. Keep every land's candidate shell and the full influence of
    // each other element separately. A distant cut cannot bridge the gap.
    if (reuseSource) {
      keys.insert(sourceCandidates_.begin(),sourceCandidates_.end());
    } else {
      for (const auto& [id, state] : next)
        collect(state.inflated,land ? land->Find(id) : nullptr);
    }
    job.sourceCandidates.assign(keys.begin(),keys.end());
    // The original height columns cannot predict a sculpted crossing
    // above a cap or inside a solid. Include its sparse support directly.
    for (const auto& box:job.sdf->SculptBoxes()) collect(box.Inflated(sculptPad),nullptr);
    if (!job.full) {
      // Rebuild any current candidate touched by either the old or new
      // footprint. This also exposes surfaces buried by a deleted layer.
      // Old nonempty chunks must retire even if no current field covers
      // them. Never enumerate a deleted mountain as a dense volume.
      std::vector<TerrainChunkSpan> changed;
      changed.reserve(dirty.size());
      for (const auto& box : dirty)
        if (box.Valid()) changed.push_back(TerrainChunkSpan::From(box.Inflated(reads),v));
      auto affected = [&](ChunkKey key) {
        return std::any_of(changed.begin(),changed.end(),[&](const auto& range){return range.Contains(key);});
      };
      std::erase_if(keys,[&](ChunkKey key){return !affected(key);});
      for (const auto& [key,chunk] : chunks_)
        if (affected(key)) add(key);
    }
  } else if (!job.bounded) {
    for (const auto& box : dirty) collect(job.full ? box : box.Inflated(reads),nullptr);
  }

  job.list.assign(keys.begin(), keys.end());
  job.total = job.list.size();
  if (job.measure) {
    constexpr size_t sample = 256;
    std::shuffle(job.list.begin(),job.list.end(),std::mt19937(1));
    if (job.list.size() > sample) job.list.resize(sample);
  } else if (job.preview) {
    // Preview geometry is transient and cannot evict the published mesh.
    // Bound its staging to 16 MiB or the remaining terrain budget, whichever is smaller.
    size_t published=0;
    for (const auto& [key,c]:chunks_) published+=MeshBytes(c);
    job.retained=std::max(published,RockLimits::Here().bytes-16u*1024u*1024u);
  } else if (job.bounded && !job.full) {
    for (const auto& [key, c] : chunks_)
      if (!keys.count(key)) job.retained += MeshBytes(c);
  }
  job.sampling = Clock::now();
  job.results.resize(job.list.size());
  job.per.resize(job.list.size());
  Job* j = &job;
  job.chunks =
      std::make_unique<enki::TaskSet>(static_cast<uint32_t>(j->list.size()), [j,threads=scheduler_.get()](enki::TaskSetPartition range, uint32_t) {
        for (uint32_t i = range.start; i < range.end && !j->rejected.load(); ++i) {
          try {
            auto c = BuildChunk(*j->sdf, j->layout.params, j->list[i], &j->per[i], j->keepDebug, true, j->detail,&j->paint,!j->preview,{threads,&j->rejected});
            if (j->rejected) break; // given up half way
            if (j->bounded && (j->retained += MeshBytes(c)) > RockLimits::Here().bytes && !j->measure) {
              j->rejected = true;
              break;
            }
            if (j->onChunk && !c.mesh.indices.empty()) j->onChunk(c);
            if (j->measure) {
              if (!j->bounded) j->retained += MeshBytes(c);
              if (!c.mesh.indices.empty()) ++j->filled;
              continue;
            }
            j->results[i] = std::move(c);
          } catch (const terrain_detail::Limit&) {
            j->rejected=true;
          } catch (const std::bad_alloc&) {
            if (!j->detail) j->workerError=true;
            j->rejected=true;
          } catch (const std::exception&) {
            j->workerError = true;
            j->rejected = true;
          }
        }
      });
  job.chunks->m_MinRange = 1;
  job.chunks->m_Priority = enki::TASK_PRIORITY_MED; // below the pieces of the chunks in work
}

bool CaveMesher::Previewing() const { return job_ && job_->preview; }

bool CaveMesher::PollPreview(Preview& output)
{
  if (!job_ || !job_->preview || job_->measure || !job_->prepare->GetIsComplete()) return false;
  auto job=std::move(job_);
  output={};
  if (!job->error.empty()) output.error=std::move(job->error);
  else if (job->workerError) output.error="Cannot build the sculpt preview.";
  else if (job->rejected) output.error="Live preview reached the mesh budget. Release to finish.";
  else {
    output.full=job->full;
    output.keys=std::move(job->list);
    output.meshes=std::move(job->results);
  }
  return true;
}

bool CaveMesher::PollForecast(Forecast& output)
{
  if (!job_ || !job_->measure || !job_->prepare->GetIsComplete()) return false;
  const auto job=std::move(job_);
  output={};
  output.voxelSize=job->layout.params.voxelSize;
  output.error=job->error;
  if (output.error.empty() && (job->workerError || job->rejected)) output.error="Carver could not build a part of this rock.";
  if (!output.error.empty() || job->list.empty()) return true;
  const double scale=double(job->total)/double(job->list.size());
  uint64_t triangles=0;
  for (const auto& s:job->per) triangles+=s.finalTriangles;
  output.triangles=uint64_t(double(triangles)*scale);
  output.chunks=size_t(double(job->filled)*scale);
  output.bytes=size_t(double(job->retained)*scale);
  output.seconds=.001*(Ms(job->start,job->sampling)+Ms(job->sampling,job->sampled)*scale);
  if (job->bounded && job->total>RockLimits::Here().chunks) output.error=TooManyChunks();
  if (job->bounded && output.bytes>RockLimits::Here().bytes) output.error=TooManyBytes();
  return true;
}

CaveMesher::Forecast CaveMesher::Built() const
{
  Forecast out;
  out.seconds=fullSeconds_;
  out.chunks=chunks_.size();
  for (const auto& [key,c]:chunks_) { out.triangles+=c.mesh.indices.size()/3; out.bytes+=MeshBytes(c); }
  return out;
}

bool CaveMesher::Poll()
{
  if (!job_ || job_->preview || !job_->prepare->GetIsComplete()) return false;
  Apply();
  return true;
}

void CaveMesher::Apply()
{
  Job& job = *job_;
  RegenStats stats;
  changed_.clear();
  error_ = job.error;
  overLimits_ = job.error == TooManyChunks() || (job.rejected && !job.workerError);
  if (job.workerError)
    error_ = "Carver could not build a chunk. The previous mesh was retained.";
  else if (job.rejected)
    error_ = TooManyBytes();
  if (!error_.empty()) {
    dirtyBounds_.clear();
    fullBuild_=false;
    job_.reset();
    return;
  }
  paramsJson_=std::move(job.params);
  previousPaint_=job.paint.Stamps();
  elements_=std::move(job.next);
  if (job.full || !job.bounded || !job.dirty.empty())
    sourceCandidates_=std::move(job.sourceCandidates);
  cache_=std::move(job.cache);
  if (job.full) {
    // A transition-width edit rebuilds all chunks. A key in both sets
    // must only be uploaded once. The publish loop below owns those keys.
    for (const auto& key:job.list) chunks_.erase(key);
    for (const auto& [k, c] : chunks_) changed_.push_back(k);
    chunks_.clear();
  }
  for (size_t i = 0; i < job.list.size(); ++i) {
    if (job.results[i].mesh.indices.empty()) chunks_.erase(job.list[i]);
    else chunks_[job.list[i]] = std::move(job.results[i]);
    changed_.push_back(job.list[i]);
    stats.sdfMs += job.per[i].sdfMs;
    stats.extractMs += job.per[i].extractMs;
    stats.simplifyMs += job.per[i].simplifyMs;
    stats.samplesEvaluated += job.per[i].samplesEvaluated;
    stats.refinedCells += job.per[i].refinedCells;
    stats.rawTriangles += job.per[i].rawTriangles;
    stats.finalTriangles += job.per[i].finalTriangles;
  }
  stats.detailFallback=job.fallback;
  stats.chunksRebuilt = static_cast<int>(job.list.size());
  stats.chunksTotal = static_cast<int>(chunks_.size());
  stats.wallMs = Ms(job.start, Clock::now());
  if (job.full) fullSeconds_ = .001*Ms(job.start,job.sampled);
  lastStats_ = stats;
  dirtyBounds_ = std::move(job.dirty);
  fullBuild_ = job.full;
  lastSdf_ = std::shared_ptr<const CaveSdf>(std::move(job.sdf));
  job_.reset();
}

RegenStats CaveMesher::Update(const Layout& layout,const std::vector<PaintStamp>& paint)
{
  if (job_) {
    scheduler_->WaitforTask(job_->prepare.get());
    if (job_->preview) job_.reset();
    else Apply();
  }
  Begin(layout,false,paint);
  scheduler_->WaitforTask(job_->prepare.get());
  Apply();
  return lastStats_;
}

}  // namespace cave::carver
