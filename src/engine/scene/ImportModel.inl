// Included by Scene.cpp. Only the explicit import command reads source files.
// The renderer and scene loader consume size-checked, immutable mesh revisions.
#include <glm/gtc/packing.hpp>
#include <glm/gtc/type_ptr.hpp>
#include "Content.h"
#include "MoveLibrary.h"
#include <random>
#include <map>
#include <set>
#include <cstring>
#include <engine/core/Files.h>
#define CGLTF_IMPLEMENTATION
#include "../../../third_party/cgltf/cgltf.h"

namespace cave {
struct PersonImport {
  const RigSettings& settings;
  BodyReport& report;
};
namespace modelio {
namespace fs=std::filesystem;
constexpr size_t MiB=1024*1024, maxVertices=500000, maxIndices=1500000;
constexpr size_t projectLimit=64*MiB; // one file
// A level holds what memory holds. These only stop a broken file.
constexpr size_t levelModels=4096, levelBytes=4096*MiB;
constexpr uint32_t magic=0x314d5643;
struct Header { uint32_t tag, vertices, indices; };
static_assert(sizeof(Vertex)==28 && sizeof(Header)==12);
using Bytes=std::vector<uint8_t>;
void Require(bool ok,const char* message) {
  if (!ok) throw std::runtime_error(message);
}
std::string Key(const Bytes& bytes) {
  uint64_t h=1469598103934665603ull;
  for (auto v:bytes) h=(h^v)*1099511628211ull;
  return std::to_string(h);
}
fs::path Revision(const std::string& key) {
  return ProjectRoot()/"assets"/"imported"/(key+".cmesh");
}
void Store(const fs::path& path,const Bytes& bytes) {
  fs::create_directories(path.parent_path());
  if (fs::exists(path)) {
    Require(fs::file_size(path)==bytes.size(),"Cache file already exists with different data");
    auto existing=ReadBinaryFile(path.string());
    Require(existing && *existing==bytes,"Cache collision. Existing file kept.");
  } else Require(WriteFileAtomic(path.string(),bytes.data(),bytes.size()),"Cannot write imported asset");
}
struct Budget {
  size_t remaining=64*MiB;
  static void* Allocate(void* user,cgltf_size size) {
    auto& b=*static_cast<Budget*>(user);
    if (size>b.remaining) return nullptr;
    b.remaining-=size;
    return std::calloc(1,std::max(size,size_t(1)));
  }
  static void Free(void*,void* p) { std::free(p); }
};
Bytes Read(const fs::path& path,size_t limit) {
  Require(fs::is_regular_file(path),"Missing model or linked file");
  auto size=fs::file_size(path);
  Require(size && size<=limit,"Empty file or import byte limit exceeded");
  Bytes data(size);
  std::ifstream in(path,std::ios::binary);
  Require(bool(in.read(reinterpret_cast<char*>(data.data()),size)),"Cannot read asset");
  return data;
}
// GLB has one JSON chunk followed by a BIN chunk. Keep only the bounded
// JSON chunk alive. Read accessor views once and compressed images one at a time.
struct SourceReader {
  std::ifstream file;
  size_t offset=0, length=0, size=0;
  Bytes Open(const fs::path& path) {
    size=fs::file_size(path);
    file.open(path,std::ios::binary);
    uint32_t header[5]{};
    Require(bool(file.read(reinterpret_cast<char*>(header),sizeof(header))),"Missing or truncated source");
    if (header[0]!=0x46546c67) return Read(path,32*MiB);
    Require(header[1]==2 && header[2]==size && header[4]==0x4e4f534a &&
            header[3] && header[3]<=32*MiB && header[3]%4==0,"Invalid GLB or JSON exceeds 32 MiB");
    Bytes text(header[3]);
    Require(bool(file.read(reinterpret_cast<char*>(text.data()),text.size())),"Truncated GLB JSON");
    if (size==20+text.size()) return text;
    uint32_t bin[2]{};
    offset=28+text.size();
    Require(file.read(reinterpret_cast<char*>(bin),8) && bin[1]==0x004e4942 &&
            offset+bin[0]<=size,"Invalid GLB binary chunk");
    length=bin[0];
    return text;
  }
  bool Embedded(const cgltf_buffer_view& view) const { return !view.buffer->uri; }
  void Copy(const cgltf_buffer_view& view,void* dest) {
    Require(view.offset<=length && view.size<=length-view.offset &&
            file.seekg(offset+view.offset).read(static_cast<char*>(dest),view.size),"Truncated binary view");
  }
};
#include "SkinImport.inl"
// Rig revisions retain source vertices alongside the deformed rest stream.
// Charge both before loading a whole level, even for dormant models.
size_t ResidentBytes(const fs::path& path,std::error_code& ec) {
  auto size=fs::file_size(path,ec);
  if (ec || size>projectLimit) return projectLimit+1;
  Header h{};
  std::ifstream file(path,std::ios::binary);
  if (!file.read(reinterpret_cast<char*>(&h),sizeof(h))) return size;
  return size+(h.tag==skinMagic ? size_t(h.vertices)*sizeof(Vertex)+128*1024 : 0);
}
size_t ResidentBytes(const fs::path& path) {
  std::error_code ec;
  return ResidentBytes(path,ec);
}
// The same picture as a PNG whose longer side has `most` pixels.
Bytes Smaller(const Bytes& bytes,int most) {
  int x,y,c;
  std::unique_ptr<stbi_uc,decltype(&stbi_image_free)> pixels(stbi_load_from_memory(bytes.data(),int(bytes.size()),&x,&y,&c,4),stbi_image_free);
  Require(bool(pixels),"Cannot decode texture");
  const int by=(std::max(x,y)+most-1)/most,w=std::max(1,x/by),h=std::max(1,y/by);
  Bytes small(size_t(w)*h*4);
  for (int j=0;j<h;++j) for (int i=0;i<w;++i) for (int k=0;k<4;++k) {
    unsigned sum=0;
    for (int v=0;v<by;++v) for (int u=0;u<by;++u) sum+=pixels.get()[4*(size_t(j*by+v)*x+i*by+u)+k];
    small[4*(size_t(j)*w+i)+k]=uint8_t(sum/(by*by));
  }
  std::unique_ptr<SDL_Surface,decltype(&SDL_DestroySurface)> surface(SDL_CreateSurfaceFrom(w,h,SDL_PIXELFORMAT_RGBA32,small.data(),w*4),SDL_DestroySurface);
  auto* io=SDL_IOFromDynamicMem();
  Require(surface && io && SDL_SavePNG_IO(surface.get(),io,false),"Cannot make a texture smaller");
  Bytes out(size_t(SDL_GetIOSize(io)));
  SDL_SeekIO(io,0,SDL_IO_SEEK_SET);
  const bool read=SDL_ReadIO(io,out.data(),out.size())==out.size();
  SDL_CloseIO(io);
  Require(read,"Cannot make a texture smaller");
  return out;
}
struct Import {
  RigBuilder rig;
  const PersonImport* person=nullptr;
  std::map<int,FaceShapes> faces;
  SourceReader source;
  ContentAsset* content=nullptr;
  ImportProgress* progress=nullptr;
  std::map<std::string,glm::vec3> averages;
  void Check(int percent) const {
    if (!progress) return;
    Require(!progress->cancel.load(),"Import cancelled");
    progress->percent=percent;
  }
  fs::path directory;
  Budget budget;
  cgltf_options options{};
  size_t external=32*MiB, imageBudget=32*MiB;
  std::map<cgltf_image*,std::string> images;
  std::map<int,MeshData> groups;
  size_t vertexCount=0,indexCount=0;
  float scale=1;
  Import() { options.memory={Budget::Allocate,Budget::Free,&budget}; }

  Bytes Uri(std::string uri,size_t maxSize) {
    if (uri.starts_with("data:")) {
      auto start=uri.find(";base64,");
      Require(start!=std::string::npos,"Expected a base64 data URI");
      auto data=uri.substr(start+8);
      Require(!data.empty() && data.size()%4==0,"Invalid base64 data");
      size_t size=data.size()/4*3-int(data.back()=='=')-int(data[data.size()-2]=='=');
      Require(size && size<=maxSize,"Embedded data limit exceeded");
      void* raw=nullptr;
      Require(cgltf_load_buffer_base64(&options,size,data.c_str(),&raw)==cgltf_result_success,"Invalid embedded data");
      std::unique_ptr<void,decltype(&std::free)> hold(raw,std::free);
      auto bytes=static_cast<uint8_t*>(raw);
      return Bytes(bytes,bytes+size);
    }
    uri.resize(cgltf_decode_uri(uri.data()));
    fs::path relative(uri);
    Require(!relative.has_root_path() && uri.find(':')==std::string::npos,"Expected a local relative URI");
    auto path=fs::canonical(directory/relative);
    auto sub=path.lexically_relative(directory);
    Require(!sub.empty() && *sub.begin()!="..","Linked file is outside the model directory");
    return Read(path,maxSize);
  }
  std::string Texture(const cgltf_texture_view& view) {
    if (!view.texture) return {};
    auto* image=view.texture->image;
    Require(image && !view.has_transform && view.texcoord==0,"Expected an untransformed PNG/JPEG on UV0");
    if (images.contains(image)) return images.at(image);
    Require(images.size()<(content?256:TexturePages::limit),"Texture count exceeds import budget");
    Check(40+int(25*images.size()/std::max(size_t(1),content?content->images:size_t(1))));
    Bytes bytes;
    const auto cap=std::min(imageBudget,16*MiB);
    if (auto* v=image->buffer_view) {
      Require(v->size && v->size<=cap,"Invalid embedded image size");
      if (source.Embedded(*v)) {
        bytes.resize(v->size);
        source.Copy(*v,bytes.data());
      } else {
        const auto* p=cgltf_buffer_view_data(v);
        Require(p!=nullptr,"Missing image bytes");
        bytes.assign(p,p+v->size);
      }
    } else {
      Require(image->uri,"Missing image");
      bytes=Uri(image->uri,cap);
    }
    imageBudget-=bytes.size();
    int x,y,c;
    Require(stbi_info_from_memory(bytes.data(),int(bytes.size()),&x,&y,&c) && x>0 && y>0 && x<=8192 && y<=8192,
            "Expected a PNG/JPEG up to 8192 pixels per axis");
    if (std::max(x,y)>2048) bytes=Smaller(bytes,2048);
    std::string file="imported/"+Key(bytes)+(bytes[0]==137 ? ".png" : ".jpg");
    if (content && !averages.contains(file)) {
      // Decode one image at a time. Linear diffuse proxy for nonresident maps.
      std::unique_ptr<stbi_uc,decltype(&stbi_image_free)> pixels(
          stbi_load_from_memory(bytes.data(),int(bytes.size()),&x,&y,&c,4),stbi_image_free);
      Require(bool(pixels),"Cannot decode texture");
      glm::vec3 sum(0);
      int samples=0;
      for (int j=0;j<y;j+=std::max(y/64,1)) for (int i=0;i<x;i+=std::max(x/64,1)) {
        auto* p=pixels.get()+4*(j*x+i);
        for (int k=0;k<3;k++) {
          float b=p[k]/255.f;
          sum[k]+=b<=.04045f ? b/12.92f : std::pow((b+.055f)/1.055f,2.4f);
        }
        ++samples;
      }
      averages[file]=sum/float(samples);
      content->textures.push_back(file);
    }
    Store(ProjectRoot()/"assets"/"textures"/file,bytes);
    return images[image]=file;
  }

  SurfaceMaterial Material(const cgltf_material* source) {
    SurfaceMaterial m;
    if (!source) return m;
    Require(content || source->alpha_mode==cgltf_alpha_mode_opaque,"Use project import for masked or blended materials");
    const auto& p=source->pbr_metallic_roughness;
    if (source->has_pbr_metallic_roughness) {
      m.baseColor.rgb=glm::make_vec3(p.base_color_factor);
      m.baseMap=Texture(p.base_color_texture);
      m.roughness=p.roughness_factor;
      m.metallic=p.metallic_factor;
      m.ormMap=Texture(p.metallic_roughness_texture);
      // glTF metallic-roughness defines G and B only. R is meaningful
      // when an occlusion binding explicitly shares this image and UV set.
      const auto& ao=source->occlusion_texture;
      auto* mr=p.metallic_roughness_texture.texture;
      m.occlusionStrength=mr && mr->image && ao.texture && ao.texture->image==mr->image &&
        ao.texcoord==p.metallic_roughness_texture.texcoord ? ao.scale : 0.f;
    }
    m.emission.rgb=glm::make_vec3(source->emissive_factor);
    if (source->has_emissive_strength) {
      const float strength=source->emissive_strength.emissive_strength;
      Require(std::isfinite(strength) && strength>=0.f,"Invalid emissive strength");
      m.emissionStrength=std::min(strength,SurfaceMaterial::maxEmissionStrength);
    }
    m.emissionMap=Texture(source->emissive_texture);
    m.normalMap=Texture(source->normal_texture);
    m.normalStrength=source->normal_texture.scale;
    return m;
  }

  void Primitive(cgltf_data& data,const cgltf_primitive& prim,const glm::mat4& model,const cgltf_skin* skin,const cgltf_mesh* named=nullptr) {
    Require(prim.type==cgltf_primitive_type_triangles && !prim.has_draco_mesh_compression && (person || !prim.targets_count),
            "Use uncompressed triangle primitives without morph targets");
    const auto* pos=cgltf_find_accessor(&prim,cgltf_attribute_type_position,0);
    const auto* normal=cgltf_find_accessor(&prim,cgltf_attribute_type_normal,0);
    const auto* uv=cgltf_find_accessor(&prim,cgltf_attribute_type_texcoord,0);
    Require(pos && pos->type==cgltf_type_vec3 && pos->count && pos->count<=maxVertices-vertexCount,"Invalid position stream or vertex cap");
    if (normal) Require(normal->count==pos->count && normal->type==cgltf_type_vec3,"Invalid normals");
    if (uv) Require(uv->count==pos->count && uv->type==cgltf_type_vec2,"Invalid UV0");
    const size_t count=prim.indices ? prim.indices->count : pos->count;
    Require(count && count%3==0 && count<=maxIndices-indexCount,"Invalid triangle list or index cap");
    vertexCount+=pos->count; indexCount+=count;
    int group=prim.material ? int(prim.material-data.materials) : -1;
    auto& mesh=groups[group];
    if (skin || person || !rig.offsets.empty()) Require(vertexCount<=Skeleton::maxVertices,"A model with bones has more than 500,000 points");
    if (skin) rig.Weights(skin,prim,group,mesh.vertices.size(),pos->count);
    auto linear=glm::mat3(model);
    float det=glm::determinant(linear);
    Require(std::isfinite(det) && std::abs(det)>1e-15f,"Singular node transform");
    auto normals=glm::transpose(glm::inverse(linear));
    auto base=uint32_t(mesh.vertices.size());
    for (size_t i=0;i<pos->count;++i) {
      float v[3]{},n[3]{},t[2]{};
      Require(cgltf_accessor_read_float(pos,i,v,3) && (!normal || cgltf_accessor_read_float(normal,i,n,3))
              && (!uv || cgltf_accessor_read_float(uv,i,t,2)),"Unreadable vertex");
      auto p=(skin?1.f:scale)*glm::vec3(model*glm::vec4(glm::make_vec3(v),1));
      auto a=normals*glm::make_vec3(n);
      Require(glm::all(glm::lessThan(glm::abs(p),glm::vec3(1e6f))) && std::isfinite(glm::dot(a,a))
          && std::abs(t[0])<65504 && std::abs(t[1])<65504,"Invalid vertex range");
      mesh.vertices.push_back({p,a,glm::packHalf2x16(glm::make_vec2(t))});
    }
    if (person && named) for (size_t t=0;t<prim.targets_count && t<named->target_names_count;++t) {
      const int kind=named->target_names[t]?FaceShapeOf(named->target_names[t]):0;
      if (!kind) continue;
      auto& shape=kind==1?faces[group].blink:faces[group].mouth;
      shape.resize(mesh.vertices.size(),glm::vec3(0));
      for (size_t a=0;a<prim.targets[t].attributes_count;++a) {
        const auto& attribute=prim.targets[t].attributes[a];
        if (attribute.type!=cgltf_attribute_type_position || attribute.data->count!=pos->count || attribute.data->type!=cgltf_type_vec3) continue;
        std::vector<float> moved(3*pos->count);
        if (!cgltf_accessor_unpack_floats(attribute.data,moved.data(),moved.size())) continue;
        // Left and right eye are two shapes, some files have both in a third one.
        for (size_t i=0;i<pos->count;++i) {
          const auto d=linear*glm::make_vec3(&moved[3*i]);
          if (std::isfinite(glm::dot(d,d)) && glm::length(d)>glm::length(shape[base+i])) shape[base+i]=d;
        }
      }
    }
    for (size_t i=0;i<count;i+=3) {
      uint32_t idx[3];
      for (int k=0;k<3;++k) {
        size_t j=prim.indices ? cgltf_accessor_read_index(prim.indices,i+k) : i+k;
        Require(j<pos->count,"Invalid vertex index");
        idx[k]=base+uint32_t(j);
      }
      if (det<0) std::swap(idx[1],idx[2]);
      auto& a=mesh.vertices[idx[0]];
      auto face=glm::cross(mesh.vertices[idx[1]].position-a.position,mesh.vertices[idx[2]].position-a.position);
      if (glm::dot(face,face)<1e-20f) continue;
      for (auto j:idx) {
        mesh.indices.push_back(j);
        if (!normal) mesh.vertices[j].normal+=face;
      }
    }
    for (size_t i=base;i<mesh.vertices.size();++i) {
      auto& n=mesh.vertices[i].normal;
      n=glm::dot(n,n)>1e-20f ? glm::normalize(n) : glm::vec3(0,1,0);
    }
  }
};
#include "MoveFile.inl"
} // namespace modelio

const ModelAsset* FindModel(const Scene& scene,const std::string& name) {
  if (!name.empty()) for (const auto& a:scene.models) if (a.name==name) return &a;
  return nullptr;
}
const MeshData* ModelAsset::Geometry() const {
  using namespace modelio;
  if (mesh || attempted) return mesh.get();
  attempted=true;
  try {
    if (revision.empty() || revision.size()>20 || revision.find_first_not_of("0123456789")!=std::string::npos) return nullptr;
    auto bytes=Read(Revision(revision),24*MiB);
    if (bytes.size()<sizeof(Header) || Key(bytes)!=revision) return nullptr;
    Header h;
    std::memcpy(&h,bytes.data(),sizeof(h));
    if ((h.tag!=magic && h.tag!=skinMagic) || !h.vertices || !h.indices || h.vertices>maxVertices || h.indices>maxIndices || slots.size()>64) return nullptr;
    if (h.tag==skinMagic && h.vertices>Skeleton::maxVertices) return nullptr;
    size_t offset=sizeof(h)+h.vertices*sizeof(Vertex);
    if (bytes.size()<offset+4*h.indices || (h.tag==magic && bytes.size()!=offset+4*h.indices)) return nullptr;
    size_t count=0;
    for (auto& slot:slots) {
      if (!slot.count || slot.count%3) return nullptr;
      count+=slot.count;
    }
    if (count!=h.indices) return nullptr;
    auto result=std::make_shared<MeshData>();
    result->vertices.resize(h.vertices);
    result->indices.resize(h.indices);
    std::memcpy(result->vertices.data(),bytes.data()+sizeof(h),offset-sizeof(h));
    std::memcpy(result->indices.data(),bytes.data()+offset,4*h.indices);
    for (auto index:result->indices) if (index>=h.vertices) return nullptr;
    for (auto& v:result->vertices) {
      auto uv=glm::unpackHalf2x16(v.texcoord);
      if (!glm::all(glm::lessThan(glm::abs(v.position),glm::vec3(1e6f))) ||
          !std::isfinite(glm::dot(v.normal,v.normal)) || !std::isfinite(glm::dot(uv,uv))) return nullptr;
    }
    if (h.tag==skinMagic) ReadRig(*result,bytes,offset+4*h.indices);
    if (result->skin) {
      result->skin->owner=assetId;
      result->skin->MotionFile(assetId,false);
    }
    mesh=std::move(result);
  } catch (const std::exception&) { return nullptr; }
  return mesh.get();
}

static bool ConvertModel(Scene& scene,const std::filesystem::path& path,const std::string& name,float scale,
                         std::string& error,ContentAsset* content,ImportProgress* progress,bool analysis,bool attach=false,
                         const PersonImport* person=nullptr,bool leaveMoves=false) {
  using namespace modelio;
  error.clear();
  try {
    Require(!name.empty() && name.size()<=128 && scale>0 && scale<=10000,"Choose a model name and a positive import scale");
    auto existing=std::find_if(scene.models.begin(),scene.models.end(),[&](auto& m){return m.name==name;});
    Require(existing!=scene.models.end() || scene.models.size()<levelModels,"The level has more than 4096 models");
    Import job;
    job.scale=scale;
    job.directory=fs::canonical(path).parent_path();
    job.content=content;
    job.progress=progress;
    job.person=person;
    job.rig.person=person!=nullptr;
    job.Check(1);
    auto file=job.source.Open(path);
    if (content && !attach) {
      content->bytes=job.source.size;
      job.imageBudget=512*MiB; // total disk input, still 16 MiB per image
    }
    cgltf_data* raw=nullptr;
    Require(cgltf_parse(&job.options,file.data(),file.size(),&raw)==cgltf_result_success,"Cannot parse glTF 2.0 or GLB");
    std::vector<Bytes> buffers;
    std::unique_ptr<cgltf_data,decltype(&cgltf_free)> data(raw,cgltf_free);
    Require(data->nodes_count<=4096,"More than 4096 nodes. Split the scene.");
    Require(data->buffers_count<=128,"More than 128 buffers. Merge buffers on export.");
    Require(data->materials_count<=64,"More than 64 materials. Merge materials or split the scene.");
    for (cgltf_size i=0;i<data->extensions_required_count;++i) {
      const char* extension=data->extensions_required[i];
      if (extension && std::strcmp(extension,"KHR_materials_emissive_strength")==0) continue;
      throw std::runtime_error(std::string("Unsupported required glTF extension: ")+
        (extension?extension:"unknown"));
    }
    if (content && !attach) {
      content->images=data->images_count;
      Require(content->images<=256,"More than 256 images in one source");
      for (size_t i=0;i<data->materials_count;++i)
        if (data->materials[i].alpha_mode!=cgltf_alpha_mode_opaque) ++content->masked;
    }
    for (size_t i=0;i<data->buffers_count;++i) {
      auto& b=data->buffers[i];
      Require(b.size>0,"Invalid buffer size");
      if (!b.uri) {
        Require(!i && b.size<=job.source.length,"Missing GLB buffer");
      } else if (!analysis) {
        Require(b.size<=job.external,"Linked geometry exceeds 32 MiB");
        buffers.push_back(job.Uri(b.uri,job.external));
        job.external-=buffers.back().size();
        Require(buffers.back().size()>=b.size,"Linked buffer is truncated");
        b.data=buffers.back().data();
      }
    }
    for (size_t i=0;i<data->buffer_views_count;++i) {
      auto& v=data->buffer_views[i];
      Require(v.buffer && v.offset<=v.buffer->size && v.size<=v.buffer->size-v.offset && v.stride<=252,
              "Invalid buffer view");
    }
    size_t geometryBudget=32*MiB;
    std::set<const cgltf_accessor*> shapes; // of faces, written as few changed points by many programs
    if (person) for (size_t m=0;m<data->meshes_count;++m) for (size_t k=0;k<data->meshes[m].primitives_count;++k)
      for (size_t t=0;t<data->meshes[m].primitives[k].targets_count;++t) for (size_t a=0;a<data->meshes[m].primitives[k].targets[t].attributes_count;++a)
        shapes.insert(data->meshes[m].primitives[k].targets[t].attributes[a].data);
    const auto load=[&](cgltf_buffer_view* view) {
      if (!view || analysis || view->data || !job.source.Embedded(*view)) return;
      Require(view->size && view->size<=geometryBudget,"Geometry streams exceed 32 MiB");
      geometryBudget-=view->size;
      view->data=std::malloc(view->size); // cgltf_free owns per-view overrides
      Require(view->data!=nullptr,"Cannot allocate geometry stream");
      job.source.Copy(*view,view->data);
    };
    for (size_t i=0;i<data->accessors_count;++i) {
      auto& a=data->accessors[i];
      if (shapes.contains(&a)) {
        load(a.buffer_view);
        if (a.is_sparse) {load(a.sparse.indices_buffer_view);load(a.sparse.values_buffer_view);}
        continue;
      }
      Require(!a.is_sparse && a.buffer_view && a.count && a.count<=maxIndices && a.stride && a.stride<=252 &&
              a.offset<=a.buffer_view->size,"Invalid or sparse accessor");
      auto& view=*a.buffer_view;
      Require(!view.has_meshopt_compression,"Compressed geometry requires offline decompression");
      load(&view);
    }
    Require(cgltf_validate(data.get())==cgltf_result_success,"Invalid glTF data or scene graph");
    if (attach) {
      auto& model=content->model;
      auto* mesh=model.Geometry();
      Require(mesh && mesh->skin,"Choose a skeletal mesh for this animation");
      job.rig.rig=std::make_shared<Skeleton>(*mesh->skin);
      ImportClips(*data,job.rig,path.stem().string(),true);
      auto& rig=*job.rig.rig;
      auto bytes=Read(Revision(model.revision),24*MiB);
      bytes.resize(sizeof(Header)+sizeof(Vertex)*rig.source.size()+4*mesh->indices.size());
      WriteRig(bytes,rig);
      Require(bytes.size()<=24*MiB,"Animated revision exceeds 24 MiB");
      job.Check(96);
      model.revision=Key(bytes);
      Store(Revision(model.revision),bytes);
      model.mesh.reset();
      model.attempted=false;
      Require(model.Geometry()!=nullptr,"Cannot reload animated mesh");
      job.Check(100);
      return true;
    }
    Require(data->meshes_count || !data->animations_count,"This file holds a move and no body. Drop it on the tool Moves in the window People.");
    const auto* active=data->scene ? data->scene : data->scenes_count ? data->scenes : nullptr;
    for (size_t i=0;i<data->nodes_count;++i) {
      auto* node=&data->nodes[i];
      if (content) {
        SourceNode n;
        n.name=node->name ? node->name : "Node "+std::to_string(i);
        Require(n.name.size()<=256,"Node name exceeds 256 bytes");
        if (node->parent) n.parent=int(node->parent-data->nodes);
        if (node->mesh) n.mesh=int(node->mesh-data->meshes);
        n.local.resize(16);
        cgltf_node_transform_local(node,n.local.data());
        content->nodes.push_back(std::move(n));
      }
      auto* root=node;
      int depth=0;
      while (root->parent) { Require(++depth<=128,"Node hierarchy too deep"); root=root->parent; }
      if (active && (!active->nodes_count || std::find(active->nodes,active->nodes+active->nodes_count,root)==active->nodes+active->nodes_count)) continue;
      if (content) content->nodes.back().active=true;
      if (!node->mesh) continue;
      if (content && content->selectedNode>=0 && int(i)!=content->selectedNode) continue;
      if (analysis && node->skin) Require(node->skin->joints_count<=Skeleton::maxJoints,"The model has more than 4096 bones");
      glm::mat4 matrix(1);
      if (!node->skin) cgltf_node_transform_world(node,glm::value_ptr(matrix));
      for (size_t j=0;j<node->mesh->primitives_count;++j) {
        job.Check(5+int(35*i/data->nodes_count));
        auto& prim=node->mesh->primitives[j];
        if (content) {
          auto* position=cgltf_find_accessor(&prim,cgltf_attribute_type_position,0);
          Require(position && position->count<=maxVertices-content->vertices,"Geometry exceeds 500,000 vertices");
          content->vertices+=position->count;
          auto count=prim.indices ? prim.indices->count : position->count;
          Require(count<=maxIndices-content->indices,"Geometry exceeds 500,000 triangles");
          content->indices+=count;
        }
        if (!analysis) job.Primitive(*data,prim,matrix,node->skin,node->mesh);
      }
    }
    if (analysis) {
      Require(content->indices>0,"No active geometry found for this selection");
      content->materials.resize(data->materials_count);
      job.Check(100);
      return true;
    }
    ModelAsset result;
    result.name=name;
    result.scale=scale;
    result.source=fs::absolute(path).lexically_normal().string();
    auto merged=std::make_shared<MeshData>();
    merged->vertices.reserve(job.vertexCount);
    merged->indices.reserve(job.indexCount);
    auto library=scene.materials;
    FaceShapes face;
    std::set<std::string> keys;
    for (auto& [id,group]:job.groups) {
      if (group.indices.empty()) continue;
      auto* src=id<0 ? nullptr : data->materials+id;
      std::string key=src && src->name && *src->name ? src->name : id<0 ? "Default" : "Slot "+std::to_string(id);
      if (!keys.insert(key).second) {key+=" #"+std::to_string(id); Require(keys.insert(key).second,"Duplicate material keys");}
      Require(key.size()<=128 && result.slots.size()<64,"Too many slots or material name too long");
      auto m=job.Material(src);
      m.name=name+" / "+key;
      if (content) {
        SourceSlot slot;
        slot.key=key;
        m.assetId=content->model.assetId+"/"+key;
        if (src) {
          slot.alpha=src->alpha_mode==cgltf_alpha_mode_mask?"MASK":src->alpha_mode==cgltf_alpha_mode_blend?"BLEND":"OPAQUE";
          slot.doubleSided=src->double_sided!=0;
          slot.cutoff=src->alpha_cutoff;
          slot.occlusion=job.Texture(src->occlusion_texture);
          m.alphaImported=true;
          m.alphaMask=slot.alpha=="MASK";
          m.alphaCutoff=slot.cutoff;
          m.textureOpacity=slot.alpha=="BLEND";
          m.opacity=src->alpha_mode!=cgltf_alpha_mode_opaque ? src->pbr_metallic_roughness.base_color_factor[3] : 1.f;
        }
        if (!m.baseMap.empty()) slot.average=job.averages.at(m.baseMap);
        slot.surface=m;
        content->materials.push_back(slot);
      }
      ModelSlot slot{key,m.name,uint32_t(group.indices.size())};
      if (existing!=scene.models.end()) for (auto& old:existing->slots) if (old.key==key) slot.material=old.material;
      auto found=std::find_if(library.entries.begin(),library.entries.end(),[&](auto& v){return v.name==m.name;});
      if (found==library.entries.end()) library.entries.push_back(m);
      else {
        Require(existing!=scene.models.end(),"Imported material name already in use");
        *found=m;
      }
      slot.lo=slot.hi=group.vertices.front().position;
      for (auto& v:group.vertices) {
        slot.lo=glm::min(slot.lo,v.position);
        slot.hi=glm::max(slot.hi,v.position);
      }
      result.slots.push_back(slot);
      auto base=uint32_t(merged->vertices.size());
      if (const auto it=job.faces.find(id);it!=job.faces.end()) for (auto [from,to]:{std::pair(&it->second.blink,&face.blink),{&it->second.mouth,&face.mouth}}) if (!from->empty()) {
        to->resize(base,glm::vec3(0));
        to->insert(to->end(),from->begin(),from->end());
      }
      merged->vertices.insert(merged->vertices.end(),group.vertices.begin(),group.vertices.end());
      for (auto index:group.indices) merged->indices.push_back(base+index);
      if (!job.rig.offsets.empty()) {
        auto& stream=job.rig.groups[id];
        stream.resize(group.vertices.size());
        auto& dst=job.rig.rig->influences;
        dst.insert(dst.end(),stream.begin(),stream.end());
        job.rig.groups.erase(id);
      }
      group=MeshData{};
    }
    Require(!result.slots.empty(),"No visible triangles");
    std::shared_ptr<Skeleton> before;
    if (person) {
      job.Check(45);
      if (job.rig.offsets.empty()) job.rig.rig.reset();
      else before=std::make_shared<Skeleton>(*job.rig.rig);
      for (auto* shape:{&face.blink,&face.mouth}) if (!shape->empty()) shape->resize(merged->vertices.size(),glm::vec3(0));
      FitBody(*merged,job.rig.rig,person->settings,person->report,&face);
      if (before) {
        // The moves of the file itself come along like moves of any other person.
        before->influences.clear();
        for (const auto& bone:person->report.bones) if (!bone.ours.empty()) before->nodes[&bone-person->report.bones.data()].name=bone.ours;
      }
    }
    if (!content) {
      auto pages=library.Pages();
      Require(!pages->overflow,"Import would exceed the 12 material pages");
      for (auto& entry:job.images)
        Require(pages->Find(entry.second,true)>=0 || pages->Find(entry.second,false)>=0,"Texture decode failed");
    }
    if (content) {
      // Cook each unique mapping independently. Peak decode storage stays
      // bounded to one source image, irrespective of source scene size.
      std::set<std::string> cooked;
      auto cook=[&](const std::string& image,bool color,bool normal=false) {
        if (image.empty()) return;
        auto key=PageName(image,color);
        auto path=DetailPath(key,normal);
        if (path.empty() || !cooked.insert(path.string()).second) return;
        job.Check(65+int(30*cooked.size()/std::max(size_t(1),content->images+cooked.size())));
        auto detail=TextureDetail::Read(key,normal);
        Require(detail.blocks.size()==TextureDetail::bytes,"Cannot compress imported texture");
        Store(path,detail.blocks);
        TexturePages preview;
        Require(LoadPage(preview,key),"Cannot prepare preview texture");
        Store(PreviewPath(key),PreviewFile(preview));
      };
      for (auto& slot:content->materials) {
        auto& m=slot.surface;
        cook(m.baseMap,true);cook(m.normalMap,false,true);
        cook(m.ormMap,false);cook(m.emissionMap,true);
      }
    }
    job.Check(96);
    Header h{job.rig.offsets.empty() && !person?magic:skinMagic,uint32_t(merged->vertices.size()),uint32_t(merged->indices.size())};
    const size_t offset=sizeof(h)+sizeof(Vertex)*h.vertices;
    Bytes bytes(offset+4*h.indices);
    std::memcpy(bytes.data(),&h,sizeof(h));
    std::memcpy(bytes.data()+sizeof(h),merged->vertices.data(),offset-sizeof(h));
    std::memcpy(bytes.data()+offset,merged->indices.data(),4*h.indices);
    if (h.tag==skinMagic) {
      auto& rig=*job.rig.rig;
      const auto fresh=job.rig.rig;
      rig.scale=scale;
      if (!person) ImportClips(*data,job.rig,name,false);
      else if (before && data->animations_count) {
        for (auto& n:before->nodes) if (n.parent<0) {
          n.local=glm::mat4_cast(person->report.turned)*n.local;
          n.translation=glm::vec3(n.local[3]);
          const auto q=person->report.turned*AsQuat(n.rotation);
          n.rotation={q.x,q.y,q.z,q.w};
        }
        const ClipFit fit(*before,rig);
        const auto faces=rig.clips;
        if (fit.usable) try {
          job.rig.rig=before;
          ImportClips(*data,job.rig,name,false);
          job.rig.rig=fresh;
          for (const auto& clip:before->clips) if (clip.duration>.1f) rig.clips.push_back(fit.Put(clip));
          CheckClips(rig);
        } catch (const std::exception&) {job.rig.rig=fresh;rig.clips=faces;} // they are a gift, not a condition
      }
      if (content && !content->model.assetId.empty() && fs::exists(ProjectRoot()/"assets"/"catalog"/(content->model.assetId+".asset"))) {
        const auto old=ReadContent(content->model.assetId);
        const auto* mesh=old.model.Geometry();
        if (mesh && mesh->skin) {
          const auto& previous=*mesh->skin;
          for (const auto& clip:previous.clips) {
            // What the library has is not kept a second time in the mesh of a person.
            if (rig.OwnClip(clip.name) || (leaveMoves && HasMove(clip.name))) continue;
            auto& kept=rig.clips.emplace_back(clip);
            for (auto& t:kept.tracks) {
              auto& oldNode=previous.nodes[t.node];
              auto it=std::find_if(rig.nodes.begin(),rig.nodes.end(),[&](const auto& n){return oldNode.name==n.name;});
              Require(it!=rig.nodes.end() && (it->parent<0 ? oldNode.parent<0 :
                  oldNode.parent>=0 && previous.nodes[oldNode.parent].name==rig.nodes[it->parent].name),
                  "Skeleton changed. Import as a new mesh to keep existing clips safe.");
              t.node=uint32_t(it-rig.nodes.begin());
            }
          }
          CheckClips(rig);
        }
      }
      bytes.reserve(bytes.size()+rig.influences.size()*sizeof(Skeleton::Influence)+256*1024);
      WriteRig(bytes,rig);
      Require(bytes.size()<=24*MiB,"Skeletal mesh exceeds revision budget");
      AttachRig(*merged,job.rig.rig);
      size_t at=0;
      for (auto& slot:result.slots) {
        slot.lo=slot.hi=merged->vertices[merged->indices[at]].position;
        for (size_t i=0;i<slot.count;++i) {
          auto p=merged->vertices[merged->indices[at++]].position;
          slot.lo=glm::min(slot.lo,p);
          slot.hi=glm::max(slot.hi,p);
        }
      }
    }
    result.revision=Key(bytes);
    result.mesh=merged;
    size_t total=bytes.size()+(merged->skin ? merged->vertices.size()*sizeof(Vertex)+128*1024 : 0);
    for (auto& other:scene.models) if (other.name!=name) {
      std::error_code ec;
      Require(other.revision.find_first_not_of("0123456789")==std::string::npos,"Invalid existing cache key");
      auto size=ResidentBytes(Revision(other.revision),ec);
      if (!ec) { Require(size<=levelBytes-total,"The models of the level need more than 4 GB"); total+=size; }
    }
    Require(ModelPlacementsFit(scene,&result),"Reimport exceeds static placement budget");
    Store(Revision(result.revision),bytes);
    job.Check(100);
    if (content) {
      result.assetId=content->model.assetId;
      content->model=std::move(result);
      return true;
    }
    if (existing==scene.models.end()) scene.models.push_back(std::move(result));
    else *existing=std::move(result);
    scene.materials=std::move(library);
    return true;
  } catch(const std::exception& e) { error=e.what(); return false; }
}
bool ReadMove(const std::filesystem::path& path,Skeleton& out,const std::string& name,std::string& error) {
  error.clear();
  try {modelio::ReadMoveFile(path,out,name);} catch (const std::exception& e) {error=e.what();}
  return error.empty();
}
Skeleton::Clip FitMove(const Skeleton& from,const Skeleton::Clip& clip,const Skeleton& to) { return modelio::PutOn(from,clip,to); }
bool WriteMove(const std::filesystem::path& path,const Skeleton& rig,std::string& error) {
  error.clear();
  try {
    const auto bytes=modelio::MoveBytes(rig);
    modelio::Require(WriteFileAtomic(path.string(),bytes.data(),bytes.size()),"Cannot write the move");
  } catch (const std::exception& e) {error=e.what();}
  return error.empty();
}

bool ImportModel(Scene& scene,const std::filesystem::path& path,const std::string& name,float scale,std::string& error) {
  return ConvertModel(scene,path,name,scale,error,nullptr,nullptr,false);
}
#include "Content.inl"
} // namespace cave
