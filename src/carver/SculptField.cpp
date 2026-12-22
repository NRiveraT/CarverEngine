#include "SculptField.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace cave::carver {
namespace {
constexpr float units=512.f;
constexpr int coordinateLimit=1<<20; // keep sub-cell precision in float near the lattice
bool SpacingOK(float h) { return h>=.001f && h<=100.f; }
bool Contains(const Aabb& box,glm::vec3 p)
{
  return glm::all(glm::greaterThanEqual(p,box.min)) && glm::all(glm::lessThanEqual(p,box.max));
}
int Block(int n) { return n>=0 ? n/4 : -1-((-1-n)/4); }
int Offset(int x,int y,int z) { return (x&3)+4*(y&3)+16*(z&3); }
bool Cleared(const SculptBlock& b)
{
  return std::all_of(b.values.begin(),b.values.end(),[](int16_t s){return s==0;});
}

float MaxAxis(const glm::mat3& m)
{
  return std::max({glm::length(m[0]),glm::length(m[1]),glm::length(m[2])});
}

bool ValidGrid(const SculptGrid& grid)
{
  const auto a=grid.Basis();
  if (!(glm::determinant(a)>0.f) || !glm::all(glm::lessThanEqual(glm::abs(grid.offset),glm::vec3(1.e6f)))) return false;
  for (const auto& m:{a,glm::inverse(a)})
    for (int i=0;i<3;++i) if (!(glm::length(m[i])<=1.e5f)) return false;
  return true;
}
}

bool SculptLayer::Transform(const glm::mat3& basis,glm::vec3 offset)
{
  if (blocks.empty() || (basis==glm::mat3(1.f) && offset==glm::vec3(0))) return true;
  auto next=grids;
  // A grid is created only if there have been new strokes since the last
  // resize. Drag frames never interpolate or requantize sample values.
  const bool fresh=std::any_of(blocks.begin(),blocks.end(),[](const auto& b){return b.grid==0;});
  if (fresh) next.emplace_back();
  for (auto& grid:next) {
    const auto m=basis*grid.Basis();
    grid={m[0],m[1],m[2],basis*grid.offset+offset};
    if (!ValidGrid(grid)) return false;
  }
  grids=std::move(next);
  if (fresh) for (auto& b:blocks) if (!b.grid) b.grid=int(grids.size());
  return true;
}

bool SculptLayer::Scale(glm::vec3 factor)
{
  return Transform(glm::mat3(factor.x,0,0,0,factor.y,0,0,0,factor.z));
}

size_t SculptField::Hash::operator()(const Key& key) const noexcept
{
  size_t h=0;
  for (int n:key) h^=size_t(uint32_t(n))+0x9e3779b9u+(h<<6)+(h>>2);
  return h;
}

SculptField::SculptField(const SculptLayer& layer)
{
  if (layer.blocks.size()>SculptLayer::limit || layer.grids.size()>layer.blocks.size() ||
      layer.lifts.size()>layer.blocks.size())
    throw std::length_error("Too many sculpt blocks in layer");
  if (!(layer.blocks.empty() && layer.spacing==0) && !SpacingOK(layer.spacing))
    throw std::invalid_argument("Invalid sculpt sample spacing");
  layer_=layer;
  Reindex();
}

float SculptField::Pitch(int level) const
{
  return std::ldexp(layer_.spacing,level);
}

int SculptField::Level(float radius) const
{
  int level=0;
  // Keep the brush stencil bounded while retaining small-brush edits
  // in their original high-resolution bands.
  while (level<lastLevel && radius>6.f*Pitch(level)) ++level;
  return level;
}

Aabb SculptField::Box(const SculptBlock& b,float baseSpacing)
{
  const float pitch=std::ldexp(baseSpacing,b.level);
  const glm::vec3 origin=glm::vec3(b.x,b.y,b.z)*4.f;
  // One node of support on both sides of the four stored nodes.
  return {(origin-1.f)*pitch,(origin+4.f)*pitch};
}

Aabb SculptField::LocalBox(const SculptBlock& b) const
{
  auto box=Box(b,Pitch());
  if (!b.grid) return box;
  if (!liftIndex_.empty() && lifted_[b.grid]) {
    // Include the trilinear halo. The bilinear offset between any two
    // lattice columns stays between the minimum and maximum at the nodes.
    float lo=1.e6f,hi=-1.e6f;
    for (int dz=-1;dz<=1;++dz) for (int dx=-1;dx<=1;++dx) {
      const auto it=liftIndex_.find({b.x+dx,0,b.z+dz,b.level,b.grid});
      if (it==liftIndex_.end()) continue;
      const auto& v=layer_.lifts[it->second].values;
      for (int z=dz<0?3:0;z<=(dz>0?0:3);++z)
        for (int x=dx<0?3:0;x<=(dx>0?0:3);++x) {
          lo=std::min(lo,v[x+4*z]);
          hi=std::max(hi,v[x+4*z]);
        }
    }
    box.min.y+=lo;
    box.max.y+=hi;
  }
  const auto& g=layer_.grids[b.grid-1];
  const auto center=g.offset+g.Basis()*(.5f*(box.max+box.min));
  const auto half=.5f*(box.max-box.min);
  const auto ext=glm::abs(g.x)*half.x+glm::abs(g.y)*half.y+glm::abs(g.z)*half.z;
  return {center-ext,center+ext};
}

float SculptField::LocalPitch(const SculptBlock& b) const
{
  // Spacing between parallel sample planes, including a rotated stretch.
  return Pitch(b.level)/maxFrequency_[b.grid];
}

bool SculptField::Valid(const SculptBlock& b,float baseSpacing)
{
  if (b.level<0 || b.level>lastLevel || !SpacingOK(baseSpacing)) return false;
  for (int n:{b.x,b.y,b.z}) if (n < -coordinateLimit || n>=coordinateLimit) return false;
  const float pitch=std::ldexp(baseSpacing,b.level);
  if (pitch>100.f) return false;
  const Aabb box=Box(b,baseSpacing);
  return Contains({glm::vec3(-1.e6f),glm::vec3(1.e6f)},box.min) &&
         Contains({glm::vec3(-1.e6f),glm::vec3(1.e6f)},box.max);
}

const SculptBlock* SculptField::Find(const Key& key) const
{
  auto it=index_.find(key);
  return it==index_.end() ? nullptr : &layer_.blocks[it->second];
}

void SculptField::AddIndex(size_t slot)
{
  const auto& b=layer_.blocks[slot];
  if (!Valid(b,layer_.spacing) || !index_.emplace(KeyOf(b),slot).second)
    throw std::invalid_argument("Invalid or repeated sculpt block");
  if (!layer_.enabled) return;
  const auto code=b.grid*(lastLevel+1)+b.level;
  auto band=std::lower_bound(bands_.begin(),bands_.end(),code,
      [](const Band& a,int code){return a.code<code;});
  if (band==bands_.end() || band->code!=code)
    band=bands_.insert(band,Band{code,b.grid,b.level,Pitch(b.level),{},{}});
  const Aabb box=Box(b,layer_.spacing);
  const auto local=LocalBox(b);
  band->source.Expand(box);
  band->box.Expand(local);
  bounds_.Expand(local);
}

void SculptField::Reindex()
{
  if (layer_.grids.size()>layer_.blocks.size()) throw std::invalid_argument("Too many sculpt grids");
  inverse_.assign(1,glm::mat3(1));
  maxFrequency_.assign(1,1.f);
  for (const auto& g:layer_.grids) {
    if (!ValidGrid(g)) throw std::invalid_argument("Invalid sculpt grid");
    inverse_.push_back(glm::inverse(g.Basis()));
    maxFrequency_.push_back(MaxAxis(glm::transpose(inverse_.back())));
  }
  liftIndex_.clear();
  lifted_.assign(inverse_.size(),false);
  std::vector<bool> occupied(layer_.lifts.size());
  for (size_t i=0;i<layer_.lifts.size();++i) {
    const auto& a=layer_.lifts[i];
    if (a.grid<=0 || size_t(a.grid)>=lifted_.size() ||
        !liftIndex_.emplace(Key{a.x,0,a.z,a.level,a.grid},i).second)
      throw std::invalid_argument("Invalid or repeated sculpt projection");
    for (float v:a.values) if (!(std::abs(v)<=1.e6f))
      throw std::invalid_argument("Invalid sculpt lift");
    lifted_[a.grid]=true;
  }
  std::vector<bool> used(inverse_.size());
  used[0]=true;
  for (const auto& b:layer_.blocks) {
    if (size_t(b.grid)>=used.size()) throw std::invalid_argument("Unknown sculpt grid");
    used[b.grid]=true;
    if (lifted_[b.grid]) {
      auto it=liftIndex_.find({b.x,0,b.z,b.level,b.grid});
      if (it==liftIndex_.end()) throw std::invalid_argument("Missing sculpt projection");
      occupied[it->second]=true;
    }
  }
  if (std::find(occupied.begin(),occupied.end(),false)!=occupied.end())
    throw std::invalid_argument("Unused sculpt projection");
  if (std::find(used.begin(),used.end(),false)!=used.end()) throw std::invalid_argument("Empty sculpt grid");
  index_.clear();
  index_.reserve(layer_.blocks.size());
  bounds_={};
  bands_.clear();
  for (size_t i=0;i<layer_.blocks.size();++i) AddIndex(i);
}

float SculptField::Sample(glm::vec3 p) const
{
  return Sample(p,[](const glm::mat3& m,float){return glm::length(m[1]);});
}

float SculptField::Lift(glm::vec2 q,const Band& band) const
{
  const auto a=glm::ivec2(glm::floor(q));
  const auto f=q-glm::vec2(a);
  float sum=0,weight=0;
  for (int z=0;z<2;++z) for (int x=0;x<2;++x) {
    const int ix=a.x+x,iz=a.y+z;
    const auto it=liftIndex_.find({Block(ix),0,Block(iz),band.level,band.grid});
    if (it==liftIndex_.end()) continue;
    const float w=(x?f.x:1.f-f.x)*(z?f.y:1.f-f.y);
    sum+=w*layer_.lifts[it->second].values[(ix&3)+4*(iz&3)];
    weight+=w;
  }
  // Empty neighbours have no stroke. Extend the last valid displacement
  // through the falloff instead of pulling the border down to zero.
  return weight>0 ? sum/weight : 0.f;
}

float SculptField::Tap(glm::vec3 p,const Band& band) const
{
  if (band.grid) {
    p=inverse_[band.grid]*(p-layer_.grids[band.grid-1].offset);
    // Inverting a rotated AABB can land far outside the source grid.
    // Reject before the float-to-integer conversion.
    if (lifted_[band.grid]) {
      if (!(p.x>=band.source.min.x && p.x<=band.source.max.x &&
            p.z>=band.source.min.z && p.z<=band.source.max.z)) return 0.f;
      p.y-=Lift(glm::vec2(p.x,p.z)/band.pitch,band);
    }
    if (!Contains(band.source,p)) return 0.f;
  }
  const auto q=p/band.pitch;
  const auto base=glm::ivec3(glm::floor(q));
  const glm::vec3 f=q-glm::vec3(base);
  // Most cells are wholly inside a block. Only look up the other
  // blocks when crossing their faces, including at negative coordinates.
  const Key key{Block(base.x),Block(base.y),Block(base.z),band.level,band.grid};
  if (f==glm::vec3(0)) {
    // World edits and unrotated terrain often land exactly on the
    // extraction lattice. This is also the common brush readback path.
    if (const auto* block=Find(key))
      return block->values[Offset(base.x,base.y,base.z)]*(band.pitch/units);
    return 0.f;
  }
  const int nx=(base.x&3)==3, ny=(base.y&3)==3, nz=(base.z&3)==3;
  const SculptBlock* taps[2][2][2];
  for (int z=0;z<=nz;++z) for (int y=0;y<=ny;++y) for (int x=0;x<=nx;++x)
    taps[z][y][x]=Find({key[0]+x,key[1]+y,key[2]+z,key[3],key[4]});
  float sum=0;
  for (int z=0;z<2;++z) for (int y=0;y<2;++y) for (int x=0;x<2;++x) {
    const auto* block=taps[z*nz][y*ny][x*nx];
    if (!block) continue;
    const float w=(x?f.x:1.f-f.x)*(y?f.y:1.f-f.y)*(z?f.z:1.f-f.z);
    sum+=w*block->values[Offset(base.x+x,base.y+y,base.z+z)];
  }
  return sum*(band.pitch/units);
}

void SculptField::ChangesSince(const SculptField* previous,std::vector<Aabb>& dirty,float pad) const
{
  const bool sameGrid=previous && !previous->Empty() && !Empty() && previous->Pitch()==Pitch() &&
                      previous->layer_.grids==layer_.grids && previous->layer_.lifts==layer_.lifts;
  if (!Empty()) for (const auto& b:layer_.blocks) {
    const auto* old=sameGrid ? previous->Find(KeyOf(b)) : nullptr;
    if (!old || old->values!=b.values) dirty.push_back(LocalBox(b).Inflated(pad));
  }
  // A changed block at the same pitch has the same footprint. Old-only
  // and moved footprints must be cleared when undoing or muting edits.
  if (previous && !previous->Empty()) for (const auto& b:previous->Data().blocks)
    if (!sameGrid || !Find(KeyOf(b))) dirty.push_back(previous->LocalBox(b).Inflated(pad));
}

SculptField::Result SculptField::Apply(int level,std::span<const Change> changes,size_t maxBlocks)
{
  if (!layer_.enabled || changes.empty()) return Result::NoChange;
  if (level<0 || level>lastLevel || !SpacingOK(Pitch())) return Result::Full;
  const float scale=units/Pitch(level);
  maxBlocks=std::min(maxBlocks,SculptLayer::limit);
  // Stage whole touched blocks. A limit failure anywhere rejects the dab
  // before changing either the layer data or the spatial index.
  Index touched;
  std::vector<SculptBlock> pending;
  for (const auto& [point,delta]:changes) {
    const float amount=std::round(delta*scale);
    if (amount==0) continue;
    if (!(amount>=-65535.f && amount<=65535.f)) return Result::Full;
    const Key key{Block(point.x),Block(point.y),Block(point.z),level};
    const auto [it,fresh]=touched.try_emplace(key,pending.size());
    if (fresh) {
      if (pending.size()>=SculptLayer::limit) return Result::Full;
      const auto* current=Find(key);
      SculptBlock b=current?*current:SculptBlock{key[0],key[1],key[2],level};
      if (!current && !Valid(b,Pitch())) return Result::Full;
      pending.push_back(b);
    }
    auto& value=pending[it->second].values[Offset(point.x,point.y,point.z)];
    const int next=int(value)+int(amount);
    if (next<std::numeric_limits<int16_t>::min() || next>std::numeric_limits<int16_t>::max())
      return Result::Full;
    value=int16_t(next);
  }

  size_t count=layer_.blocks.size();
  bool remove=false, changed=false;
  for (const auto& b:pending) {
    const auto* current=Find(KeyOf(b));
    if (current && current->values==b.values) continue;
    if (Cleared(b)) {
      if (!current) continue;
      --count;
      remove=true;
    } else if (!current) ++count;
    changed=true;
  }
  if (!changed) return Result::NoChange;
  if (count>maxBlocks) return Result::Full;
  auto& blocks=layer_.blocks;
  for (const auto& b:pending)
    if (const auto it=index_.find(KeyOf(b)); it!=index_.end()) blocks[it->second]=b;
  if (remove) {
    std::erase_if(blocks,[](const auto& b){return !b.grid && Cleared(b);});
    Reindex();
  }
  for (const auto& b:pending) if (!Cleared(b) && !Find(KeyOf(b))) {
    blocks.push_back(b);
    AddIndex(blocks.size()-1);
  }
  return Result::Changed;
}

} // namespace cave::carver
