#pragma once
#include <engine/scene/Light.h>
#include <live/Inspector.h>

namespace cave::inspect {

// The same property list drives placed, attached and multi-selected lights.
template<class Row,class All>
void LightRows(Row row,All all,bool spots)
{
  using L=LightSettings;
  row("color",&L::color);
  row("intensity",&L::intensity);
  row("range",&L::range);
  if (spots) {
    row("spotAngleDeg",&L::spotAngleDeg);
    row("spotSoftness",&L::spotSoftness);
  }
  ImGui::SeparatorText("Shadows");
  row("castShadows",&L::castShadows);
  row("emitterRadius",&L::emitterRadius);
  row("Height-field shadows",&L::heightFieldShadows,
      "Shadows in close-up terrain grooves. Most visible with light from the side. Requires streamed height detail.");
  ImGui::SeparatorText("Volumetric fog");
  row("lightsFog",&L::lightsFog);
  if (all(&L::lightsFog)) row("fogScattering",&L::fogScattering);
}

inline void LightDetails(LightSettings& light, LightType& type,
                         const LightSettings& defaults, LightType defaultType)
{
  ImGui::PushID("type");
  Inspect("type",type,defaultType);
  ImGui::PopID();
  LightRows([&](const char* name,auto field,const char* tip=nullptr) {
    ImGui::PushID(name);
    Inspect(name,light.*field);
    if (tip) ImGui::SetItemTooltip("%s",tip);
    Reset(light.*field,defaults.*field);
    ImGui::PopID();
  },[&](auto field){return light.*field;},type==LightType::Spot);
}

}  // namespace cave::inspect
