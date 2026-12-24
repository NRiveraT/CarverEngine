// The two questions about unsaved work: before something would drop it, and
// when a session that was cut short left some behind. What they mean is decided
// in App (engine/Documents.h, engine/Recovery.h); this only draws them.
#include "LiveEditor.h"
#include <live/EditorUi.h>

#include <cctype>

namespace cave {
namespace {

// A modal that is open exactly while `wanted`, whoever answered it.
bool Question(const char* title, bool wanted, const std::function<void()>& content)
{
  if (wanted && !ImGui::IsPopupOpen(title)) ImGui::OpenPopup(title);
  const ImVec2 middle = ImGui::GetMainViewport()->GetCenter();
  ImGui::SetNextWindowPos(middle, ImGuiCond_Appearing, {0.5f, 0.5f});
  if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) return wanted;
  if (ImGui::IsWindowAppearing()) ImGui::SetNavCursorVisible(true);  // Enter takes the first button, visibly
  if (wanted) {
    content();
  } else {
    ImGui::CloseCurrentPopup();
    ImGui::SetNavCursorVisible(false);  // or it would mark whatever window gets the focus back
  }
  ImGui::EndPopup();
  return wanted;
}

void Names(const std::vector<std::string>& names)
{
  ImGui::Spacing();
  for (const std::string& name : names) ImGui::BulletText("%s", name.c_str());
  ImGui::Spacing();
}

}  // namespace

// True while one of them is up: no other dialog may open then.
bool LiveEditor::WorkDialogs(App& app)
{
  const bool leaving = Question("Unsaved changes", app.leave.Waiting(), [&] {
    using Reply = LeaveQuestion::Reply;
    const Leaving& what = app.leave.What();
    std::string without = what.verb + " without saving";
    without.front() = static_cast<char>(std::toupper(without.front()));
    ImGui::Text("Save changes before %s?", what.before.c_str());
    Names(app.leave.Unsaved());
    if (!app.leave.Failures().empty()) {
      ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28.0f);
      for (const std::string& failure : app.leave.Failures()) ImGui::TextColored(ui::kError, "Not saved: %s", failure.c_str());
      ImGui::PopTextWrapPos();
      ImGui::Spacing();
    }
    if (ImGui::Button(("Save and " + what.verb).c_str())) app.leave.Answer(Reply::Save);
    ImGui::SetItemDefaultFocus();
    ImGui::SameLine();
    if (ImGui::Button(without.c_str())) app.leave.Answer(Reply::Drop);
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) app.leave.Answer(Reply::Cancel);
  });
  const bool restoring = Question("Restore unsaved work?", !leaving && app.lostWork, [&] {
    ImGui::Text("Carver ended before this was saved (%s):", app.lostWork->When().c_str());
    Names(app.lostWork->Titles());
    ImGui::TextUnformatted("Restored work is unsaved until you save it.");
    ImGui::Spacing();
    if (ImGui::Button("Restore")) app.AnswerLostWork(true);
    ImGui::SetItemDefaultFocus();
    ImGui::SameLine();
    if (ImGui::Button("Discard")) app.AnswerLostWork(false);
  });
  return leaving || restoring;
}

}  // namespace cave
