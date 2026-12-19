#include "CaveMesh.h"

#include <carver/Exterior.h>
#include <carver/PassageGeometry.h>

#include <TaskScheduler.h>
#include <meshoptimizer.h>

#include <algorithm>
#include <chrono>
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

int FloorDiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

}  // namespace

Aabb ChunkBounds(const ChunkKey& key, float v)
{
  const glm::vec3 lo = glm::vec3(key.x, key.y, key.z) * static_cast<float>(kChunkCells) * v;
  return {lo, lo + glm::vec3(static_cast<float>(kChunkCells) * v)};
}

ChunkMesh BuildChunk(const CaveSdf& sdf, const CarverParams& params, const ChunkKey& key, RegenStats* stats, bool keepDebug)
{
  const float v = params.voxelSize;
  const glm::ivec3 base = glm::ivec3(key.x, key.y, key.z) * kChunkCells - glm::ivec3(1);
  auto worldOf = [&](int i, int j, int k) { return glm::vec3(base + glm::ivec3(i, j, k)) * v; };
  ChunkMesh out;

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
        const bool far = std::abs(dc) > 0.5f * glm::length(hi - lo) + margin;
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
  if (!anyOpen || !anyRock) {
    finish();
    return out;
  }

  // 2. One vertex per cell that the surface crosses.
  std::vector<int> cellVertex(kC * kC * kC, -1);
  MeshData& mesh = out.mesh;
  const bool dc = params.mesher == MesherKind::DualContouring;
  for (int k = 0; k < kC; ++k)
    for (int j = 0; j < kC; ++j)
      for (int i = 0; i < kC; ++i) {
        float cd[8];
        int mask = 0;
        for (int c = 0; c < 8; ++c) {
          cd[c] = d[SIdx(i + kCorner[c][0], j + kCorner[c][1], k + kCorner[c][2])];
          if (cd[c] < 0.0f) mask |= 1 << c;
        }
        if (mask == 0 || mask == 255) continue;

        const glm::vec3 cellMin = worldOf(i, j, k);
        glm::vec3 points[12];
        int count = 0;
        for (const auto& e : kEdge) {
          const float a = cd[e[0]], b = cd[e[1]];
          if ((a < 0.0f) == (b < 0.0f)) continue;
          const float t = a / (a - b);
          const glm::vec3 pa = cellMin + glm::vec3(kCorner[e[0]][0], kCorner[e[0]][1], kCorner[e[0]][2]) * v;
          const glm::vec3 pb = cellMin + glm::vec3(kCorner[e[1]][0], kCorner[e[1]][1], kCorner[e[1]][2]) * v;
          points[count++] = pa + (pb - pa) * t;
        }
        glm::vec3 mass(0.0f);
        for (int c = 0; c < count; ++c) mass += points[c];
        mass /= static_cast<float>(count);

        glm::vec3 pos = mass;  // Surface Nets
        if (dc) {
          // QEF with a bias toward the mass point, solved relative to it.
          glm::mat3 AtA(0.0f);
          glm::vec3 Atb(0.0f);
          for (int c = 0; c < count; ++c) {
            const glm::vec3 g = sdf.Gradient(points[c], 0.5f * v);
            const float len = glm::length(g);
            if (len < 1e-6f) continue;
            const glm::vec3 n = g / len;
            AtA += glm::outerProduct(n, n);
            Atb += n * glm::dot(n, points[c] - mass);
          }
          constexpr float kBias = 0.1f;
          const glm::vec3 x = glm::inverse(AtA + glm::mat3(kBias)) * Atb;
          pos = glm::clamp(mass + x, cellMin, cellMin + glm::vec3(v));
        }
        const glm::vec3 g = sdf.Gradient(pos, 0.5f * v);
        const float len = glm::length(g);
        cellVertex[CIdx(i, j, k)] = static_cast<int>(mesh.vertices.size());
        mesh.vertices.push_back({pos, len > 1e-6f ? -g / len : glm::vec3(0, 1, 0)});
      }

  const bool exterior = sdf.Terrain() != nullptr;
  // 3. A quad for every sign-change edge this chunk owns (start sample 1..32).
  for (int k = 1; k <= kChunkCells; ++k)
    for (int j = 1; j <= kChunkCells; ++j)
      for (int i = 1; i <= kChunkCells; ++i) {
        const glm::ivec3 s(i, j, k);
        const bool open0 = d[SIdx(i, j, k)] < 0.0f;
        for (int a = 0; a < 3; ++a) {
          glm::ivec3 s1 = s;
          s1[a] += 1;
          const bool open1 = d[SIdx(s1.x, s1.y, s1.z)] < 0.0f;
          if (open0 == open1) continue;
          const int b = (a + 1) % 3, c = (a + 2) % 3;
          glm::ivec3 eb(0), ec(0);
          eb[b] = 1;
          ec[c] = 1;
          // Counter-clockwise seen from +a; front faces must face the open side.
          const glm::ivec3 cells[4] = {s - eb - ec, s - ec, s, s - eb};
          int q[4];
          for (int n = 0; n < 4; ++n) q[n] = cellVertex[CIdx(cells[n].x, cells[n].y, cells[n].z)];
          if (open0) std::swap(q[1], q[3]);  // open side is -a: reverse
          const glm::vec3& v0 = mesh.vertices[q[0]].position;
          const glm::vec3& v1 = mesh.vertices[q[1]].position;
          const glm::vec3& v2 = mesh.vertices[q[2]].position;
          const glm::vec3& v3 = mesh.vertices[q[3]].position;
          // Split along the shorter diagonal. Samples lying exactly on the
          // surface (e.g. a floor on a grid plane) can put neighbouring cells'
          // vertices at the same point; skip the zero-area triangles that makes.
          auto emit = [&](int x, int y, int z) {
            const glm::vec3 &a = mesh.vertices[x].position, &b = mesh.vertices[y].position, &c = mesh.vertices[z].position;
            if (a == b || b == c || a == c) return;
            if (exterior && sdf.OnExteriorCutoff((a + b + c) / 3.0f, 1.5f * v)) return;  // the patch's limiting sphere
            mesh.indices.insert(mesh.indices.end(), {uint32_t(x), uint32_t(y), uint32_t(z)});
          };
          if (glm::distance(v0, v2) <= glm::distance(v1, v3)) {
            emit(q[0], q[1], q[2]);
            emit(q[0], q[2], q[3]);
          } else {
            emit(q[0], q[1], q[3]);
            emit(q[1], q[2], q[3]);
          }
        }
      }
  const auto t2 = Clock::now();
  out.rawTriangles = static_cast<uint32_t>(mesh.indices.size() / 3);
  if (stats) stats->extractMs += Ms(t1, t2);

  if (keepDebug) {
    out.raw = mesh;
    // Border vertices: on an edge without a partner, i.e. the chunk's open
    // boundary, which meshopt_SimplifyLockBorder keeps fixed.
    std::unordered_map<uint64_t, int> edges;
    for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3)
      for (int e = 0; e < 3; ++e) ++edges[(uint64_t(mesh.indices[t + e]) << 32) | mesh.indices[t + (e + 1) % 3]];
    std::unordered_set<uint32_t> border;
    for (const auto& [k, n] : edges)
      if (!edges.count((k << 32) | (k >> 32))) {
        border.insert(static_cast<uint32_t>(k >> 32));
        border.insert(static_cast<uint32_t>(k & 0xffffffffu));
      }
    for (uint32_t i : border) out.lockedVertices.push_back(mesh.vertices[i].position);
  }

  // 4. meshoptimizer.
  if (!mesh.indices.empty()) {
    if (params.simplify) {
      unsigned options = meshopt_SimplifyLockBorder | meshopt_SimplifyErrorAbsolute;
      if (params.simplifyRegularize == Regularize::Light) options |= meshopt_SimplifyRegularizeLight;
      if (params.simplifyRegularize == Regularize::Full) options |= meshopt_SimplifyRegularize;
      std::vector<uint32_t> simplified(mesh.indices.size());
      simplified.resize(meshopt_simplify(simplified.data(), mesh.indices.data(), mesh.indices.size(), &mesh.vertices[0].position.x,
                                         mesh.vertices.size(), sizeof(Vertex), 0, params.simplifyError * v, options, nullptr));
      mesh.indices.swap(simplified);
    }
    std::vector<uint32_t> ordered(mesh.indices.size());
    meshopt_optimizeVertexCache(ordered.data(), mesh.indices.data(), mesh.indices.size(), mesh.vertices.size());
    mesh.indices.swap(ordered);
    std::vector<Vertex> compact(mesh.vertices.size());
    compact.resize(meshopt_optimizeVertexFetch(compact.data(), mesh.indices.data(), mesh.indices.size(), mesh.vertices.data(),
                                               mesh.vertices.size(), sizeof(Vertex)));
    mesh.vertices.swap(compact);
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
  Layout layout;
  bool keepDebug = false;
  std::unique_ptr<CaveSdf> sdf;
  std::vector<Aabb> dirty;
  bool full = false;  // parameters changed: every old chunk is dropped on apply
  std::vector<ChunkKey> list;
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
  paramsJson_.clear();
}

bool CaveMesher::Begin(const Layout& layout)
{
  if (job_) return false;
  auto job = std::make_unique<Job>();
  job->start = Clock::now();
  job->layout = layout;  // a snapshot: the editor keeps editing its own copy
  job->keepDebug = keepDebug_;
  Job* j = job.get();
  job->prepare = std::make_unique<enki::TaskSet>(1, [this, j](enki::TaskSetPartition, uint32_t) {
    Prepare(*j);
    if (j->list.empty()) return;
    scheduler_->AddTaskSetToPipe(j->chunks.get());
    scheduler_->WaitforTask(j->chunks.get());
  });
  job_ = std::move(job);
  scheduler_->AddTaskSetToPipe(job_->prepare.get());
  return true;
}

// Runs on a worker thread. Touches elements_, paramsJson_ and cache_, which
// nothing else uses while a job exists.
void CaveMesher::Prepare(Job& job)
{
  const Layout& layout = job.layout;
  const std::shared_ptr<const TerrainGrid> oldTerrain = cache_.terrain;
  job.sdf = std::make_unique<CaveSdf>(layout, &cache_);

  // What changed since the last build?
  std::unordered_map<uint32_t, ElementState> next;
  auto inflatedOf = [&](uint32_t id) {
    for (const SdfElement& e : job.sdf->Elements())
      if (e.id == id) return e.inflated;
    return Aabb{};
  };
  // A chamber's shape also depends on its passages through the auto dome start.
  for (const Chamber& c : layout.chambers)
    next[c.id] = {inflatedOf(c.id), json(c).dump() + "#ds=" + std::to_string(EffectiveDomeStart(layout, c))};
  // A passage's shape also depends on what its ends are attached to: key on its full path.
  for (const Passage& p : layout.passages) next[p.id] = {inflatedOf(p.id), json(p).dump() + json(PassagePath(layout, p)).dump()};
  // Shapes and exterior patches carry their own key.
  for (const SdfElement& e : job.sdf->Elements())
    if (e.key) next[e.id] = {e.inflated, "#k=" + std::to_string(e.key)};

  const std::string params = json(layout.params).dump() + (job.sdf->HasShells() ? std::string(job.sdf->Terrain() ? "mixed" : "exposed") + json(layout.exterior).dump() : "");
  auto& dirty = job.dirty;
  if (params != paramsJson_) {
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
  // Where the ground changed, the exterior patches over it (their keys
  // leave the terrain out). Only a band around the ground: above and below
  // it the field keeps its sign, and no surface there moves.
  if (oldTerrain && cache_.terrain && oldTerrain != cache_.terrain && !job.full) {
    const float v = layout.params.voxelSize;
    const float pad = layout.params.blend + layout.params.noiseAmp + 2.0f * v;
    const float yPad = pad / cache_.terrain->AirScale() + 1.0f;
    for (const TerrainGrid::Change& c : cache_.terrain->Diff(*oldTerrain, kChunkCells * v))
      for (const SdfElement& e : job.sdf->Elements()) {
        if (!job.sdf->HasShells() && !(e.id & kExteriorIdBit)) continue;
        Aabb box{glm::vec3(c.lo.x - pad, c.hMin - yPad, c.lo.y - pad), glm::vec3(c.hi.x + pad, c.hMax + yPad, c.hi.y + pad)};
        box.min = glm::max(box.min, e.inflated.min);
        box.max = glm::min(box.max, e.inflated.max);
        if (glm::all(glm::lessThanEqual(box.min, box.max))) dirty.push_back(box);
      }
  }
  elements_ = std::move(next);
  paramsJson_ = params;

  // Chunks whose samples (global c*32-1 .. c*32+32) fall in a dirty box.
  const float v = layout.params.voxelSize;
  std::unordered_set<ChunkKey, ChunkKeyHash> keys;
  for (const Aabb& box : dirty) {
    if (!box.Valid()) continue;
    const glm::ivec3 gmin(glm::floor(box.min / v)), gmax(glm::ceil(box.max / v));
    glm::ivec3 cmin, cmax;
    // Sample g is in chunk c iff c*32-1 <= g <= c*32+32, i.e. ceil((g-32)/32) <= c <= floor((g+1)/32).
    for (int a = 0; a < 3; ++a) {
      cmin[a] = FloorDiv(gmin[a] - kChunkCells + (kChunkCells - 1), kChunkCells);
      cmax[a] = FloorDiv(gmax[a] + 1, kChunkCells);
    }
    for (int z = cmin.z; z <= cmax.z; ++z)
      for (int y = cmin.y; y <= cmax.y; ++y)
        for (int x = cmin.x; x <= cmax.x; ++x) keys.insert({x, y, z});
  }

  job.list.assign(keys.begin(), keys.end());
  job.results.resize(job.list.size());
  job.per.resize(job.list.size());
  Job* j = &job;
  job.chunks = std::make_unique<enki::TaskSet>(static_cast<uint32_t>(j->list.size()), [j](enki::TaskSetPartition range, uint32_t) {
    for (uint32_t i = range.start; i < range.end; ++i)
      j->results[i] = BuildChunk(*j->sdf, j->layout.params, j->list[i], &j->per[i], j->keepDebug);
  });
  job.chunks->m_MinRange = 1;
}

bool CaveMesher::Poll()
{
  if (!job_ || !job_->prepare->GetIsComplete()) return false;
  Apply();
  return true;
}

void CaveMesher::Apply()
{
  Job& job = *job_;
  RegenStats stats;
  changed_.clear();
  if (job.full) {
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
    stats.rawTriangles += job.per[i].rawTriangles;
    stats.finalTriangles += job.per[i].finalTriangles;
  }
  stats.chunksRebuilt = static_cast<int>(job.list.size());
  stats.chunksTotal = static_cast<int>(chunks_.size());
  stats.wallMs = Ms(job.start, Clock::now());
  lastStats_ = stats;
  dirtyBounds_ = std::move(job.dirty);
  fullBuild_ = job.full;
  lastSdf_ = std::shared_ptr<const CaveSdf>(std::move(job.sdf));
  job_.reset();
}

RegenStats CaveMesher::Update(const Layout& layout)
{
  if (job_) {
    scheduler_->WaitforTask(job_->prepare.get());
    Apply();
  }
  Begin(layout);
  scheduler_->WaitforTask(job_->prepare.get());
  Apply();
  return lastStats_;
}

}  // namespace cave::carver
