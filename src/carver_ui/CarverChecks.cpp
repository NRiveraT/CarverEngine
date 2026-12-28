// Carver: live checks. A background job (carver/Checks.h) runs on the SDF of
// each settled build; while a build is pending or running it waits (and a
// running check is cancelled), so it never competes with the mesher during a
// drag. The panel lists the issues (with "go to") and the readouts; the
// overlay marks each issue and draws elements the player can't reach in red.
#include "CarverEditor.h"
#include <game/Gameplay.h>

#include <carver/PassageGeometry.h>
#include <carver/WorldCheck.h>
#include <carver/Sdf.h>
#include <live/EditorUi.h>
#include <live/Inspector.h>

#include <SDL3/SDL_log.h>
#include <SDL3/SDL_timer.h>
#include <im3d.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace cave {

using namespace carver;

namespace {

Im3d::Vec3 I3(const glm::vec3& v) { return Im3d::Vec3(v.x, v.y, v.z); }

ImVec4 SeverityColor(Severity s)
{
  switch (s) {
  case Severity::Error: return ImVec4(1.0f, 0.35f, 0.3f, 1.0f);
  case Severity::Warning: return ImVec4(1.0f, 0.7f, 0.25f, 1.0f);
  default: return ImVec4(0.6f, 0.8f, 1.0f, 1.0f);
  }
}

Im3d::Color Im3dColor(const ImVec4& c, float alpha) { return Im3d::Color(c.x, c.y, c.z, alpha); }

template <class T>
void HashMix(size_t& h, const T& v)
{
  h ^= std::hash<T>{}(v) + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
}

}  // namespace

void CarverEditor::UpdateChecks(App& app)
{
  // Everything a report depends on: the applied build, the player and the settings.
  size_t key = 0;
  HashMix(key, buildCount_);
  HashMix(key, json(app.Dims()).dump());
  HashMix(key, json(app.scene.playerStart).dump());
  HashMix(key, json(checkSettings_).dump());
  key |= 1;  // never 0

  if (checkJob_ && checkJob_->result.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    CheckReport r = checkJob_->result.get();
    if (!r.cancelled) {
      checks_ = std::move(r);
      checksKey_ = checkJob_->key;
      if (checkIssue_ >= static_cast<int>(checks_.issues.size())) checkIssue_ = -1;
      int errors = 0;
      for (const CheckIssue& i : checks_.issues) errors += i.severity == Severity::Error;
      SDL_Log("Carver checks: %zu issues (%d errors), %d spaces, %.0f ms (grid %.0f, components %.0f, issues %.0f, readouts %.0f), %.2f M evaluations",
              checks_.issues.size(), errors, checks_.components, checks_.totalMs, checks_.gridMs, checks_.componentsMs,
              checks_.issuesMs, checks_.readoutsMs, checks_.evaluations / 1e6);
      for (const CheckIssue& i : checks_.issues) SDL_Log("  [%s] %s (%.1f, %.1f, %.1f)", IssueKindName(i.kind), i.text.c_str(), i.pos.x, i.pos.y, i.pos.z);
      if (goToFirstIssue_ && !checks_.issues.empty()) {
        goToFirstIssue_ = false;
        checkIssue_ = 0;
        GoToIssue(app, checks_.issues[0]);
        scrollToChecks_ = true;
      }
    }
    checkJob_.reset();
  }
  const bool settled = SDL_GetTicks() >= settleAt_ && (!mesher_.Busy() || mesher_.Previewing()) && layoutRevision_ == requestedRevision_ && mesher_.LastSdf() != nullptr;
  if (checkJob_ && (!checksOn_ || key != checkJob_->key || !settled)) checkJob_->cancel->store(true);  // stale: stop early
  if (checkJob_ || !checksOn_ || !settled || key == checksKey_) return;

  auto job = std::make_unique<CheckJob>();
  job->key = key;
  job->cancel = std::make_shared<std::atomic<bool>>(false);
  CheckInput in;
  in.layout = builtLayout_;
  in.sdf = mesher_.LastSdf();
  in.player = app.Dims();
  in.playerStart = app.scene.playerStart;
  in.settings = checkSettings_;
  job->result = std::async(std::launch::async, [in = std::move(in), cancel = job->cancel]() { return RunChecks(in, cancel.get()); });
  // During a supervised offscreen measurement, release the check grid
  // before allocating the full-size frame targets. Editing stays asynchronous.
  if (app.options.offscreenSize.x) job->result.wait();
  checkJob_ = std::move(job);
}

void CarverEditor::SelectElement(uint32_t id)
{
  if (layout_.FindChamber(id)) {
    SelectChamber(id);
  } else if (layout_.FindPassage(id)) {
    SelectShape(0);
    if (id != passage_) passageWall_ = -1;
    passage_ = id;
    chamber_ = 0;
    passagePoint_ = passageEnd_ = passageWallPoint_ = -1;
    passageSize_ = 0;
  } else if (layout_.FindShape(id)) {
    SelectShape(id);
    scrollToShape_ = true;
  }
}

void CarverEditor::GoToIssue(App& app, const CheckIssue& issue)
{
  if (!issue.elements.empty()) SelectElement(issue.elements[0]);
  if(app.camera.Orthographic()) {
    app.FrameOrtho(issue.pos-glm::vec3(3),issue.pos+glm::vec3(3));
    return;
  }
  // Look at the spot from where the camera is, backing off up to 6 m but
  // staying in open space (the cave's rock is solid from behind).
  glm::vec3 dir = issue.pos - app.camera.position;
  if (glm::length(dir) < 0.01f) dir = app.camera.Forward();
  dir = glm::normalize(dir);
  float back = 6.0f;
  if (const auto sdf = mesher_.LastSdf()) {
    float t = 0.0f;
    if (sdf->Raycast(issue.pos, -dir, back, t)) back = std::max(t - 0.4f, 1.0f);
  }
  app.camera.position = issue.pos - dir * back;
  app.camera.pitchDeg = glm::degrees(std::asin(std::clamp(dir.y, -1.0f, 1.0f)));
  app.camera.yawDeg = glm::degrees(std::atan2(-dir.x, -dir.z));
}

// The Checks tab (docked with the Output Log, like Unreal's Message Log).
void CarverEditor::ChecksPanel(App& app)
{
  if (reloaded_) { worldIssues_.clear(); worldChecked_=false; }
  if (std::exchange(scrollToChecks_, false)) {
    app.view.checksOpen = true;
    ImGui::SetNextWindowFocus();
  }
  if (!app.view.checksOpen) return;
  if (ui::BeginPanel("Checks", &app.view.checksOpen)) {
    const bool pending=mesher_.Busy() || requestedRevision_!=layoutRevision_ || !mesher_.LastSdf() ||
                       !mesher_.Error().empty() || reloaded_;
    ImGui::BeginDisabled(pending);
    if (ImGui::SmallButton("Check world")) {
      try {
        worldIssues_=CheckWorld(app.scene,layout_,mesher_.LastSdf().get(),app.Dims(),&mesher_.Chunks());
      } catch (const std::exception& e) {
        worldIssues_={{IssueKind::World,Severity::Error,e.what(),{},app.scene.playerStart}};
      }
      worldChecked_=true;
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Check the player start, paths, materials, brush order and links.");
    ImGui::SameLine();
    if (!mesher_.Error().empty()) ImGui::TextWrapped("%s",mesher_.Error().c_str());
    else if (pending) ImGui::TextDisabled("Waiting for terrain");
    else if (worldChecked_) ImGui::TextDisabled("Last check found %d issues. Run again after edits.",int(worldIssues_.size()));
    else ImGui::TextDisabled("Run after editing");
    if (!pending && !worldIssues_.empty()) {
      ImGui::BeginChild("World issues",{0,ImGui::GetTextLineHeightWithSpacing()*6});
      for (size_t i=0;i<worldIssues_.size();++i) {
        const auto& issue=worldIssues_[i];
        ImGui::PushID(int(i));
        if (ImGui::SmallButton("Focus")) GoToIssue(app,issue);
        ImGui::SameLine();
        ImGui::TextWrapped("%s  %s",issue.severity==Severity::Error?"Error":"Warning",issue.text.c_str());
        ImGui::PopID();
      }
      ImGui::EndChild();
    }
    ImGui::Separator();
    static std::vector<ActorIssue> issues;
    static double nextCheck=0;
    if (ImGui::SmallButton("Check actors") || ImGui::GetTime()>=nextCheck) {
      issues=ValidateActors(app.scene,app.actorAssets,&app.playerAsset);
      nextCheck=ImGui::GetTime()+1;
    }
    ImGui::SameLine();
    ImGui::Text("%d actor issues",int(issues.size())+int(!app.playerLoadFailure.empty()));
    if (!app.playerLoadFailure.empty()) ImGui::TextWrapped("%s",app.playerLoadFailure.c_str());
    for (const auto& issue:issues) ImGui::TextWrapped("%s",issue.Text().c_str());
    ChecksSection(app);
  }
  ImGui::End();
}

void CarverEditor::ChecksSection(App& app)
{
  ImGui::PushID("checks");
  ImGui::Checkbox("Live checks", &checksOn_);
  ImGui::SameLine();
  ImGui::Checkbox("Markers", &app.view.show.checks);
  ImGui::SetItemTooltip("Also in the viewport's Show menu");
  const bool have = checksKey_ != 0;
  if (checkJob_) ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "checking...");
  else if (!checksOn_) ImGui::TextDisabled("off");
  else if (have) ImGui::TextDisabled("%.0f ms", checks_.totalMs);
  else ImGui::TextDisabled("waiting for the build");
  if (!have) {
    ImGui::PopID();
    return;
  }
  // A report from an older build is shown faded until the new one is in.
  const bool stale = checkJob_ || mesher_.Busy() || layoutRevision_ != requestedRevision_;
  if (stale) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * 0.55f);

  int errors = 0, warnings = 0;
  for (const CheckIssue& i : checks_.issues) (i.severity == Severity::Error ? errors : warnings) += i.severity != Severity::Info;
  if (errors + warnings == 0) ImGui::TextColored(ImVec4(0.5f, 1.0f, 0.5f, 1.0f), "No issues");
  else ImGui::Text("%d errors, %d warnings", errors, warnings);
  ImGui::TextDisabled("%d space%s, %.0f m3 open, %d opening%s; passages %.0f m, %.0f s walk", checks_.components,
                      checks_.components == 1 ? "" : "s", checks_.volume, checks_.openings, checks_.openings == 1 ? "" : "s",
                      checks_.totalLength, checks_.totalWalkSeconds);

  for (int i = 0; i < static_cast<int>(checks_.issues.size()); ++i) {
    const CheckIssue& issue = checks_.issues[i];
    ImGui::PushID(i);
    if (ImGui::SmallButton("Go to")) {
      checkIssue_ = i;
      GoToIssue(app, issue);
    }
    ImGui::SameLine();
    ImGui::TextColored(SeverityColor(issue.severity), i == checkIssue_ ? "> %s" : "%s", IssueKindName(issue.kind));
    ImGui::Indent();
    ImGui::TextWrapped("%s", issue.text.c_str());
    ImGui::Unindent();
    ImGui::PopID();
  }

  const PlayerDims pl = app.Dims();
  if (ImGui::TreeNode("Passages")) {
    ImGui::TextDisabled("Player: %.2f m wide, %.2f m tall (%.2f crouched), climbs %.0f deg, walks %.1f m/s", 2.0f * pl.radius, pl.height, pl.crouchHeight,
                        pl.maxSlopeDeg, pl.walkSpeed);
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit;
    if (ImGui::BeginTable("passages", 7, flags)) {
      for (const char* h : {"passage", "length", "walk", "min width", "min height", "steepest", "view"}) ImGui::TableSetupColumn(h);
      ImGui::TableHeadersRow();
      const ImVec4 bad(1.0f, 0.4f, 0.35f, 1.0f), ok = ImGui::GetStyleColorVec4(ImGuiCol_Text);
      for (const PassageReadout& pr : checks_.passages) {
        const Passage* p = layout_.FindPassage(pr.id);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (ImGui::Selectable(p ? p->name.c_str() : "?", pr.id == passage_, ImGuiSelectableFlags_SpanAllColumns)) SelectElement(pr.id);
        ImGui::TableNextColumn();
        ImGui::Text("%.1f m", pr.length);
        ImGui::TableNextColumn();
        ImGui::Text("%.1f s", pr.walkSeconds);
        ImGui::TableNextColumn();
        ImGui::TextColored(pr.minWidth < 2.0f * pl.radius + checkSettings_.clearance ? bad : ok, "%.2f m", pr.minWidth);
        ImGui::TableNextColumn();
        const float cl = checkSettings_.clearance;
        ImGui::TextColored(pr.minHeight < pl.crouchHeight + cl ? bad : pr.minHeight < pl.height + cl ? ui::kWarning : ok, "%.2f m", pr.minHeight);
        if (pr.minHeight >= pl.crouchHeight + cl && pr.minHeight < pl.height + cl) ImGui::SetItemTooltip("Crouch only");
        ImGui::TableNextColumn();
        ImGui::TextColored(pr.maxSlopeDeg > pl.maxSlopeDeg ? bad : ok, "%.0f deg", pr.maxSlopeDeg);
        ImGui::TableNextColumn();
        if (pr.minSight < 0.0f) ImGui::TextDisabled("clear");
        else ImGui::Text("%.1f m", pr.minSight);
      }
      ImGui::EndTable();
    }
    ImGui::TextDisabled("view: the shortest clear look along it before a bend (drawn for the selected passage)");
    ImGui::TreePop();
  }
  if (ImGui::TreeNode("Chambers")) {
    if (ImGui::BeginTable("chambers", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
      for (const char* h : {"chamber", "floor", "height", "reachable"}) ImGui::TableSetupColumn(h);
      ImGui::TableHeadersRow();
      for (const ChamberReadout& cr : checks_.chambers) {
        const Chamber* c = layout_.FindChamber(cr.id);
        bool reachable = false;
        for (const auto& [id, ok] : checks_.reachable)
          if (id == cr.id) reachable = ok;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (ImGui::Selectable(c ? c->name.c_str() : "?", cr.id == chamber_, ImGuiSelectableFlags_SpanAllColumns)) SelectElement(cr.id);
        ImGui::TableNextColumn();
        ImGui::Text("%.0f m2", cr.floorArea);
        ImGui::TableNextColumn();
        ImGui::Text("%.1f m", cr.height);
        ImGui::TableNextColumn();
        if (reachable) ImGui::TextDisabled("yes");
        else ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.35f, 1.0f), "no");
      }
      ImGui::EndTable();
    }
    ImGui::TreePop();
  }
  if (ImGui::TreeNode("Check settings")) {
    ui::ResetColumn resets;
    inspect::Members(checkSettings_);
    ImGui::TextDisabled("Last run: grid %.0f, spaces %.0f, issues %.0f, readouts %.0f ms; %.2f M evaluations", checks_.gridMs,
                        checks_.componentsMs, checks_.issuesMs, checks_.readoutsMs, checks_.evaluations / 1e6);
    ImGui::TreePop();
  }
  if (stale) ImGui::PopStyleVar();
  ImGui::PopID();
}

void CarverEditor::ChecksOverlay(App& app)
{
  if (!app.view.show.checks || checksKey_ == 0) return;
  const bool stale = checkJob_ != nullptr || mesher_.Busy() || layoutRevision_ != requestedRevision_;
  const float alpha = stale ? 0.4f : 1.0f;

  // Elements the player can't reach: outlined in red.
  const Im3d::Color red(1.0f, 0.3f, 0.25f, alpha);
  for (const auto& [id, ok] : checks_.reachable) {
    if (ok) continue;
    Im3d::PushSize(Px(4.0f));
    Im3d::PushColor(red);
    if (const Chamber* c = layout_.FindChamber(id)) {
      Im3d::BeginLineLoop();
      for (const glm::vec2& f : ChamberOutline(*c)) Im3d::Vertex(I3(FootprintToWorld(*c, f) + c->up * 0.1f));
      Im3d::End();
    } else if (const Passage* p = layout_.FindPassage(id)) {
      Im3d::BeginLineStrip();
      for (const CenterlineSample& s : PathOf(*p).line) Im3d::Vertex(I3(s.p + s.n * 0.1f));
      Im3d::End();
    }
    Im3d::PopColor();
    Im3d::PopSize();
  }

  // A marker per issue: a ring and a vertical tick, larger when highlighted.
  for (int i = 0; i < static_cast<int>(checks_.issues.size()); ++i) {
    const CheckIssue& issue = checks_.issues[i];
    const bool hl = i == checkIssue_;
    const Im3d::Color c = Im3dColor(SeverityColor(issue.severity), alpha);
    Im3d::PushSize(Px(hl ? 4.0f : 2.5f));
    Im3d::PushColor(c);
    Im3d::DrawCircle(I3(issue.pos), Im3d::Vec3(0, 1, 0), hl ? 0.6f : 0.35f, 24);
    Im3d::DrawLine(I3(issue.pos - glm::vec3(0, 0.5f, 0)), I3(issue.pos + glm::vec3(0, 0.5f, 0)), Px(hl ? 4.0f : 2.5f), c);
    Im3d::PopColor();
    Im3d::PopSize();
    Im3d::BeginPoints();
    Im3d::Vertex(I3(issue.pos), Px(hl ? 14.0f : 9.0f), c);
    Im3d::End();
  }

  // The selected passage's readouts: its shortest view, narrowest and lowest points.
  for (const PassageReadout& pr : checks_.passages) {
    if (pr.id != passage_) continue;
    if (pr.minSight >= 0.0f) Im3d::DrawLine(I3(pr.sightFrom), I3(pr.sightTo), Px(2.5f), Im3d::Color(1.0f, 1.0f, 0.4f, alpha));
    Im3d::BeginPoints();
    Im3d::Vertex(I3(pr.minWidthAt), Px(10.0f), Im3d::Color(1.0f, 0.5f, 1.0f, alpha));
    Im3d::Vertex(I3(pr.minHeightAt), Px(10.0f), Im3d::Color(0.5f, 1.0f, 1.0f, alpha));
    Im3d::End();
  }
}

}  // namespace cave
