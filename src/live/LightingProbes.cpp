#include "LiveEditor.h"
#include <engine/gpu/ProbeDebug.h>
#include <algorithm>

namespace cave {
namespace {
const char* StateName(const ProbeDebug& p)
{
  if (p.valid) return "Valid air";
  if (p.state == ProbeState::Rock) return "Invalid - Carver rock";
  if (p.state == ProbeState::Solid) return "Invalid - closed solid";
  return "Invalid - untraced";
}

ImU32 MarkerColor(const ProbeDebug& p, int channel)
{
  if (!p.valid) {
    if (p.state == ProbeState::Rock) return IM_COL32(255,70,95,255);
    if (p.state == ProbeState::Solid) return IM_COL32(255,163,46,255);
    return IM_COL32(173,131,255,255);
  }
  glm::vec3 c;
  switch (channel) {
    case 1: c = glm::vec3(std::sqrt(p.sky)); break;
    case 2: c = glm::vec3(p.sun); break;
    case 3: c = glm::sqrt(p.reflected); break;
    case 4: c = glm::sqrt(p.tint); break;
    case 5: c = p.face * 0.5f + 0.5f; break;
    case 6: c = p.normal * 0.5f + 0.5f; break;
    default: return IM_COL32(66,232,145,255);
  }
  return ImGui::ColorConvertFloat4ToU32(ImVec4(c.x, c.y, c.z, 1));
}

void VectorRow(const char* name, glm::vec3 v)
{
  ImGui::Text("%s  %.3f  %.3f  %.3f", name, v.x, v.y, v.z);
}

void InspectProbe(const ProbeDebug& p, glm::ivec3 q)
{
  ImGui::BeginTooltip();
  ImGui::Text("[%d, %d, %d]   %s", q.x, q.y, q.z, StateName(p));
  VectorRow("World (m)", p.position);
  if (p.valid) {
    ImGui::Separator();
    ImGui::Text("Sky after AO  %.3f     Sun  %.3f", p.sky, p.sun);
    VectorRow("Sun bounce RGB", p.reflected);
    VectorRow("Local tint (weighted)", p.tint);
    VectorRow("Nearest face", p.face);
    VectorRow("Bounce normal", p.normal);
    ImGui::Text("Weight %.3f    Coherence %.3f", p.weight, p.coherence);
    if (p.normal != glm::vec3(0)) ImGui::Text("Plane distance %.3f m", p.distance);
    else ImGui::TextDisabled("No usable bounce plane");
    if (p.face == glm::vec3(0)) ImGui::TextDisabled("No reflecting face sampled");
  }
  ImGui::EndTooltip();
}
}  // namespace

void LiveEditor::LightingProbes(App& app)
{
  const auto& rect = viewRectPoints_;
  ImGui::SetNextWindowPos({rect.x + paletteWidth_ + 12, rect.y + toolbarHeight_ + 70}, ImGuiCond_FirstUseEver);
  const bool expanded = ImGui::Begin("Lighting Probes", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
  if (!app.skyVolume || !ProbeDebug::Available(*app.skyVolume)) {
    if (expanded) ImGui::TextDisabled("Waiting for a world lighting bake.");
    ImGui::End();
    return;
  }
  const auto& v = *app.skyVolume;
  if (expanded) {
    ImGui::Text("Last bake   %d x %d x %d    %.5g m", v.dims.x, v.dims.y, v.dims.z, v.cell);
    ImGui::PushItemWidth(180);
    ImGui::Combo("Display", &probeChannel_, "Validity\0Sky after AO\0Sun visibility\0Sun bounce RGB\0Local tint\0Nearest face\0Bounce normal\0");
    ImGui::Combo("Show", &probeFilter_, "All probes\0Valid only\0Invalid only\0");
    ImGui::Combo("Slice", &probeSlice_, "Volume\0X plane\0Y plane\0Z plane\0");
    ImGui::SliderInt("Radius (cells)", &probeRadius_, 1, 4, "%d", ImGuiSliderFlags_AlwaysClamp);
    ImGui::Checkbox("Follow camera", &probeFollow_);
    ImGui::Checkbox("Draw normals", &probeNormals_);
    ImGui::PopItemWidth();
  }
  if (probeFollow_) {
    const auto focus = app.camera.position + app.camera.Forward() * (v.cell * 5.f);
    probeCenter_ = glm::ivec3(glm::floor((focus - v.origin) / v.cell));
  }
  if (expanded) {
    if (ImGui::InputInt3("Center", &probeCenter_.x)) probeFollow_ = false;
    ImGui::TextDisabled("Hover a marker to inspect its stored values.");
    ImGui::TextUnformatted("Green = air   Red = rock   Orange = solid");
    ImGui::TextUnformatted("Purple = untraced    Cross = invalid");
    ImGui::TextUnformatted("Yellow = nearest face   Cyan = bounce normal");
    if (probeChannel_ == 1 || probeChannel_ == 3 || probeChannel_ == 4)
      ImGui::TextDisabled("Square-root display. Readouts are linear.");
  }
  ImGui::End();
  probeCenter_ = glm::clamp(probeCenter_, glm::ivec3(0), v.dims - 1);
  glm::ivec3 radius(std::clamp(probeRadius_, 1, 4));
  if (probeSlice_) radius[probeSlice_-1] = 0;
  const auto lo = glm::max(probeCenter_ - radius, glm::ivec3(0));
  const auto hi = glm::min(probeCenter_ + radius, v.dims - 1);
  const auto vp = app.ViewProjection();
  auto project = [&](glm::vec3 pos, ImVec2& screen) {
    const auto c = vp * glm::vec4(pos, 1);
    if (c.w <= 0 || c.z < 0 || c.z > c.w || std::abs(c.x) > c.w || std::abs(c.y) > c.w) return false;
    screen = {rect.x + rect.z * (0.5f + 0.5f*c.x/c.w), rect.y + rect.w * (0.5f - 0.5f*c.y/c.w)};
    return true;
  };
  // X-ray overlay, bounded to 9^3 markers. No scene selection or GPU readback.
  auto* draw = ImGui::GetBackgroundDrawList();
  draw->PushClipRect({rect.x,rect.y}, {rect.x+rect.z,rect.y+rect.w}, true);
  const auto mouse = ImGui::GetMousePos();
  float best = 64.f;
  glm::ivec3 hover(-1);
  ImVec2 selected{};
  for (int z = lo.z; z <= hi.z; ++z)
    for (int y = lo.y; y <= hi.y; ++y)
      for (int x = lo.x; x <= hi.x; ++x) {
        const glm::ivec3 q(x,y,z);
        const auto p = ProbeDebug::Read(v, q);
        if ((probeFilter_ == 1 && !p.valid) || (probeFilter_ == 2 && p.valid)) continue;
        ImVec2 a;
        if (!project(p.position, a)) continue;
        const auto color = MarkerColor(p, probeChannel_);
        if (p.valid) {
          auto line = [&](glm::vec3 normal, float scale, ImU32 tint) {
            ImVec2 b;
            if (normal != glm::vec3(0) && project(p.position + normal * (scale*v.cell), b))
              draw->AddLine(a,b,tint,1.6f);
          };
          if (probeNormals_) {
            line(p.face, 0.46f, IM_COL32(255,220,65,255));
            line(p.normal, 0.29f, IM_COL32(50,228,255,255));
          }
          draw->AddRectFilled({a.x-4,a.y-4},{a.x+4,a.y+4}, IM_COL32(195,195,195,230));
          draw->AddRectFilled({a.x-3,a.y-3},{a.x+3,a.y+3}, color);
        } else {
          draw->AddLine({a.x-3,a.y-3},{a.x+3,a.y+3},color,2);
          draw->AddLine({a.x+3,a.y-3},{a.x-3,a.y+3},color,2);
        }
        const float dx = a.x-mouse.x, dy = a.y-mouse.y;
        if (dx*dx + dy*dy < best) {
          best = dx*dx + dy*dy;
          hover = q;
          selected = a;
        }
      }
  if (hover.x >= 0 && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow)) {
    draw->AddCircle(selected, 8, IM_COL32_WHITE, 16, 1.5f);
    InspectProbe(ProbeDebug::Read(v, hover), hover);
  }
  draw->PopClipRect();
}
}  // namespace cave
