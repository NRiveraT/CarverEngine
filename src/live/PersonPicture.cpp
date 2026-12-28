#include "PersonPicture.h"

#include <engine/scene/Content.h>
#include <engine/scene/Scene.h>
#include <engine/scene/Skeleton.h>
#include <game/Person.h>

#include <imgui_internal.h>
#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace cave {
namespace {
constexpr int kWide=112,kHigh=128,kFine=2;  // drawn twice as fine and averaged

} // namespace

// Triangles with a depth buffer, one light from the front left. Pixels are straight sRGB with coverage.
std::vector<unsigned char> DrawPerson(const ContentAsset& content,int wide,int high,float shown)
{
  Scene scene;
  std::string error;
  if (!AttachContent(scene,content,error,false) || scene.models.empty()) return {};
  const ModelAsset& asset=scene.models.front();
  const MeshData* mesh=asset.Geometry();
  if (!mesh || !mesh->skin) return {};
  const Skeleton& rig=*mesh->skin;
  JointPose pose;
  if (shown!=0 && rig.FindClip("idle")) pose.clip="idle";
  std::vector<glm::mat4> palette;
  const bool posed=rig.Pose(pose,palette);
  std::vector<Vertex> body(mesh->vertices);
  float top=0;
  for (size_t i=0;i<body.size();++i) {
    if (Vertex v;posed && rig.Deform(i,palette,v)) body[i]=v;
    top=std::max(top,body[i].position.y);
  }
  float middle=0;
  int heads=0;
  for (const auto& v:body) if (v.position.y>top-.2f) {middle+=v.position.x;++heads;}
  middle/=float(std::max(heads,1));

  const int w=wide*kFine,h=high*kFine;
  if (shown<=0) {
    float side=0;
    for (const auto& v:body) side=std::max(side,std::abs(v.position.x));
    shown=std::max(top+.1f,(2*side+.1f)*float(high)/float(wide));
    middle=0;
    top=.5f*(top+shown)-.05f; // in the middle of the picture
  }
  const float scale=float(h)/shown;  // metres from the top of the picture to the bottom
  std::vector<float> depth(size_t(w*h),-1e9f);
  std::vector<glm::vec3> color(size_t(w*h),glm::vec3(0));
  const auto pages=scene.materials.Pages();
  const glm::vec3 light=glm::normalize(glm::vec3(-.45f,.5f,.75f));
  const float turn=glm::radians(-18.f);  // a little from the side
  const auto see=[&](glm::vec3 p) {return glm::vec3(std::cos(turn)*p.x+std::sin(turn)*p.z,p.y,-std::sin(turn)*p.x+std::cos(turn)*p.z);};
  size_t first=0;
  for (const auto& slot:asset.slots) {
    const auto material=scene.materials.Resolve(slot.material,glm::vec3(.65f),Projection::Authored,0,glm::mat4(1),*pages);
    for (size_t t=first;t+2<first+slot.count && t+2<mesh->indices.size();t+=3) {
      glm::vec3 at[3],normal[3];
      glm::vec2 uv[3];
      for (int k=0;k<3;++k) {
        const Vertex& v=body[mesh->indices[t+k]];
        const auto p=see(v.position-glm::vec3(middle,top+.05f,0));
        at[k]={float(w)*.5f+p.x*scale,-p.y*scale,p.z};
        normal[k]=see(v.normal);
        uv[k]=glm::unpackHalf2x16(v.texcoord);
      }
      const auto cross=[](glm::vec2 a,glm::vec2 b){return a.x*b.y-a.y*b.x;};
      const float area=cross(glm::vec2(at[1]-at[0]),glm::vec2(at[2]-at[0]));
      if (std::abs(area)<1e-6f) continue;
      const int x0=std::max(0,int(std::min({at[0].x,at[1].x,at[2].x}))),x1=std::min(w-1,int(std::max({at[0].x,at[1].x,at[2].x}))+1);
      const int y0=std::max(0,int(std::min({at[0].y,at[1].y,at[2].y}))),y1=std::min(h-1,int(std::max({at[0].y,at[1].y,at[2].y}))+1);
      for (int y=y0;y<=y1;++y) for (int x=x0;x<=x1;++x) {
        const glm::vec2 p(float(x)+.5f,float(y)+.5f);
        const float b=cross(glm::vec2(at[2])-glm::vec2(at[0]),glm::vec2(at[0])-p)/area,c=-cross(glm::vec2(at[1])-glm::vec2(at[0]),glm::vec2(at[0])-p)/area,a=1-b-c;
        if (a<0 || b<0 || c<0) continue;
        const float z=a*at[0].z+b*at[1].z+c*at[2].z;
        const size_t cell=size_t(y*w+x);
        if (z<=depth[cell]) continue;
        const glm::vec2 tex=a*uv[0]+b*uv[1]+c*uv[2];
        const auto n=glm::normalize(a*normal[0]+b*normal[1]+c*normal[2]+glm::vec3(0,0,1e-6f));
        if (material.params.layers.x>=0 && pages->SampleRGBA(material.params.layers.x,tex).a<.4f) continue;  // hair cards
        depth[cell]=z;
        color[cell]=glm::vec3(material.params.tint)*pages->Sample(material.params.layers.x,tex)*(.35f+.95f*std::max(0.f,glm::dot(n,light)));
      }
    }
    first+=slot.count;
  }
  std::vector<unsigned char> out(size_t(wide*high*4));
  for (int y=0;y<high;++y) for (int x=0;x<wide;++x) {
    glm::vec3 sum(0);
    int hit=0;
    for (int j=0;j<kFine;++j) for (int i=0;i<kFine;++i) {
      const size_t cell=size_t((y*kFine+j)*w+x*kFine+i);
      if (depth[cell]>-1e8f) {sum+=color[cell];++hit;}
    }
    auto* p=&out[size_t((y*wide+x)*4)];
    const auto shade=glm::pow(glm::clamp(sum/float(std::max(hit,1)),glm::vec3(0),glm::vec3(1)),glm::vec3(1/2.2f));
    for (int k=0;k<3;++k) p[k]=static_cast<unsigned char>(shade[k]*255+.5f);
    p[3]=static_cast<unsigned char>(255*hit/(kFine*kFine));
  }
  return out;
}

ImTextureData* PersonPictures::Of(const std::string& file)
{
  const auto found=pictures_.find(file);
  ImTextureData* known=found==pictures_.end()?nullptr:found->second;
  if (known && !stale_.contains(file)) return known;
  const int frame=ImGui::GetFrameCount();
  if (drawnIn_==frame || (known && known->Status!=ImTextureStatus_OK)) return known;
  if (const auto m=missing_.find(file);!known && !stale_.contains(file) && m!=missing_.end() && frame<m->second+30) return nullptr;
  drawnIn_=frame;
  stale_.erase(file);
  std::vector<unsigned char> pixels;
  try {pixels=DrawPerson(ReadContent(PersonId(file)),kWide,kHigh,.62f);} catch (const std::exception&) {}  // not imported yet
  if (pixels.empty()) {missing_[file]=frame;return known;}
  if (!known) {
    known=IM_NEW(ImTextureData)();
    known->Create(ImTextureFormat_RGBA32,kWide,kHigh);
    known->UseColors=true;
    std::copy(pixels.begin(),pixels.end(),known->Pixels);
    known->SetStatus(ImTextureStatus_WantCreate);
    ImGui::RegisterUserTexture(known);
    pictures_[file]=known;
  } else {
    std::copy(pixels.begin(),pixels.end(),known->Pixels);
    const ImTextureRect all{0,0,(unsigned short)kWide,(unsigned short)kHigh};
    known->UsedRect=known->UpdateRect=all;
    known->Updates.resize(0);
    known->Updates.push_back(all);
    known->SetStatus(ImTextureStatus_WantUpdates);
  }
  return known;
}

}  // namespace cave
