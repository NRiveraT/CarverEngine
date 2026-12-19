#include "Surfels.h"
#include "Aabb.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace cave::carver {
namespace {
// RGBA8 atlas. The first eight slices contain 32768 three-word entries.
// Each word occupies one texel. Page zero is encoded as 1 (0 = empty).
constexpr int width = 120, header = 8, slots = 32768, probes = 16;
struct Key {
  uint32_t cell, owner, face;
  uint32_t Hash() const {
    uint32_t h = cell ^ (owner*0x9e3779b9u) ^ (face*0x85ebca6bu);
    h = (h^(h>>16))*0x7feb352du;
    h = (h^(h>>15))*0x846ca68bu;
    return (h^(h>>16)) & (slots-1);
  }
};
struct Entry {
  Key key{};
  uint32_t page = 0;
};
struct Grid {
  bool brick;
  int side, depth, tiles;
  explicit Grid(SurfaceLayout mode, int interior = 4) : brick(mode == SurfaceLayout::SparseBricks || mode == SurfaceLayout::Continuous),
      side(brick ? interior+2 : 10), depth(brick ? side : 1), tiles(width/side) {}
  int Capacity() const { return tiles*tiles*(60/depth); }
  glm::ivec3 Base(int page) const {
    return {page%tiles*side,page/tiles%tiles*side,page/(tiles*tiles)*depth};
  }
  glm::ivec3 Span() const { return {side-2,side-2,brick ? side-2 : 2}; }
};

struct Address {
  glm::ivec3 tile;
  glm::vec3 local;
  uint32_t owner, face;
};

Address Locate(const SkyVolume& v, const Grid& grid, glm::vec3 p, glm::vec3 n, uint32_t id)
{
  auto a = glm::abs(n);
  int axis = a.y > a.x ? 1 : 0;
  if (a.z > a[axis]) axis = 2;
  auto point = (p-v.origin)/v.cell;
  // Virtual pages project onto the dominant plane. Keep discrete depth
  // bands and separate owners so parallel sheets can occupy the same UV.
  if (!grid.brick) point = {point[(axis+1)%3],point[(axis+2)%3],point[axis]};
  const auto span = grid.Span();
  const auto tile = glm::ivec3(glm::floor(point/glm::vec3(span)));
  auto local = point - glm::vec3(tile*span) + 0.5f;
  if (!grid.brick) local.z = 0;
  return {tile,local,grid.brick ? 0u : id,uint32_t(axis + (n[axis] < 0 ? 3 : 0))};
}

bool InRange(glm::ivec3 tile)
{
  return glm::all(glm::greaterThanEqual(tile,glm::ivec3(0))) &&
         glm::all(glm::lessThan(tile,glm::ivec3(1024)));
}
Key MakeKey(const Address& a, glm::ivec3 t)
{
  return {uint32_t(t.x + 1024*t.y + 1048576*t.z),a.owner,a.face};
}

int Find(std::vector<Entry>& table, Key k, uint32_t* count = nullptr)
{
  for (uint32_t i = 0, h = k.Hash(); i < probes; ++i) {
    auto& e = table[(h+i)&(slots-1)];
    if (!e.page) {
      if (!count) return -1;
      e = {k,++*count};
    }
    if (e.key.cell == k.cell && e.key.owner == k.owner && e.key.face == k.face)
      return int(e.page)-1;
  }
  return -1;
}

size_t Index(glm::ivec3 q) { return (size_t(q.z)*width+q.y)*width+q.x; }
void Write(uint8_t* t, uint32_t word)
{
  for (int b = 0; b < 4; ++b) t[b] = uint8_t(word >> (8*b));
}
uint32_t Word(const uint8_t* t)
{
  return uint32_t(t[0]) | uint32_t(t[1])<<8 | uint32_t(t[2])<<16 | uint32_t(t[3])<<24;
}
struct Sum { glm::vec4 first{0},second{0}; };

// One optional 6^3 detail page overlays the 4^3 interior of a base brick.
// The base gutters stay intact. Fade detail out before its edges so an
// adjacent brick can remain coarse without creating a discontinuity.
struct Priority {
  glm::vec3 lo{1e30f}, hi{0};
  float noise = 0;
  unsigned count = 0;
  void Add(const SurfelLight& light) {
    const auto rgb = light.first+light.second;
    lo = glm::min(lo,rgb);
    hi = glm::max(hi,rgb);
    noise += light.variance;
    ++count;
  }
  float Score() const {
    if (count < 4) return 0;
    return glm::length(hi-lo)/(.03f+glm::length(hi)+std::sqrt(noise/count));
  }
};

static void AddDetail(const Grid& grid, unsigned page, const Address& a,
                      const SurfelLight& l, float area, std::vector<Sum>& sums)
{
  const auto local = (a.local-.5f)*1.5f-.5f;
  const auto base = glm::ivec3(glm::floor(local));
  const auto f = glm::fract(local);
  for (int k=0; k<8; ++k) {
    const glm::ivec3 bit(k&1,(k>>1)&1,k>>2);
    const auto q = base+bit;
    if (glm::any(glm::lessThan(q,glm::ivec3(0))) || glm::any(glm::greaterThanEqual(q,glm::ivec3(6)))) continue;
    const auto w = glm::mix(1.f-f,f,glm::vec3(bit));
    const float weight = w.x*w.y*w.z*area;
    auto& cell = sums[Index(grid.Base(page)+q)];
    cell.first += glm::vec4(l.first,1)*weight;
    cell.second += glm::vec4(l.second,l.accessibility)*weight;
  }
}

// Scatter to the owning page and to the one-texel gutters of adjacent
// resident pages. Only occupied pages receive a physical allocation.
bool Splat(const Grid& g, const Address& a, const SurfelLight& l, float area,
           std::vector<Entry>& table, std::vector<Sum>& sums, uint32_t* allocate = nullptr,
           float facing = 1.f)
{
  const glm::ivec3 base(glm::floor(a.local));
  const auto f = glm::fract(a.local);
  for (int k = 0; k < (g.brick ? 8 : 4); ++k) {
    const glm::ivec3 bit(k&1,(k>>1)&1,k>>2);
    const auto q = base+bit;
    const auto w = glm::mix(1.f-f,f,glm::vec3(bit));
    // Preserve Dense's rounding order before RGBA8 quantization.
    const float weight = w.x*w.y*w.z*facing*facing*area;
    if (weight <= 0) continue;
    const auto span = g.Span();
    glm::ivec3 lo(0),hi(0);
    for (int d = 0; d < (g.brick ? 3 : 2); ++d) {
      if (q[d] <= 1) lo[d] = -1;
      if (q[d] >= span[d]) hi[d] = 1;
    }
    for (int z = lo.z; z <= hi.z; ++z)
      for (int y = lo.y; y <= hi.y; ++y)
        for (int x = lo.x; x <= hi.x; ++x) {
          const glm::ivec3 shift(x,y,z);
          if (!InRange(a.tile+shift)) continue;
          const int page = Find(table,MakeKey(a,a.tile+shift),allocate);
          if (allocate) {
            if (page < 0 || page >= g.Capacity()) return false;
            continue;
          }
          if (page < 0) continue;
          auto& sum = sums[Index(g.Base(page)+q-shift*span)];
          sum.first += glm::vec4(l.first,1)*weight;
          sum.second += glm::vec4(l.second,l.accessibility)*weight;
        }
  }
  return true;
}
}  // namespace

BrickFit MeasureBricks(const SurfelSet& set, int interior, const std::atomic<bool>* cancel)
{
  if ((interior != 4 && interior != 6 && interior != 8) || !set.count || set.count > SurfelSet::limit) return {};
  const Grid grid(SurfaceLayout::Continuous,interior);
  SkyVolume v;
  Aabb bounds;
  for (const auto& batch : set.batches)
    for (const auto& sample : batch->samples) bounds.Expand(sample.position);
  if (!bounds.Valid()) return {};
  std::vector<Entry> table(slots);
  std::vector<Sum> empty;
  v.cell = std::max(set.targetSpacing,float(std::sqrt(set.area/set.count)));
  if (!(v.cell > 0) || !std::isfinite(v.cell)) return {};
  for (int attempt=0; attempt<96; ++attempt,v.cell*=1.2f) {
    if (glm::any(glm::greaterThan((bounds.max-bounds.min)/v.cell,glm::vec3(2040)))) continue;
    v.origin = (glm::floor(bounds.min/v.cell)-2.f)*v.cell;
    std::fill(table.begin(),table.end(),Entry{});
    v.pageCount = 0;
    bool fits = true;
    for (const auto& batch : set.batches) {
      if (!fits) break;
      for (const auto& s : batch->samples) {
        if (cancel && cancel->load()) return {};
        auto a = Locate(v,grid,s.position,s.normal,batch->owner.id);
        if (!InRange(a.tile)) { fits = false; break; }
        for (int axis=0; axis<3; ++axis) {
          float weight = std::abs(s.normal[axis]);
          if (weight <= .001f) continue;
          a.face = axis+(s.normal[axis] < 0 ? 3 : 0);
          if (!Splat(grid,a,{},s.area,table,empty,&v.pageCount,weight)) { fits = false; break; }
        }
        if (!fits) break;
      }
    }
    if (fits && v.pageCount) return {v.pageCount,unsigned(grid.Capacity()),v.cell};
  }
  return {};
}

std::shared_ptr<const SkyVolume> PackSurfacePages(const SurfelSet& set, SurfaceLayout mode,
                                                 const std::atomic<bool>* cancel)
{
  if (mode == SurfaceLayout::Dense) return ReconstructSurfels(set,cancel);
  if (!set.count || set.count > SurfelSet::limit || set.batches.size()!=set.lighting.size()) return {};
  auto stopped = [&] { return cancel && cancel->load(); };
  auto field = std::make_shared<SkyVolume>();
  field->layout = mode;
  const Grid g(mode);
  Aabb bounds;
  for (size_t i = 0; i < set.batches.size(); ++i) {
    if (stopped() || set.batches[i]->samples.size()!=set.lighting[i].size()) return {};
    for (const auto& s : set.batches[i]->samples) bounds.Expand(s.position);
  }
  if (!bounds.Valid()) return {};
  field->cell = std::max(set.targetSpacing,float(std::sqrt(set.area/set.count)));
  if (!(field->cell > 0) || !std::isfinite(field->cell)) return {};
  std::vector<Entry> table(slots);
  const bool adaptive = set.adaptive && mode == SurfaceLayout::Continuous;
  std::vector<Priority> priority(adaptive ? g.Capacity() : 0);
  std::vector<unsigned> detail(priority.size());
  auto visit = [&](bool allocate, std::vector<Sum>& sums) {
    for (size_t i = 0; i < set.batches.size(); ++i) {
      const auto& b = *set.batches[i];
      for (size_t j = 0; j < b.samples.size(); ++j) {
        if (stopped()) return false;
        const auto& s = b.samples[j];
        auto a = Locate(*field,g,s.position,s.normal,b.owner.id);
        if (!InRange(a.tile)) return false;
        if (mode == SurfaceLayout::Continuous) {
          // Allocate the entire interpolation footprint, even when no surfel
          // center lies in a neighbor. Both passes visit identical gutters.
          for (int axis = 0; axis < 3; ++axis) {
            const float facing = std::abs(s.normal[axis]);
            if (facing <= 0.001f) continue;
            a.face = axis + (s.normal[axis] < 0 ? 3 : 0);
            if (!Splat(g,a,set.lighting[i][j],s.area,table,sums,
                       allocate ? &field->pageCount : nullptr,facing)) return false;
            if (adaptive) {
              const int page = Find(table,MakeKey(a,a.tile));
              if (page < 0 || page >= g.Capacity()) return false;
              if (allocate) priority[page].Add(set.lighting[i][j]);
              else if (detail[page]) AddDetail(g,detail[page]-1,a,set.lighting[i][j],s.area,sums);
            }
          }
        } else if (allocate) {
          const int page = Find(table,MakeKey(a,a.tile),&field->pageCount);
          if (page < 0 || page >= g.Capacity()) return false;
        } else Splat(g,a,set.lighting[i][j],s.area,table,sums);
      }
    }
    return true;
  };
  std::vector<Sum> sums;
  for (int attempt = 0; attempt < 96; ++attempt,field->cell *= 1.2f) {
    if (stopped()) return {};
    if (glm::any(glm::greaterThan((bounds.max-bounds.min)/field->cell,glm::vec3(2040)))) continue;
    field->origin = (glm::floor(bounds.min/field->cell)-(mode == SurfaceLayout::Continuous ? 2.f : 1.f))*field->cell;
    field->pageCount = 0;
    std::fill(table.begin(),table.end(),Entry{});
    std::fill(priority.begin(),priority.end(),Priority{});
    if (!visit(true,sums) || !field->pageCount) continue;
    if (adaptive) {
      std::vector<std::pair<float,unsigned>> ranks;
      ranks.reserve(field->pageCount);
      for (unsigned p=0; p<field->pageCount; ++p) {
        const float score = priority[p].Score();
        if (score > .12f) ranks.emplace_back(-score,p);
      }
      std::sort(ranks.begin(),ranks.end());
      for (const auto& candidate : ranks) {
        if (field->pageCount >= unsigned(g.Capacity())) break;
        detail[candidate.second] = ++field->pageCount;
        ++field->detailPages;
      }
    }
    field->allocationRetries = attempt;
    field->pageCapacity = g.Capacity();
    const int plane = g.tiles*g.tiles;
    const int layers = ((int(field->pageCount)+plane-1)/plane)*g.depth;
    field->dims = {width,width,header+2*layers};
    const size_t stride = width*width*layers;
    sums.resize(stride);
    if (!visit(false,sums)) return {};
    field->texels.resize(size_t(width)*width*field->dims.z*4);
    auto* bytes = field->texels.data();
    for (size_t i = 0; i < table.size(); ++i) {
      const auto& e = table[i];
      Write(bytes+i*12,e.key.cell);
      Write(bytes+i*12+4,e.key.owner);
      // Face occupies three bits. The remaining 13 hold a one-based
      // detail page index, bounded by the same 4000-page atlas.
      const unsigned child = adaptive && e.page ? detail[e.page-1] : 0;
      Write(bytes+i*12+8,e.page | (e.key.face<<16) | (child<<19));
    }
    // One byte per page in unused header space. Even a full 6^3 brick
    // fits in a byte. No extra texture, descriptor, or per-frame allocation.
    static_assert(slots*12 + 8640 <= width*width*header*4);
    auto* occupancy = bytes+slots*12;
    for (size_t i = 0; i < stride; ++i) {
      const auto& s = sums[i];
      if (s.first.w <= 0) continue;
      ++field->occupiedCells;
      const size_t page = (i%width)/g.side + ((i/width)%width)/g.side*g.tiles +
                          (i/(width*width))/g.depth*plane;
      ++occupancy[page];
      auto* p = bytes+4*(width*width*header+i);
      auto encode = [&](float x) {
        const float value = std::log2(1.f+64.f*std::max(0.f,x)/s.first.w)/12.f;
        return uint8_t(std::lround(std::clamp(value,0.f,1.f)*255.f));
      };
      for (int c = 0; c < 3; ++c) {
        p[c] = encode(s.first[c]);
        p[4*stride+c] = encode(s.second[c]);
      }
      p[3] = 255;
      p[4*stride+3] = uint8_t(std::lround(std::clamp(s.second.w/s.first.w,0.f,1.f)*255.f));
    }
    return field;
  }
  return {};
}

static bool ReadDirection(const SkyVolume& field, const Grid& g, const Address& a, Sum& sum)
{
  if (!InRange(a.tile)) return false;
  const auto key = MakeKey(a,a.tile);
  const auto* bytes = field.texels.data();
  for (uint32_t i = 0, h = key.Hash(); i < probes; ++i) {
    const auto* e = bytes+12*((h+i)&(slots-1));
    const auto tag = Word(e+8), page = tag&65535u;
    if (!page) return false;
    if (Word(e)!=key.cell || Word(e+4)!=key.owner || ((tag>>16)&7u)!=key.face) continue;
    if (page > field.pageCount) return false;
    auto sample = [&](unsigned id, glm::vec3 local) {
    Sum value;
    const auto base = g.Base(id-1) + glm::ivec3(glm::floor(local)) + glm::ivec3(0,0,header);
    const auto f = glm::fract(local);
    const size_t stride = width*width*((field.dims.z-header)/2);
    for (int k = 0; k < (g.brick ? 8 : 4); ++k) {
      const glm::ivec3 bit(k&1,(k>>1)&1,k>>2);
      const auto w = glm::mix(1.f-f,f,glm::vec3(bit));
      const auto* p = bytes + 4*Index(base+bit);
      for (int c = 0; c < 4; ++c) {
        value.first[c] += p[c]*w.x*w.y*w.z;
        value.second[c] += p[4*stride+c]*w.x*w.y*w.z;
      }
    }
    return value;
    };
    sum = sample(page,a.local);
    const auto child = tag>>19;
    if (child && child <= field.pageCount && field.layout == SurfaceLayout::Continuous) {
      const auto p = a.local-.5f;
      const auto edge = glm::min(p,4.f-p);
      const float fade = glm::smoothstep(0.f,.75f,std::min({edge.x,edge.y,edge.z}));
      const auto fine = sample(child,glm::clamp(p*1.5f-.5f,0.f,4.99999f));
      const float blend = fade*glm::smoothstep(.25f,.9f,fine.first.w/255.f);
      if (fine.first.w > 0) {
        const float scale = sum.first.w/fine.first.w;
        sum.first = glm::mix(sum.first,fine.first*scale,blend);
        sum.second = glm::mix(sum.second,fine.second*scale,blend);
      }
    }
    return true;
  }
  return false;
}

bool ReadSurfacePage(const SkyVolume& field, glm::vec3 point, glm::vec3 normal,
                     uint32_t objectId, SurfelLight& result)
{
  if (field.layout == SurfaceLayout::Dense || !ValidSurfaceVolume(field)) return false;
  const Grid g(field.layout);
  auto a = Locate(field,g,point,normal,objectId);
  Sum sum;
  if (field.layout == SurfaceLayout::Continuous) {
    for (int axis = 0; axis < 3; ++axis) {
      const float w = normal[axis]*normal[axis];
      a.face = axis + (normal[axis] < 0 ? 3 : 0);
      Sum channel;
      if (w > 0 && ReadDirection(field,g,a,channel)) {
        sum.first += channel.first*w;
        sum.second += channel.second*w;
      }
    }
  } else if (!ReadDirection(field,g,a,sum)) return false;
  if (sum.first.w <= 2.55f) return false;
  auto decode = [&](glm::vec4 v) {
    return (glm::exp2(12.f*glm::vec3(v)/sum.first.w)-1.f)/64.f;
  };
  result.first = decode(sum.first);
  result.second = decode(sum.second);
  result.accessibility = sum.second.w/sum.first.w;
  return true;
}
}  // namespace cave::carver
