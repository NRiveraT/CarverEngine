#include "SkyVisibility.h"
#include "WorldLighting.h"

#include <carver/Exterior.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <execution>
#include <numeric>

namespace cave::carver {

namespace {

// Cosine-weighted directions over the upper hemisphere (a Fibonacci spiral:
// even coverage, the same every bake so results don't flicker).
std::vector<glm::vec3> SkyDirections(int n)
{
  std::vector<glm::vec3> dirs;
  const float golden = 2.39996323f;
  for (int k = 0; k < n; ++k) {
    const float u = (k + 0.5f) / n;
    const float r = std::sqrt(u);
    const float phi = k * golden;
    dirs.emplace_back(r * std::cos(phi), std::sqrt(std::max(1.0f - u, 0.0f)), r * std::sin(phi));
  }
  return dirs;
}

}  // namespace

static bool PackVisibility(SkyVolume& volume, const std::vector<float>& sky, const std::vector<float>& sun,
                           const std::atomic<bool>* cancel);

std::shared_ptr<SkyVolume> BakeSkyVisibility(const CaveSdf& sdf, const glm::vec3& sunDirIn, const SkyVisibilitySettings& settings,
                                             const std::atomic<bool>* cancel, SkyVisibilityStats* stats, SkyUpdate* update)
{
  const auto t0 = std::chrono::steady_clock::now();
  // The cave's bounds (not the air over the openings) and where it opens.
  Aabb bounds;
  bool any = false;
  std::vector<glm::vec3> openings;
  for (const SdfElement& e : sdf.Elements()) {
    if (e.id & kExteriorIdBit) {
      CaveSdf::ShapeInfo info;
      if (sdf.FindShape(e.id & ~kExteriorIdBit, info) && info.opens) openings.push_back(info.exit);
      continue;
    }
    if (!e.inflated.Valid()) continue;
    bounds.min = any ? glm::min(bounds.min, e.inflated.min) : e.inflated.min;
    bounds.max = any ? glm::max(bounds.max, e.inflated.max) : e.inflated.max;
    any = true;
  }
  if (!any) return nullptr;

  auto volume = std::make_shared<SkyVolume>();
  float cell = std::max(settings.cell, 0.1f);
  const glm::vec3 size = bounds.max - bounds.min;
  glm::ivec3 dims;
  for (;;) {
    dims = glm::max(glm::ivec3(glm::ceil(size / cell)) + 1, glm::ivec3(1));
    if (static_cast<int64_t>(dims.x) * dims.y * dims.z <= settings.maxCells) break;
    cell *= 1.25f;
  }
  volume->cell = cell;
  volume->dims = dims;
  volume->origin = bounds.min - glm::vec3(0.5f * cell);
  const size_t n = static_cast<size_t>(dims.x) * dims.y * dims.z;
  volume->texels.assign(n * 4, 0);
  for (size_t i = 0; i < n; ++i) volume->texels[i * 4 + 3] = 255;
  SkyVisibilityStats st;
  st.cells = static_cast<int>(n);
  st.openings = static_cast<int>(openings.size());
  auto finish = [&]() {
    st.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (stats) *stats = st;
    return volume;
  };
  const bool finite = sdf.HasShells() || sdf.StandaloneSolids();
  if (openings.empty() && !finite) return finish();  // sealed: no sky, no sun anywhere inside

  // Trace every open cell near an opening. -1: rock.
  const std::vector<glm::vec3> dirs = SkyDirections(std::max(settings.rays, 1));
  const glm::vec3 sunDir = glm::normalize(sunDirIn);
  const TerrainGrid* terrain = sdf.Terrain();
  const float maxT = settings.reach * 2.0f + 10.0f;
  const SkyCache* old = update ? update->previous.get() : nullptr;
  if (old && (old->origin != volume->origin || old->dims != dims || old->cell != cell ||
              old->sunDir != sunDir || old->rays != settings.rays || old->reach != settings.reach ||
              old->shells != finite || old->openings != openings || old->samples.size() != n))
    old = nullptr;
  if (update) {
    update->next = std::make_shared<SkyCache>();
    auto& cache = *update->next;
    cache.origin = volume->origin;
    cache.dims = dims;
    cache.cell = cell;
    cache.sunDir = sunDir;
    cache.rays = settings.rays;
    cache.reach = settings.reach;
    cache.shells = finite;
    cache.openings = openings;
    cache.samples.resize(n);
  }
  auto reachesSky = [&](const glm::vec3& q, const glm::vec3& d, Aabb& bounds) {
    float t = 0.0f;
    const bool hit = sdf.Raycast(q, d, maxT, t);
    bounds.Expand(q + d * (hit ? t : maxT));
    if (!hit) return true;
    return !finite && terrain && terrain->Air(q + d * t) < -0.25f;  // stopped in the air over the ground (the patch's limit)
  };
  std::vector<float> sky(n, 0.0f), sun(n, 0.0f);
  std::vector<int> slices(dims.z);
  std::iota(slices.begin(), slices.end(), 0);
  std::atomic<int> traced{0}, reused{0};
  std::for_each(std::execution::par, slices.begin(), slices.end(), [&](int z) {
    if (cancel && cancel->load()) return;
    for (int y = 0; y < dims.y; ++y)
      for (int x = 0; x < dims.x; ++x) {
        const size_t i = (static_cast<size_t>(z) * dims.y + y) * dims.x + x;
        const glm::vec3 q = volume->origin + (glm::vec3(x, y, z) + 0.5f) * cell;
        SkyCache::Sample scratch;
        auto& sample = update ? update->next->samples[i] : scratch;
        if (old) {
          const auto& prior = old->samples[i];
          const auto bounds = prior.rays.Inflated(cell);
          if (std::none_of(update->dirty.begin(), update->dirty.end(),
                           [&](const Aabb& change) { return bounds.Overlaps(change); })) {
            sample = prior;
            sky[i] = prior.sky;
            sun[i] = prior.sun;
            ++reused;
            continue;
          }
        }
        sample.rays.Expand(q);
        if (sdf.Eval(q) >= 0.0f) {
          sample.sky = sky[i] = -1.0f;
          continue;
        }
        float nearest = 1e30f;
        for (const glm::vec3& o : openings) nearest = std::min(nearest, glm::distance(o, q));
        if (nearest > settings.reach && !finite) continue;
        int seen = 0;
        for (const glm::vec3& d : dirs) seen += reachesSky(q, d, sample.rays) ? 1 : 0;
        sample.sky = sky[i] = static_cast<float>(seen) / dirs.size();
        sample.sun = sun[i] = sunDir.y > 0.0f && reachesSky(q, sunDir, sample.rays) ? 1.0f : 0.0f;
        ++traced;
      }
  });
  if (cancel && cancel->load()) return nullptr;
  st.traced = traced.load();
  st.reused = reused.load();

  if (!PackVisibility(*volume, sky, sun, cancel)) return {};
  return finish();
}

static bool PackVisibility(SkyVolume& output, const std::vector<float>& sky, const std::vector<float>& sun,
                           const std::atomic<bool>* cancel)
{
  auto* volume = &output;
  const auto dims = volume->dims;
  std::vector<int> slices(dims.z);
  std::iota(slices.begin(), slices.end(), 0);
  auto at = [&](int x, int y, int z) { return (static_cast<size_t>(z) * dims.y + y) * dims.x + x; };
  auto inside = [&](int x, int y, int z) { return x >= 0 && y >= 0 && z >= 0 && x < dims.x && y < dims.y && z < dims.z; };
  std::for_each(std::execution::par, slices.begin(), slices.end(), [&](int z) {
    for (int y = 0; y < dims.y; ++y)
      for (int x = 0; x < dims.x; ++x) {
        const size_t i = at(x, y, z);
        // Rock cells take their open neighbours' sky, so the lookup next to
        // a wall (it blends with the rock cells behind) isn't pulled down.
        float s = sky[i];
        if (s < 0.0f) {
          float sum = 0.0f;
          int count = 0;
          for (int dz = -1; dz <= 1; ++dz)
            for (int dy = -1; dy <= 1; ++dy)
              for (int dx = -1; dx <= 1; ++dx)
                if (inside(x + dx, y + dy, z + dz)) {
                  const float v = sky[at(x + dx, y + dy, z + dz)];
                  if (v >= 0.0f) sum += v, ++count;
                }
          s = count ? sum / count : 0.0f;
        }
        // Sun guard: sun anywhere in the 3 x 3 x 3 around. Bounce: the share
        // of sunlit cells in the 5 x 5 x 5 around, doubled.
        float guard = 0.0f, lit = 0.0f;
        for (int dz = -2; dz <= 2; ++dz)
          for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -2; dx <= 2; ++dx) {
              if (!inside(x + dx, y + dy, z + dz)) continue;
              const float v = sun[at(x + dx, y + dy, z + dz)];
              lit += v;
              if (std::abs(dx) <= 1 && std::abs(dy) <= 1 && std::abs(dz) <= 1) guard = std::max(guard, v);
            }
        const float bounce = std::min(lit / 125.0f * 2.0f, 1.0f);
        uint8_t* t = &volume->texels[i * 4];
        t[0] = static_cast<uint8_t>(std::lround(std::clamp(s, 0.0f, 1.0f) * 255.0f));
        // The SDF reference bake uses a dilated sun guard.
        t[1] = static_cast<uint8_t>(std::lround(guard * 255.0f));
        t[2] = static_cast<uint8_t>(std::lround(bounce * 255.0f));
      }
  });
  return !cancel || !cancel->load();
}

// Snap to world cells so small edits can retain a stable grid. Padding
// includes the normal offset, trilinear footprint and the bounce filter.
std::shared_ptr<SkyVolume> WorldGrid(const Aabb& bounds, const SkyVisibilitySettings& settings)
{
  if (!std::isfinite(settings.cell) || settings.cell <= 0 || !bounds.Valid() || settings.maxCells < 512 || settings.rays < 1 || settings.rays > 256) return {};
  auto grid = std::make_shared<SkyVolume>();
  float cell = std::max(settings.cell, 0.1f);
  for (int attempt = 0; attempt < 96; ++attempt, cell *= 1.25f) {
    const auto lo = glm::floor(bounds.min / cell) - 3.0f;
    const auto hi = glm::ceil(bounds.max / cell) + 3.0f;
    const auto size = hi - lo;
    if (!glm::all(glm::lessThanEqual(size, glm::vec3(1024, 1024, 256))) ||
        !glm::all(glm::greaterThanEqual(size, glm::vec3(1)))) continue;
    if (double(size.x) * size.y * size.z > std::min(settings.maxCells, 2000000)) continue;
    grid->origin = lo * cell;
    grid->dims = glm::ivec3(size);
    grid->cell = cell;
    return grid;
  }
  return {};
}

// Uniform sphere around an air probe. Each first hit supplies local occlusion
// and, if the visible face sees the sun, one diffuse reflection.
static void GatherIndirect(const WorldLighting& world, glm::vec3 p, glm::vec3 sun,
                           float cell, float farDistance, SkyCache::Sample& sample)
{
  static const auto directions = [] {
    std::array<glm::vec3, 16> rays;
    for (int i = 0; i < 16; ++i) {
      const float y = (i + 0.5f) / 8.f - 1.f;
      const float r = std::sqrt(1.f - y * y);
      const float phi = i * 2.39996323f;
      rays[i] = {r * std::cos(phi), y, r * std::sin(phi)};
    }
    return rays;
  }();
  const float reach = 3.f * cell;
  sample.probe.state = ProbeState::Air;
  float nearest = reach;
  int exits = 0;
  float occlusion = 0, bounce = 0;
  for (auto d : directions) {
    float distance = reach;
    glm::vec3 normal{}, color{};
    bool insideSolid = false;
    const bool hit = world.ClosestSurface(p, d, distance, normal, color, &insideSolid);
    const auto end = p + distance * d;
    sample.rays.Expand(end);
    if (!hit) continue;
    // An exit as the first crossing of a closed mesh starts inside it.
    // Such probes must not pull trilinear interpolation toward black.
    // Require independent directions in case one entry grazed a shared edge.
    if (insideSolid && ++exits >= 2) {
      sample.probe = {ProbeState::Solid};
      sample.sky = -1;
      return;
    }
    const float weight = 1.f - distance / reach;
    occlusion += weight * weight;
    if (normal == glm::vec3(0)) continue;
    if (distance < nearest) {
      nearest = distance;
      auto snorm = [](float v) { return static_cast<int8_t>(std::lround(127.f * glm::clamp(v, -1.f, 1.f))); };
      sample.probe = {ProbeState::Air, snorm(normal.x), snorm(normal.y), snorm(normal.z)};
    }
    // Store a weighted local plane for relighting without rebaking. Average
    // perpendicular distances rather than oblique ray lengths.
    const float w = weight / directions.size();
    sample.weight += w;
    sample.normal += w * normal;
    sample.albedo += w * color;
    sample.planeDistance += w * glm::dot(p - end, normal) / reach;
    const float cosine = glm::dot(normal, sun);
    if (sun.y <= 0 || cosine <= 0) continue;

    // Track the secondary ray too. Moving a distant roof can change a
    // reflection even if all visibility rays from the probe stay clear.
    const auto start = end + normal * 0.001f;
    float length = farDistance;
    if (!world.Occluded(start, sun, length)) {
      bounce += cosine * weight;
      sample.reflected += color * (cosine * w);
    }
    sample.rays.Expand(start);
    sample.rays.Expand(start + sun * length);
  }
  const float accessibility = 1.f - occlusion / directions.size();
  sample.sky *= accessibility;
  sample.reflected *= accessibility;
  sample.albedo *= accessibility;
  sample.bounce = accessibility * bounce / directions.size();
}

// Rotate the sampling pattern in world space so neighboring probes do
// not all miss the same narrow opening. Rebuilding a larger grid keeps
// the ray pattern of every cell that stayed in place.
static float SkyRotation(glm::ivec3 q)
{
  uint32_t h=uint32_t(q.x)*0x8da6b343u ^ uint32_t(q.y)*0xd8163841u ^ uint32_t(q.z)*0xcb1ab31fu;
  h ^= h>>16;
  h *= 0x7feb352du;
  h ^= h>>15;
  return float(h>>8)*(6.28318531f/16777216.f);
}

std::shared_ptr<SkyVolume> BakeWorldSamples(const WorldLighting& world, std::shared_ptr<SkyVolume> grid,
    glm::vec3 sun, const SkyVisibilitySettings& settings, const std::atomic<bool>* cancel,
    SkyVisibilityStats& stats, SkyUpdate& update)
{
  if (cancel && cancel->load()) return {};
  const auto start = std::chrono::steady_clock::now();
  const auto dims = grid->dims;
  const auto n = size_t(dims.x) * dims.y * dims.z;
  const auto cell = grid->cell;
  const auto dirs = SkyDirections(settings.rays);
  // The cosine spiral leaves a gap near the horizon. Uniform elevation
  // in y samples that region too. Weight by the cosine PDF ratio 2*y.
  std::array<glm::vec3,32> horizon;
  for(size_t i=0;i<horizon.size();++i) {
    const float y=(i+.5f)/horizon.size(), r=std::sqrt(1-y*y), angle=2.39996323f*i+.71f;
    horizon[i]={r*std::cos(angle),y,r*std::sin(angle)};
  }
  const auto sunDir = glm::dot(sun, sun) > 0 ? glm::normalize(sun) : glm::vec3(0);
  auto* old = update.previous.get();
  if (old && (old->origin != grid->origin || old->dims != dims || old->cell != cell ||
              old->sunDir != sunDir || old->rays != settings.rays || old->samples.size() != n ||
              old->parts.empty())) old = nullptr;
  update.next = std::make_shared<SkyCache>();
  auto& cache = *update.next;
  cache.origin = grid->origin;
  cache.dims = dims;
  cache.cell = cell;
  cache.rays = settings.rays;
  cache.sunDir = sunDir;
  cache.samples.resize(n);
  const float far = glm::length(glm::vec3(dims) * cell) + cell;
  std::atomic<int> traced{0}, reused{0};

  // Skip empty 4x4x4 tiles. A changed mesh can invalidate a remote tile
  // through the swept ray bounds even when the receiver itself did not move.
  const auto tiles = (dims + 3) / 4;
  std::vector<int> jobs(tiles.x * tiles.y * tiles.z);
  std::iota(jobs.begin(), jobs.end(), 0);
  // Spilled pages have one bounded cache. A sequential loop also propagates
  // disk errors normally instead of terminating in a parallel algorithm.
  auto dispatch=[&](auto visit) {
    if(world.Paged()) std::for_each(jobs.begin(),jobs.end(),visit);
    else std::for_each(std::execution::par,jobs.begin(),jobs.end(),visit);
  };
  dispatch([&](int id) {
    if (cancel && cancel->load()) return;
    const auto first = 4 * glm::ivec3(id % tiles.x, (id / tiles.x) % tiles.y, id / (tiles.x * tiles.y));
    const auto end = glm::min(first + 4, dims);
    const Aabb box{grid->origin + glm::vec3(first) * cell, grid->origin + glm::vec3(end) * cell};
    if (!world.NearSurface(box.Inflated(3 * cell))) return;
    for (int z = first.z; z < end.z; ++z)
      for (int y = first.y; y < end.y; ++y)
        for (int x = first.x; x < end.x; ++x) {
          if (cancel && cancel->load()) return;
          const size_t i = (size_t(z) * dims.y + y) * dims.x + x;
          auto& sample = cache.samples[i];
          const auto p = grid->origin + (glm::vec3(x, y, z) + 0.5f) * cell;
          if (old && old->samples[i].rays.Valid() &&
              std::none_of(update.dirty.begin(), update.dirty.end(), [&](const Aabb& change) {
                return old->samples[i].rays.Inflated(0.001f).Overlaps(change);
              })) {
            sample = old->samples[i];
            ++reused;
          } else {
            // A newly placed or removed wall can change the solid side even
            // if none of the hemisphere rays intersect it.
            const float band = 2.0f * cell;
            sample.rays = Aabb{p, p}.Inflated(band);
            if (world.InRock(p, band)) {
              sample.probe.state = ProbeState::Rock;
              sample.sky = -1;
              continue;
            }
            auto clear = [&](glm::vec3 d) {
              float distance = far;
              const bool blocked = world.Occluded(p, d, distance);
              sample.rays.Expand(p + d * distance);
              return !blocked;
            };
            const float phi=SkyRotation(glm::ivec3(glm::floor(p/cell)));
            const float cs=std::cos(phi), sn=std::sin(phi);
            auto visible=[&](glm::vec3 d) {
              return clear({cs*d.x-sn*d.z,d.y,sn*d.x+cs*d.z});
            };
            float seen=0;
            for(auto d:dirs) if(visible(d)) ++seen;
            size_t rays=dirs.size();
            if(seen<=2 && rays>=32) {
              for(auto d:horizon) if(visible(d)) seen+=2*d.y;
              rays+=horizon.size();
            }
            sample.sky=seen/rays;
            sample.sun = sunDir.y > 0 && clear(sunDir) ? 1.0f : 0.0f;
            GatherIndirect(world, p, sunDir, cell, far, sample);
            ++traced;
          }
        }
  });
  if (cancel && cancel->load()) return {};
  stats.traced = traced.load();
  stats.reused = reused.load();

  // Read immutable raw probes so filtering never accumulates across edits.
  // Leave the direct sun mask and reflector planes sharp at boundaries.
  grid->texels.assign(n * SkyVolume::worldStride, 0);
  grid->probes.resize(n);
  const glm::ivec3 steps[] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
  dispatch([&](int id) {
    const auto first = 4 * glm::ivec3(id % tiles.x, (id / tiles.x) % tiles.y, id / (tiles.x * tiles.y));
    const auto end = glm::min(first + 4, dims);
    auto index = [&](glm::ivec3 q) { return (size_t(q.z) * dims.y + q.y) * dims.x + q.x; };
    for (int z = first.z; z < end.z; ++z)
      for (int y = first.y; y < end.y; ++y)
        for (int x = first.x; x < end.x; ++x) {
          if (cancel && cancel->load()) return;
          const glm::ivec3 q(x,y,z);
          const size_t i = index(q);
          const auto& a = cache.samples[i];
          grid->probes[i] = a.probe;
          // Untraced cells have no visibility evidence. Exclude them from interpolation.
          if (a.sky < 0 || !a.rays.Valid()) continue;
          auto* rgba = grid->texels.data() + 4*i;
          rgba[3] = 255;
          const auto p = grid->origin + (glm::vec3(q) + 0.5f) * cell;
          float sum = 4, sky = sum * a.sky, bounce = sum * a.bounce;
          glm::vec3 reflected = sum * a.reflected;
          for (const auto step : steps) {
            const auto other = q + step;
            if (glm::any(glm::lessThan(other, glm::ivec3(0))) || glm::any(glm::greaterThanEqual(other, dims))) continue;
            const auto& b = cache.samples[index(other)];
            if (b.sky < 0 || !b.rays.Valid()) continue;
            float distance = cell;
            if (world.Occluded(p, glm::vec3(step), distance)) continue;
            const float difference = a.sky - b.sky;
            const float w = 1.f / (1.f + 16.f * difference * difference);
            sum += w;
            sky += w * b.sky;
            bounce += w * b.bounce;
            reflected += w * b.reflected;
          }
          auto encode = [](float value) {
            return static_cast<uint8_t>(std::lround(std::clamp(value, 0.f, 1.f) * 255.f));
          };
          // Keep faint sky light through interpolation. The fourth slab
          // already stores the reflector normal and has one free channel.
          const auto sky16=uint16_t(std::lround(std::clamp(sky/sum,0.f,1.f)*65535.f));
          rgba[0] = uint8_t(sky16 >> 8);
          rgba[12*n+3] = uint8_t(sky16 & 255);
          rgba[1] = encode(a.sun);
          rgba[2] = encode(bounce / sum);
          for (int c = 0; c < 3; ++c) {
            rgba[4*n+c] = encode(reflected[c] / sum);
            rgba[8*n+c] = encode(a.albedo[c]);
            rgba[12*n+c] = encode((a.normal[c] + a.weight) * 0.5f);
          }
          rgba[4*n+3] = encode(a.planeDistance);
          rgba[8*n+3] = encode(a.weight);
        }
  });
  if (cancel && cancel->load()) return {};
  stats.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  return grid;
}
}  // namespace cave::carver
