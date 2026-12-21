#include "LiveEditor.h"
#include <carver/LightTiles.h>
#include <carver_ui/CarverEditor.h>
#include <algorithm>
#include <cmath>
#include <queue>

namespace cave {
using namespace carver;

void LiveEditor::DrawIndirectView(App& app)
{
  const bool surface = app.view.mode == ViewMode::SurfelLighting;
  const auto& data = surface ? app.surfelPreview : app.skyVolume;
  const auto rect = viewRectPoints_;
  ImGui::SetNextWindowPos({rect.x + paletteWidth_ + 12, rect.y + toolbarHeight_ + 70}, ImGuiCond_FirstUseEver);
  if (ImGui::Begin("Indirect Lighting", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    if (ImGui::RadioButton(app.scene.render.StaticProbes()?"Static probe bounce":"Surfels", surface)) app.view.mode = ViewMode::SurfelLighting;
    ImGui::SameLine();
    if (ImGui::RadioButton("Volume probes", !surface)) app.view.mode = ViewMode::ProbeLighting;
    ImGui::SliderFloat("Gain", &app.indirectGain, 0.1f, 32.f, "%.2fx",
                       ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
    if (surface) {
      if(app.scene.render.StaticProbes()) {
        if(app.options.tileCheck!=9) app.surfaceDiagnostic=0;
        ImGui::TextDisabled("Use Static Probe Coverage in Lit to check for gaps.");
      } else if(data && data->layout==SurfaceLayout::BakedTiles) {
        ImGui::Combo("Display",&app.surfaceDiagnostic,"Indirect RGB\0Coverage\0Probe fallback\0Cell grid\0Page occupancy\0Adaptive detail (preview only)\0Raw paths\0Filtered paths\0Packed bounces\0Displayed bounce + probe fallback\0Texel density\0Path variance\0");
        if(app.surfaceDiagnostic==11) ImGui::TextDisabled("Blue = low variance. Red = high. Magenta = no tile.");
        if(app.surfaceDiagnostic==10) ImGui::Text("Projected samples per metre   %.2f",1.f/data->cell);
        if(app.surfaceDiagnostic>=6 && app.surfaceDiagnostic<=8) ImGui::TextDisabled("Neutral gain before bounce controls. Magenta = probe fallback.");
      } else {
        if(app.surfaceDiagnostic>5) app.surfaceDiagnostic=0;
        ImGui::Combo("Display",&app.surfaceDiagnostic,"Indirect RGB\0Reconstruction coverage\0Probe fallback weight\0Cell grid\0Page occupancy\0Adaptive detail\0");
      }
      if (app.surfaceDiagnostic == 5) ImGui::TextDisabled("Gold = fine contribution. Navy = base only. Continuous layout.");
      if (app.surfaceDiagnostic == 4) ImGui::TextDisabled("Red = sparse, green = full. Direction-weighted. Paged layouts only.");
      if (app.surfaceDiagnostic == 1) ImGui::TextDisabled("White = full surface weight. Black = none.");
      if (app.surfaceDiagnostic == 2) ImGui::TextDisabled("Red = fallback weight. Blue = surface weight.");
      ImGui::TextDisabled("Change lighting in World Settings.");
    }
    if (!surface) ImGui::Checkbox("Include ambient sky", &app.includeProbeSky);
    if (data) {
      ImGui::Text("%s   %.3f m cells",surface ? (app.scene.render.StaticProbes()?"Static bounce":"First + second bounce") : "Probe lighting",data->cell);
      if (!surface || !app.surfaceDiagnostic) ImGui::TextDisabled("Neutral material. Magenta = missing data.");
      if (surface) {
        if (const auto* s = carver_.Surfels(); s && s->tiles) {
          ImGui::Text("%zu lighting points   %u samples   %u bounces",s->tiles->values.size(),s->pathSamples,s->pathDepth);
        } else if (const auto* s = carver_.Surfels(); s && s->count && s->preview == data) {
          ImGui::Text("Requested %.3f m   RMS spacing %.3f m",s->targetSpacing,std::sqrt(s->area/s->count));
          ImGui::Text("%zu / %zu surfels   up to %u rays",s->count,SurfelSet::limit,16*s->completedPasses);
          if (s->adaptive) {
            ImGui::Text("Detail pages %u   fine cell %.3f m",data->detailPages,data->cell/1.5f);
            ImGui::Text("Stable paths skipped %zu",s->settledSamples);
          }
          ImGui::Text("CPU payload (MiB)   samples %.2f   light %.2f   paths %.2f",
              s->count*sizeof(Surfel)/1048576.,s->count*sizeof(SurfelLight)/1048576.,s->transportBytes/1048576.);
        }
        ImGui::Text("Atlas payload %.2f MiB",data->texels.size()/1048576.);
        if (data->pageCapacity) {
          ImGui::Text("Pages %u / %u   retries %u",data->pageCount,data->pageCapacity,data->allocationRetries);
          ImGui::Text("Occupied cells %.1f%% (including borders)",100.*data->occupiedCells/
              (data->pageCount*(data->layout == SurfaceLayout::VirtualLightmaps || data->layout == SurfaceLayout::BakedTiles ? 100. : 216.)));
        }
      }
    } else if (surface && !carver_.SurfelError().empty()) ImGui::TextUnformatted(carver_.SurfelError().c_str());
    else ImGui::TextDisabled(surface ? "Waiting for the surfel solve..." : "Waiting for the volume bake...");
  }
  ImGui::End();
}

void LiveEditor::DrawSurfels(App& app)
{
  const auto* set = carver_.Surfels();
  const auto rect = viewRectPoints_;
  ImGui::SetNextWindowPos({rect.x + paletteWidth_ + 12, rect.y + toolbarHeight_ + 70}, ImGuiCond_FirstUseEver);
  const bool expanded = ImGui::Begin("Surfels", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
  if (!set) {
    if (expanded) ImGui::TextUnformatted(carver_.SurfelError().empty()
        ? "Waiting for the surface lighting solve..." : carver_.SurfelError().c_str());
    ImGui::End();
    return;
  }
  if (expanded) {
    ImGui::Text("%zu samples   %zu reused   %.1f m2", set->count, set->reused, set->area);
    ImGui::Text("%zu of %zu hemisphere samples reused",set->reusedPaths,set->count);
    ImGui::Text("Target %.2f m   %s", set->targetSpacing, set->limited ? "Budget limited" : "Full density");
    ImGui::Combo("Color", &surfelChannel_, "Source\0Face normal\0Albedo\0Direct + sky\0First bounce\0Second bounce\0Indirect total\0Shaded total\0Ambient accessibility\0Transport noise\0Before local filter\0Sample spacing\0");
    if ((surfelChannel_ >= 3 && surfelChannel_ <= 7) || surfelChannel_ == 10)
      ImGui::SliderFloat("Preview gain", &surfelExposure_, 0.1f, 32.f, "%.2f", ImGuiSliderFlags_Logarithmic);
    ImGui::Combo("Show", &surfelFilter_, "All\0Carver\0CSG\0Standalone\0");
    ImGui::SliderFloat("Range", &surfelRange_, 0.5f, 30.f, "%.1f m", ImGuiSliderFlags_AlwaysClamp);
    ImGui::Checkbox("Draw normals", &surfelNormals_);
    ImGui::Checkbox("Front faces only", &surfelFront_);
    if (!surfelChannel_) ImGui::TextDisabled("Carver = gold   CSG = cyan   Standalone = green");
    ImGui::TextDisabled("X-ray overlay. Hover a sample for details.");
  }
  struct Marker {
    float depth;
    ImVec2 point;
    const Surfel* sample;
    const SurfelBatch* batch;
    const SurfelLight* light;
    bool operator<(const Marker& b) const { return depth < b.depth; }
  };
  const auto vp = app.ViewProjection();
  auto project = [&](glm::vec3 p, ImVec2& screen) {
    const auto clip = vp * glm::vec4(p,1);
    if (clip.w <= 0 || clip.z < 0 || clip.z > clip.w ||
        std::abs(clip.x) > clip.w || std::abs(clip.y) > clip.w) return false;
    screen = {rect.x + rect.z*(0.5f + 0.5f*clip.x/clip.w), rect.y + rect.w*(0.5f - 0.5f*clip.y/clip.w)};
    return true;
  };
  // Keep only the closest visible candidates. Bound draw-list memory
  // independently of the number of samples in the CPU cache.
  constexpr size_t cap = 1200;
  std::priority_queue<Marker> markers;
  size_t candidates = 0;
  for (size_t b = 0; b < set->batches.size(); ++b) {
    const auto& batch = set->batches[b];
    if (surfelFilter_ && int(batch->owner.source)+1 != surfelFilter_) continue;
    for (size_t i = 0; i < batch->samples.size(); ++i) {
      const auto& s = batch->samples[i];
      const auto toEye = app.camera.position - s.position;
      const float d2 = glm::dot(toEye,toEye);
      if (d2 > surfelRange_*surfelRange_ || (surfelFront_ && glm::dot(s.normal,toEye) <= 0)) continue;
      ImVec2 point;
      if (!project(s.position, point)) continue;
      ++candidates;
      if (markers.size() == cap) {
        if (d2 >= markers.top().depth) continue;
        markers.pop();
      }
      markers.push({d2,point,&s,batch.get(),&set->lighting[b][i]});
    }
  }
  if (expanded) ImGui::Text("Showing %zu of %zu in view", markers.size(), candidates);
  ImGui::End();

  const auto mouse = ImGui::GetMousePos();
  float best = 49;
  Marker hover{};
  auto* draw = ImGui::GetBackgroundDrawList();
  draw->PushClipRect({rect.x,rect.y},{rect.x+rect.z,rect.y+rect.w},true);
  while (!markers.empty()) {
    const auto m = markers.top();
    markers.pop();
    const auto& s = *m.sample;
    const auto a = m.point;
    const auto source = m.batch->owner.source;
    ImU32 color = source == SurfelSource::Carver ? IM_COL32(255,193,60,255) :
                  source == SurfelSource::CSG ? IM_COL32(52,221,255,255) : IM_COL32(77,244,128,255);
    if (surfelChannel_) {
      const auto& light = *m.light;
      glm::vec3 c;
      switch (surfelChannel_) {
        case 1: c = s.normal*0.5f+0.5f; break;
        case 2: c = glm::sqrt(m.sample->diffuse); break;
        case 3: c = light.direct; break;
        case 4: c = light.first; break;
        case 5: c = light.second; break;
        case 6: c = light.first + light.second; break;
        case 7: c = m.sample->diffuse * (light.direct + light.first + light.second); break;
        case 9: {
          float noise = std::sqrt(light.variance)/(glm::length(light.rawIndirect)+.001f);
          c = glm::mix(glm::vec3(0,.3f,.6f),glm::vec3(1,.25f,0),std::min(1.f,noise));
          break;
        }
        case 10: c = light.rawIndirect; break;
        case 11: c = glm::vec3(std::min(1.f,std::sqrt(s.area)/.5f)); break;
        default: c = glm::vec3(light.accessibility); break;
      }
      if ((surfelChannel_ >= 3 && surfelChannel_ <= 7) || surfelChannel_ == 10)
        c = glm::sqrt(1.f - glm::exp(-c * surfelExposure_));
      color = ImGui::ColorConvertFloat4ToU32({c.r,c.g,c.b,1});
    }
    ImVec2 end;
    if (surfelNormals_ && project(s.position + s.normal * std::sqrt(s.area)*0.6f, end))
      draw->AddLine(a,end,IM_COL32(245,245,245,200),1.2f);
    draw->AddRectFilled({a.x-2.5f,a.y-2.5f},{a.x+2.5f,a.y+2.5f},color);
    const float dx = a.x-mouse.x, dy = a.y-mouse.y;
    if (dx*dx+dy*dy <= best) {
      best = dx*dx+dy*dy;
      hover = m;
    }
  }
  if (hover.sample && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow)) {
    draw->AddCircle(hover.point,7,IM_COL32_WHITE,12);
    const auto& owner = hover.batch->owner;
    const auto& s = *hover.sample;
    ImGui::BeginTooltip();
    if (owner.source == SurfelSource::Carver) ImGui::Text("Carver chunk [%d, %d, %d]",owner.x,owner.y,owner.z);
    else ImGui::Text("%s #%u",owner.source == SurfelSource::CSG ? "CSG brush" : "Standalone",owner.id);
    auto row = [](const char* name, glm::vec3 v) { ImGui::Text("%s  %.3f  %.3f  %.3f",name,v.x,v.y,v.z); };
    row("World (m)",s.position);
    row("Normal",s.normal);
    row("Diffuse",s.diffuse);
    row("Emission",s.emission);
    row("Direct + sky",hover.light->direct);
    row("Before local filter",hover.light->rawIndirect);
    ImGui::Text("Variance estimate %.6g   spacing %.3f m",hover.light->variance,std::sqrt(s.area));
    row("First bounce",hover.light->first);
    row("Second bounce",hover.light->second);
    ImGui::Text("Ambient accessibility %.3f",hover.light->accessibility);
    ImGui::Text("Area %.5f m2   %s",s.area,hover.batch->twoSided ? "Two-sided sheet" : "Single side");
    ImGui::EndTooltip();
  }
  draw->PopClipRect();
}
}  // namespace cave
