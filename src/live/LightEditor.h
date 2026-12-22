#pragma once
#include <engine/scene/Light.h>
#include <live/Inspector.h>

namespace cave::inspect {

// Both inspectors edit the same light settings. Position, attachment and
// activation belong to the owner and are edited by its inspector.
inline void LightDetails(LightSettings& light, LightType& type,
                         const LightSettings& defaults, LightType defaultType)
{
  auto row=[](const char* name, auto& value, const auto& initial) {
    ImGui::PushID(name);
    Inspect(name,value,initial);
    ImGui::PopID();
  };
  row("type",type,defaultType);
  row("color",light.color,defaults.color);
  row("intensity",light.intensity,defaults.intensity);
  row("range",light.range,defaults.range);
  if (type==LightType::Spot) {
    row("spotAngleDeg",light.spotAngleDeg,defaults.spotAngleDeg);
    row("spotSoftness",light.spotSoftness,defaults.spotSoftness);
  }
  ImGui::SeparatorText("Shadows");
  row("castShadows",light.castShadows,defaults.castShadows);
  row("emitterRadius",light.emitterRadius,defaults.emitterRadius);
  ImGui::PushID("heightFieldShadows");
  Inspect("Height-field shadows",light.heightFieldShadows);
  ImGui::SetItemTooltip("Adds fine shadows in surface grooves. Works without a shadow map. Overlapping lights cost more.");
  Reset(light.heightFieldShadows,defaults.heightFieldShadows);
  ImGui::PopID();
  ImGui::SeparatorText("Volumetric fog");
  row("lightsFog",light.lightsFog,defaults.lightsFog);
  if (light.lightsFog) row("fogScattering",light.fogScattering,defaults.fogScattering);
}

}  // namespace cave::inspect
