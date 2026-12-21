#include "LiveEditor.h"
#include <carver_ui/CarverEditor.h>
#include <engine/gpu/StaticProbeDebug.h>
#include <im3d.h>
#include <algorithm>
#include <vector>

namespace cave {
namespace {
using Sample=StaticProbeDebug;
using V=glm::vec3;
using I=glm::ivec3;

const char* Reason(Sample::State state) {
  switch(state) {
    case Sample::Active: return "Active";
    case Sample::Skipped: return "Skipped empty space";
    case Sample::Rock: return "Inside Carver rock";
    case Sample::Solid: return "Inside a closed solid";
    case Sample::TooClose: return "Too close to a surface";
    case Sample::Error: return "Inconsistent probe data";
    default: return "No diagnostics";
  }
}

V Marker(Sample::State state) {
  switch(state) {
    case Sample::Active: return {.2f,1.f,.7f};
    case Sample::Skipped: return {.55f,.58f,.64f};
    case Sample::Rock: return {1,.26f,.33f};
    case Sample::Solid: return {1,.65f,.12f};
    case Sample::TooClose: return {.72f,.38f,1};
    case Sample::Error: return {1,0,1};
    default: return {1,1,1};
  }
}

void Inspect(const Sample& p,I cell) {
  ImGui::BeginTooltip();
  ImGui::Text("Grid  %d  %d  %d     %s",cell.x,cell.y,cell.z,Reason(p.state));
  ImGui::Text("World  %.2f  %.2f  %.2f m",p.position.x,p.position.y,p.position.z);
  if(p.valid) {
    if(p.state==Sample::Active) ImGui::Text("%u of %u rays hit geometry",p.hits,p.rays);
    ImGui::SeparatorText("Stored light (linear RGB)");
    for(int i=0;i<6;++i) {
      const auto c=p.lobes[i];
      ImGui::Text("%c%c    %.5g    %.5g    %.5g",i%2?'-':'+',"XYZ"[i/2],c.x,c.y,c.z);
    }
  }
  ImGui::EndTooltip();
}

struct Dot {
  Sample sample;
  I cell;
  float distance;
};

// Im3d draws after the scene without a depth buffer. Draw the visible
// hemisphere back to front in world space, with a rim to make black
// samples distinguishable from unoccupied points even in a dark room.
void Sphere(const Dot& dot,V eye,V right,float radius,int channel,float gain,bool highlight) {
  const auto& p=dot.sample;
  V z=glm::normalize(eye-p.position);
  V y=glm::normalize(glm::cross(z,right));
  V x=glm::cross(y,z);
  const auto rim=highlight?V(1):Marker(p.state);
  auto emit=[&](V offset,V c) {
    auto a=p.position+offset*radius;
    Im3d::Vertex(Im3d::Vec3(a.x,a.y,a.z),Im3d::Color(c.x,c.y,c.z,1));
  };
  auto light=[&](V n) {
    if(!p.valid) return rim;
    if(channel==0) {
      V l=p.Evaluate(n)*gain;
      return glm::sqrt(l/(V(1)+l));
    }
    const float shade=.45f+.55f*std::max(0.f,glm::dot(n,z*.8f+y*.6f));
    if(channel==2) return shade*glm::mix(V(1,.22f,.15f),V(.1f,.8f,1),float(p.hits)/p.rays);
    return shade*rim;
  };
  constexpr int sides=12;
  V a=x;
  for(int k=1;k<=sides;++k) {
    const float angle=k*(6.283185307f/sides);
    const V b=x*std::cos(angle)+y*std::sin(angle);
    const V u=.70710678f*(z+a),v=.70710678f*(z+b);
    const V ca=light(a),cb=light(b),cu=light(u),cv=light(v);
    emit(z,light(z));emit(u,cu);emit(v,cv);
    emit(u,cu);emit(a,ca);emit(b,cb);
    emit(b,cb);emit(v,cv);emit(u,cu);
    const auto outer=highlight?1.18f:1.07f;
    emit(a,rim);emit(outer*a,rim);emit(outer*b,rim);
    emit(outer*b,rim);emit(b,rim);emit(a,rim);
    a=b;
  }
}
} // namespace

void LiveEditor::StaticProbePlacement(App& app) {
  const auto& field=app.surfelPreview;
  const auto grid=field?Sample::Grid(*field):I(0);
  auto& s=staticProbeView_;
  const auto rect=viewRectPoints_;
  ImGui::SetNextWindowPos({rect.x+paletteWidth_+12,rect.y+toolbarHeight_+70},ImGuiCond_FirstUseEver);
  bool open=true;
  bool expanded=ImGui::Begin("Static Probe Placement",&open,ImGuiWindowFlags_AlwaysAutoResize);
  if(grid==I(0)) {
    if(expanded) ImGui::TextWrapped("%s",carver_.BakeStatus().c_str());
    ImGui::End();
    if(!open) app.view.mode=ViewMode::Lit;
    return;
  }
  if(expanded) {
    ImGui::Text("%u active   %d × %d × %d   %.2f m",field->occupiedCells,grid.x,grid.y,grid.z,field->cell);
    ImGui::TextDisabled("X-ray view. Hover a sphere for its stored values.");
    ImGui::PushItemWidth(175);
    ImGui::Combo("Display",&s.channel,"Captured light\0Placement status\0Ray hits\0");
    if(s.channel==0) ImGui::SliderFloat("Preview gain",&s.gain,.1f,128.f,"%.2fx",ImGuiSliderFlags_Logarithmic|ImGuiSliderFlags_AlwaysClamp);
    if(s.channel==2) ImGui::TextDisabled("Red = few hits. Blue = many hits.");
    ImGui::Combo("Show",&s.filter,"Active\0All positions\0Rejected\0Skipped\0No hits\0");
    ImGui::Combo("Slice",&s.slice,"3D volume\0X plane\0Y plane\0Z plane\0");
    ImGui::SliderInt("Radius (cells)",&s.radius,1,3,"%d",ImGuiSliderFlags_AlwaysClamp);
    ImGui::SliderFloat("Sphere size",&s.size,.025f,.16f,"%.3f",ImGuiSliderFlags_AlwaysClamp);
    ImGui::Checkbox("Follow camera",&s.follow);
  }
  const V eye=app.camera.position;
  if(s.follow) s.center=I(glm::round((eye-field->origin)/field->cell+app.camera.Forward()*float(s.radius+1)));
  if(expanded) {
    if(ImGui::InputInt3("Grid center",&s.center.x)) s.follow=false;
    ImGui::PopItemWidth();
    ImGui::TextUnformatted("Mint = active, even when the center is black.");
    if(s.filter!=0) {
      ImGui::TextUnformatted("Red = rock, orange = solid, violet = too close.");
      ImGui::TextUnformatted("Gray = skipped, pink = inconsistent data.");
    }
  }
  s.center=glm::clamp(s.center,I(0),grid-1);
  I r(std::clamp(s.radius,1,3));
  if(s.slice) r[s.slice-1]=0;
  const auto lo=glm::max(s.center-r,I(0)),hi=glm::min(s.center+r,grid-1);
  const float radius=field->cell*s.size;
  const auto vp=app.ViewProjection();
  std::vector<Dot> dots;
  dots.reserve(343);
  int active=0,rejected=0,skipped=0,errors=0;
  for(int z=lo.z;z<=hi.z;++z) for(int y=lo.y;y<=hi.y;++y) for(int x=lo.x;x<=hi.x;++x) {
    const I q(x,y,z);
    const auto p=Sample::Read(*field,q);
    if(p.state==Sample::Error || p.state==Sample::Unknown) ++errors;
    else if(p.valid) ++active;
    else if(p.state==Sample::Skipped) ++skipped;
    else ++rejected;
    if((s.filter==0 && !p.valid && p.state!=Sample::Error) ||
       (s.filter==2 && (p.valid || p.state==Sample::Skipped)) ||
       (s.filter==3 && p.state!=Sample::Skipped) ||
       (s.filter==4 && (p.state!=Sample::Active || p.hits))) continue;
    const auto c=vp*glm::vec4(p.position,1);
    if(c.w<=2*radius || c.z<0 || c.z>c.w || std::abs(c.x)>c.w || std::abs(c.y)>c.w) continue;
    dots.push_back({p,q,glm::length(p.position-eye)});
  }
  if(expanded) {
    ImGui::Text("Region   %d active   %d rejected   %d skipped",active,rejected,skipped);
    if(errors) ImGui::TextColored({1,.4f,.8f,1},"%d missing or inconsistent records",errors);
    if(dots.empty()) ImGui::TextDisabled("No matching positions in view. Try All positions.");
  }
  ImGui::End();
  if(!open) {app.view.mode=ViewMode::Lit;return;}
  std::sort(dots.begin(),dots.end(),[](const auto& a,const auto& b){return a.distance>b.distance;});
  const auto mouse=ImGui::GetMousePos();
  const Dot* picked=nullptr;
  // Use the full projected Y basis so looking straight up or down does
  // not shrink the hover target. The actual markers are in world space.
  const float focal=.5f*rect.w*glm::length(V(vp[0][1],vp[1][1],vp[2][1]));
  if(!ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow)) for(const auto& dot:dots) {
    const auto c=vp*glm::vec4(dot.sample.position,1);
    const float dx=mouse.x-(rect.x+.5f*rect.z*(1+c.x/c.w));
    const float dy=mouse.y-(rect.y+.5f*rect.w*(1-c.y/c.w));
    const float size=std::max(5.f,focal*radius/c.w);
    if(dx*dx+dy*dy<=size*size) picked=&dot;
  }
  if(picked) Inspect(picked->sample,picked->cell);
  if(dots.empty()) return;
  Im3d::BeginTriangles();
  for(const auto& dot:dots) Sphere(dot,eye,app.camera.Right(),radius,s.channel,s.gain,&dot==picked);
  Im3d::End();
}
} // namespace cave
