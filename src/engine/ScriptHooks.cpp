// Dear ImGui tells its test hooks about every button and field it draws. While a script runs (App::Run switches the
// hooks on), they keep the labels and places, so that a script can say "click #Block" instead of a pixel.
#include "InputScript.h"

#include <imgui.h>
#include <imgui_internal.h>

void ImGuiTestEngineHook_ItemAdd(ImGuiContext*, ImGuiID, const ImRect&, const ImGuiLastItemData*) {}

void ImGuiTestEngineHook_ItemInfo(ImGuiContext* context, ImGuiID id, const char* label, ImGuiItemStatusFlags)
{
  const auto& item = context->LastItemData;
  if (!label || !*label || item.ID != id || !context->CurrentWindow) return;
  cave::ScriptItems::now.push_back({context->CurrentWindow->Name, label, {item.Rect.Min.x, item.Rect.Min.y, item.Rect.Max.x, item.Rect.Max.y}});
}

void cave::ScriptItems::Note(const char* label)
{
  const auto* context = ImGui::GetCurrentContext();
  if (!context || !context->TestEngineHookItems || !context->CurrentWindow) return;
  const auto& item = context->LastItemData;
  now.push_back({context->CurrentWindow->Name, label, {item.Rect.Min.x, item.Rect.Min.y, item.Rect.Max.x, item.Rect.Max.y}});
}

void ImGuiTestEngineHook_Log(ImGuiContext*, const char*, ...) {}
const char* ImGuiTestEngine_FindItemDebugLabel(ImGuiContext*, ImGuiID) { return nullptr; }
