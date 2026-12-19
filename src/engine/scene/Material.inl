// Included once by Scene.cpp. No device or editor dependencies.
#include "TextureDetail.h"
#include <engine/Paths.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 2048
#define STB_IMAGE_IMPLEMENTATION
#include "../../../third_party/stb/stb_image.h"

namespace cave {
namespace {
std::string PageName(const std::string& path,bool color) {
  return (color ? "s:" : "l:")+path;
}
// Imported paths are content-addressed. Author-edited maps always read
// their source. Preview reads have a fixed byte count and no image decode.
std::filesystem::path PreviewPath(const std::string& key) {
  if (!key.substr(2).starts_with("imported/") || key.size()>36 ||
      !(key.ends_with(".jpg") || key.ends_with(".png")) ||
      key.find_first_not_of("0123456789",11)!=key.size()-4) return {};
  return ProjectRoot()/"assets"/"mips"/(key.substr(11)+(key[0]=='s'?".color":".linear")+".v2.thumb");
}
bool LoadPage(TexturePages& pages, const std::string& name,int size=TexturePages::side) {
  namespace fs = std::filesystem;
  const fs::path path(name.substr(2));
  if (path.has_root_path() || name.size()>512 || name.find(':',2)!=std::string::npos) return false;
  for (auto& part : path) if (part=="..") return false;
  if (size==TexturePages::side) {
    auto preview=PreviewPath(name);
    if (!preview.empty()) {
      std::ifstream input(preview,std::ios::binary|std::ios::ate);
      constexpr size_t stride=TexturePages::side*TexturePages::side*4;
      if (input && input.tellg()==std::streamoff(stride)) {
        auto start=pages.pixels.size();
        pages.pixels.resize(start+stride);
        if (input.seekg(0).read(reinterpret_cast<char*>(pages.pixels.data()+start),stride)) {
          uint64_t hash=1469598103934665603ull;
          for(size_t i=start;i<start+stride;i+=4)
            for(int k=0;k<4;k++) hash=(hash^pages.pixels[i+k])*1099511628211ull;
          pages.names.push_back(name);
          pages.hashes.push_back(hash);
          return true;
        }
        pages.pixels.resize(start);
      }
    }
  }
  std::ifstream stream(ProjectRoot()/"assets"/"textures"/path,std::ios::binary|std::ios::ate);
  const auto length = stream.tellg();
  if (length<=0 || length>16*1024*1024) return false;
  std::vector<uint8_t> bytes(static_cast<size_t>(length));
  if (!stream.seekg(0).read(reinterpret_cast<char*>(bytes.data()),length)) return false;
  int w,h,c;
  if (!stbi_info_from_memory(bytes.data(),int(bytes.size()),&w,&h,&c) || w<1 || h<1 || w>2048 || h>2048) return false;
  std::unique_ptr<stbi_uc,decltype(&stbi_image_free)> image(
    stbi_load_from_memory(bytes.data(),int(bytes.size()),&w,&h,&c,4),stbi_image_free);
  if (!image) return false;
  float lut[256];
  for (int i=0;i<256;++i) {
    float v = i/255.f;
    lut[i] = name[0]=='l' ? v : v<=.04045f ? v/12.92f : std::pow((v+.055f)/1.055f,2.4f);
  }
  uint64_t hash = 1469598103934665603ull;
  const size_t base = pages.pixels.size();
  pages.pixels.resize(base+size*size*4);
  for (int y=0;y<size;++y) for (int x=0;x<size;++x) {
    const int x0=x*w/size, y0=y*h/size;
    const int x1=std::max(x0+1,(x+1)*w/size), y1=std::max(y0+1,(y+1)*h/size);
    glm::vec3 sum(0);
    unsigned alpha=0;
    for (int j=y0;j<y1;++j) for (int i=x0;i<x1;++i) {
      const auto* p=image.get()+4*(j*w+i);
      alpha+=p[3];
      sum+=glm::vec3(lut[p[0]],lut[p[1]],lut[p[2]]);
    }
    auto* dst = pages.pixels.data()+base+4*(y*size+x);
    for(int k=0;k<3;++k) {
      dst[k]=uint8_t(std::round(255.f*sum[k]/float((x1-x0)*(y1-y0))));
      hash=(hash^dst[k])*1099511628211ull;
    }
    dst[3]=uint8_t(std::round(float(alpha)/((x1-x0)*(y1-y0))));
    hash=(hash^dst[3])*1099511628211ull;
  }
  pages.hashes.push_back(hash);
  pages.names.push_back(name);
  return true;
}
glm::vec2 PrimitiveUV(glm::vec3 p,glm::vec3 n,int shape) {
  if (shape==1 || (shape==2 && std::abs(n.y)<.7f)) {
    float v=shape==1 ? std::asin(glm::clamp(p.y/std::max(glm::length(p),1e-6f),-1.f,1.f))/3.14159265f : p.y;
    return glm::vec2(std::atan2(p.z,p.x)/6.2831853f,v)+.5f;
  }
  auto a=glm::abs(n);
  return (a.y>=a.x && a.y>=a.z ? glm::vec2(p.x,p.z) :
          a.x>=a.z ? glm::vec2(p.z,p.y) : glm::vec2(p.x,p.y))+.5f;
}
}
#include "TextureDetail.inl"
int TexturePages::Find(const std::string& path,bool color) const {
  if (path.empty()) return -1;
  const auto it=std::find(names.begin(),names.end(),PageName(path,color));
  return it==names.end() ? -1 : int(it-names.begin());
}
bool SurfaceMaterial::Overrides(const std::string& field) const {
  return std::find(overrides.begin(),overrides.end(),field)!=overrides.end();
}
void SurfaceMaterial::SetOverride(const std::string& field,bool enabled) {
  if (!enabled) std::erase(overrides,field);
  else if (!Overrides(field)) overrides.push_back(field);
}

const SurfaceMaterial* MaterialLibrary::Parent(const std::string& id) const {
  if (id.empty()) return nullptr;
  const SurfaceMaterial* found=nullptr;
  for (auto& m:entries) if (m.assetId==id) {
    if (found) return nullptr;
    found=&m;
  }
  return found;
}

SurfaceMaterial MaterialLibrary::Effective(const SurfaceMaterial& leaf,std::string* issue) const {
  if (issue) issue->clear();
  const SurfaceMaterial* chain[maxChain]{&leaf};
  size_t count=1;
  while (!chain[count-1]->parentId.empty()) {
    const auto& id=chain[count-1]->parentId;
    auto* parent=Parent(id);
    const bool cycle=std::any_of(chain,chain+count,[&](auto* m){return m->assetId==id;});
    if (!parent || cycle || count==maxChain) {
      if (issue) *issue=cycle ? "Circular material parent" : !parent ?
        "Missing or ambiguous parent "+id : "Material chain exceeds 16 entries";
      return leaf; // retain the serialized local fallback
    }
    chain[count++]=parent;
  }
  auto result=*chain[--count];
  using Fields=boost::describe::describe_members<SurfaceMaterial,boost::describe::mod_public>;
  while (count) {
    const auto& child=*chain[--count];
    boost::mp11::mp_for_each<Fields>([&](auto field) {
      std::string_view name=field.name;
      if (name=="assetId" || name=="name" || name=="parentId" || name=="overrides" || name=="shaderId") return;
      if (child.Overrides(field.name)) result.*field.pointer=child.*field.pointer;
    });
  }
  result.assetId=leaf.assetId;
  result.name=leaf.name;
  result.parentId.clear();
  result.overrides.clear();
  return result;
}

std::shared_ptr<const TexturePages> MaterialLibrary::Pages() const {
  std::vector<std::string> keys;
  bool overflow=false;
  auto add=[&](const std::string& path,bool color) {
    if (path.empty()) return;
    auto key=PageName(path,color);
    if (std::find(keys.begin(),keys.end(),key)!=keys.end()) return;
    if (keys.size()>=TexturePages::limit) { overflow=true; return; }
    keys.push_back(std::move(key));
  };
  for (const auto& entry:entries) {
    SurfaceMaterial inherited;
    const auto& m=entry.parentId.empty() ? entry : (inherited=Effective(entry));
    add(m.baseMap,true); add(m.normalMap,false); add(m.ormMap,false); add(m.emissionMap,true);
  }
  if (cached && cached->requested==keys && cached->overflow==overflow) return cached;
  auto pages=std::make_shared<TexturePages>();
  pages->requested=keys;
  pages->overflow=overflow;
  pages->pixels.reserve(keys.size()*TexturePages::side*TexturePages::side*4);
  if (overflow) pages->errors="Texture limit reached. Extra maps use scalar values.\n";
  for (const auto& key:keys) {
    // A partially typed filename must not force twelve decodes per keystroke.
    if (cached) {
      const int old=cached->Find(key.substr(2),key[0]=='s');
      if (old>=0) {
        constexpr auto stride=TexturePages::side*TexturePages::side*4;
        auto begin=cached->pixels.begin()+old*stride;
        pages->pixels.insert(pages->pixels.end(),begin,begin+stride);
        pages->hashes.push_back(cached->hashes[old]);
        pages->names.push_back(key);
        continue;
      }
    }
    try {
      if (LoadPage(*pages,key)) continue;
    } catch (const std::filesystem::filesystem_error&) {}
    pages->errors+="Cannot load "+key.substr(2)+"\n";
  }

  // Older glTF imports recorded the MR filename without channel metadata.
  // Check the bounded CPU mip once, never scan image data in a draw call.
  constexpr size_t stride=TexturePages::side*TexturePages::side*4;
  for (size_t i=0;i<pages->names.size();++i) {
    pages->zeroRed[i]=true;
    for (size_t j=i*stride;j<(i+1)*stride;j+=4)
      if (pages->pixels[j]) { pages->zeroRed[i]=false; break; }
  }
  cached=pages;
  return pages;
}
glm::vec3 TexturePages::Sample(int layer,glm::vec2 uv) const {
  return glm::vec3(SampleRGBA(layer,uv));
}
glm::vec4 TexturePages::SampleRGBA(int layer,glm::vec2 uv) const {
  if (layer<0 || size_t(layer)>=names.size()) return glm::vec4(1);
  auto p=glm::fract(uv)*float(side)-.5f;
  auto f=glm::fract(p);
  auto read=[&](int x,int y) {
    auto i=glm::ivec2(glm::floor(p))+glm::ivec2(x,y);
    size_t at=4*((layer*side+(unsigned(i.y)%side))*side+(unsigned(i.x)%side));
    return glm::vec4(pixels[at],pixels[at+1],pixels[at+2],pixels[at+3])/255.f;
  };
  return glm::mix(glm::mix(read(0,0),read(1,0),f.x),glm::mix(read(0,1),read(1,1),f.x),f.y);
}
MaterialInstance MaterialLibrary::Resolve(const std::string& name,glm::vec3 legacy,Projection automatic,
    int shape,const glm::mat4& model,const TexturePages& pages) const {
  MaterialInstance result;
  auto& p=result.params;
  p.tint=glm::vec4(glm::clamp(legacy,0.f,1.f),1);
  if (name.empty()) return result;
  for (const auto& entry:entries) if (name.starts_with("asset://") ? std::string_view(name).substr(8)==entry.assetId : entry.name==name) {
    SurfaceMaterial inherited;
    const auto& m=entry.parentId.empty() ? entry : (inherited=Effective(entry));
    auto projection=m.projection==Projection::Auto ? automatic : m.projection;
    if (projection==Projection::Authored && automatic!=Projection::Authored) projection=Projection::Dominant;
    if (projection==Projection::Primitive && automatic!=Projection::Primitive) projection=Projection::Dominant;
    if (projection==Projection::Primitive && std::abs(glm::determinant(model))>1e-12f) result.inverseModel=glm::inverse(model);
    p.tint=glm::vec4(glm::clamp(m.baseColor.rgb,0.f,1.f),glm::clamp(m.opacity,0.f,1.f));
    p.pbr={glm::clamp(m.roughness,.045f,1.f),glm::clamp(m.metallic,0.f,1.f),glm::clamp(m.normalStrength,0.f,4.f),float(projection)};
    p.emission=glm::vec4(glm::clamp(m.emission.rgb,0.f,100.f),float(shape));
    p.uv={glm::clamp(m.tilesPerMeter,.001f,1000.f),glm::radians(m.rotationDeg),m.offsetU,m.offsetV};
    p.floorTint=glm::vec4(glm::clamp(m.floorTint.rgb,0.f,1.f),glm::clamp(m.floorSlope,-1.f,.999f));
    p.dampTint=glm::vec4(glm::clamp(m.dampTint.rgb,0.f,1.f),m.dampHeight);
    p.variation={std::max(.001f,m.dampFalloff),glm::clamp(m.macroVariation,0.f,1.f),0,0};
    p.layers={pages.Find(m.baseMap,true),pages.Find(m.normalMap,false),pages.Find(m.ormMap,false),pages.Find(m.emissionMap,true)};
    const bool unusedRed=m.ormMap.starts_with("imported/") && p.layers.z>=0 && pages.zeroRed[p.layers.z];
    const float ao=m.occlusionStrength<0 ? (unusedRed?0.f:1.f) : glm::clamp(m.occlusionStrength,0.f,1.f);
    // Positive codes store 1 + cutoff. Negative selects continuous texture opacity.
    p.variation.w=m.alphaMask ? 1.f+glm::clamp(m.alphaCutoff,0.f,1.f) : m.textureOpacity ? -1.f : 0.f;
    p.variation.z=1.f-ao; // Amount to blend sampled occlusion toward neutral.
    break;
  }
  return result;
}
SurfaceSample MaterialInstance::Evaluate(const TexturePages& pages,glm::vec3 pos,glm::vec3 n,glm::vec2 authoredUV) const {
  const auto& m=params;
  if (!m.pbr.w) return {glm::vec3(m.tint),glm::vec3(0)};
  const auto mode=Projection(int(m.pbr.w));
  glm::vec3 weights=glm::abs(n);
  weights*=weights; weights*=weights;
  if (mode==Projection::Triplanar) weights/=std::max(1e-8f,weights.x+weights.y+weights.z);
  else {
    int axis=weights.y>=weights.x && weights.y>=weights.z ? 1 : weights.x>=weights.z ? 0 : 2;
    if (mode==Projection::XY) axis=2;
    if (mode==Projection::XZ) axis=1;
    if (mode==Projection::ZY) axis=0;
    weights=glm::vec3(0); weights[axis]=1;
  }
  float alpha=0;
  glm::vec3 base(0),emit(0),orm(0);
  const float c=std::cos(m.uv.y),s=std::sin(m.uv.y);
  for (int i=0;i<3;++i) if (weights[i]>0) {
    auto uv=i==0 ? glm::vec2(pos.z,pos.y) : i==1 ? glm::vec2(pos.x,pos.z) : glm::vec2(pos.x,pos.y);
    if (mode==Projection::Authored) uv=authoredUV;
    if (mode==Projection::Primitive)
      uv=PrimitiveUV(glm::vec3(inverseModel*glm::vec4(pos,1)),glm::normalize(glm::transpose(glm::inverse(glm::mat3(inverseModel)))*n),int(m.emission.w));
    uv=glm::mat2(c,s,-s,c)*uv*m.uv.x+glm::vec2(m.uv.z,m.uv.w);
    auto rgba=pages.SampleRGBA(m.layers.x,uv);
    base+=weights[i]*glm::vec3(rgba);
    alpha+=weights[i]*rgba.a;
    orm+=weights[i]*pages.Sample(m.layers.z,uv);
    emit+=weights[i]*pages.Sample(m.layers.w,uv);
  }
  base*=glm::vec3(m.tint);
  base*=glm::mix(glm::vec3(1),glm::vec3(m.floorTint),glm::smoothstep(m.floorTint.w,1.f,n.y));
  base*=glm::mix(glm::vec3(m.dampTint),glm::vec3(1),glm::smoothstep(0.f,m.variation.x,pos.y-m.dampTint.w));
  base*=1.f-m.variation.y*(.5f+.5f*std::sin(glm::dot(pos,glm::vec3(.71f,.39f,.58f))));
  return {base*glm::mix(orm.x,1.f,m.variation.z)*(1.f-m.pbr.y*orm.z),emit*glm::vec3(m.emission),
          m.variation.w<1 || alpha*m.tint.a>=m.variation.w-1};
}
} // namespace cave
