#pragma once
// Tags as one line of text, "Enemy, Coin", with the tags that exist already one click away.

#include <engine/App.h>
#include <live/EditorUi.h>

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <set>
#include <string>
#include <vector>

namespace cave {

inline std::set<std::string> KnownTags(const App& app)
{
  std::set<std::string> all{"Player"};
  for (const auto& asset : app.actorAssets) all.insert(asset.tags.begin(), asset.tags.end());
  for (const auto& placed : app.scene.actors) all.insert(placed.tags.begin(), placed.tags.end());
  return all;
}

inline std::vector<std::string> TagsFromText(const std::string& text)
{
  std::vector<std::string> tags;
  for (size_t from = 0; from <= text.size();) {
    const size_t comma = std::min(text.find(',', from), text.size());
    const size_t a = text.find_first_not_of(" \t", from), b = text.find_last_not_of(" \t", comma ? comma - 1 : 0);
    if (a < comma && b != std::string::npos && b >= a) {
      auto tag = text.substr(a, b - a + 1);
      if (std::find(tags.begin(), tags.end(), tag) == tags.end()) tags.push_back(std::move(tag));
    }
    from = comma + 1;
  }
  return tags;
}

inline void TagField(const char* label, std::vector<std::string>& tags)
{
  // While somebody types, the text is theirs: a comma at its end is no tag yet.
  static ImGuiID typing = 0;
  static std::string typed;
  std::string text;
  for (const auto& tag : tags) text += (text.empty() ? "" : ", ") + tag;
  const ImGuiID id = ImGui::GetID(label);
  if (typing == id) text = typed;
  ImGui::InputTextWithHint(ui::Label(label), "Enemy, Coin", &text);
  if (ImGui::IsItemActive()) {
    typing = id;
    typed = text;
  } else if (typing == id) {
    typing = 0;
  }
  if (ImGui::IsItemEdited()) tags = TagsFromText(text);
  ImGui::SetItemTooltip("Words that boards ask for: Has Tag, Count, Nearest, For Each. Separate them with commas.");
}

// One tag, typed or picked.
inline void TagPicker(const App& app, const char* id, std::string& tag)
{
  ImGui::PushID(id);
  const float arrow = ImGui::GetFrameHeight();
  ImGui::SetNextItemWidth(std::max(60.0f, ImGui::GetContentRegionAvail().x - arrow - ImGui::GetStyle().ItemInnerSpacing.x));
  ImGui::InputTextWithHint("##tag", "Tag", &tag);
  ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
  if (ImGui::BeginCombo("##known", nullptr, ImGuiComboFlags_NoPreview)) {
    for (const auto& known : KnownTags(app))
      if (ImGui::Selectable(known.c_str(), known == tag)) tag = known;
    ImGui::EndCombo();
  }
  ImGui::PopID();
}

}  // namespace cave
