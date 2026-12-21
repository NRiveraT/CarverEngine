#pragma once
#include <engine/scene/Skeleton.h>
#include <imgui.h>
#include <engine/scene/AnimBoard.h>

namespace cave {
inline void BoardPicker(const ModelAsset& model,JointPose& pose)
{
  const auto& entries=Boards().entries;
  auto it=entries.find(pose.board);
  const char* label=pose.board.empty()?"Use clip":it==entries.end()?"Missing board":it->second.name.c_str();
  if (ImGui::BeginCombo("Anim Board",label)) {
    if (ImGui::Selectable("Use clip",pose.board.empty())) pose.board.clear();
    for (auto& [id,b]:entries) if (b.Matches(model)) {
      ImGui::PushID(id.c_str());
      if (ImGui::Selectable(b.name.c_str(),id==pose.board)) pose.board=id;
      ImGui::PopID();
    }
    ImGui::EndCombo();
  }
  if (!pose.board.empty() && &ResolveBoard(model,pose)==&pose)
    ImGui::TextWrapped("Board or clips missing. Using fallback clip.");
}
inline void RootMotionPicker(const Skeleton& rig,JointPose& pose)
{
  if (ImGui::BeginCombo("Root lock",pose.lockedRoot.empty()?"None (authored motion)":pose.lockedRoot.c_str())) {
    if (ImGui::Selectable("None (authored motion)",pose.lockedRoot.empty())) pose.lockedRoot.clear();
    for (const auto& node:rig.nodes) {
      if (node.name.empty()) continue;
      ImGui::PushID(&node);
      if (ImGui::Selectable(node.name.c_str(),pose.lockedRoot==node.name)) pose.lockedRoot=node.name;
      ImGui::PopID();
    }
    ImGui::EndCombo();
  }
  ImGui::SetItemTooltip("Hold this bone at its starting position and rotation.");
}
}
