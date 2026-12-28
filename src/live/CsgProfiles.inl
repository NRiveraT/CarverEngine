// Included by LiveEditor.cpp in namespace cave. A new outline stays local
// until closed. Drag edits only publish candidate solids that can be built.
struct ProfileDraft {
  ImGuiID id = 0;
  int frame = 0;
  std::vector<glm::vec2> points;
  bool Drawing() const { return id && ImGui::GetFrameCount() - frame <= 1; }
};
static ProfileDraft& OutlineDraft()
{
  static ProfileDraft draft;
  return draft;
}
bool LiveEditor::DrawingOutline() const { return OutlineDraft().Drawing(); }
void LiveEditor::DropOutline() { OutlineDraft() = {}; }

static bool EditProfileGrid(const char* name, std::vector<glm::vec2>& points, bool path, bool radial)
{
  using Point = glm::vec2;
  auto& draft = OutlineDraft();
  ImGui::PushID(name);
  const auto id = ImGui::GetID("draw");
  int frame = ImGui::GetFrameCount();
  bool drawing = draft.id == id && draft.Drawing();
  const size_t limit = path ? BrushProfile::maxPath : BrushProfile::maxPoints;
  const size_t minimum = path ? 2 : 3;
  bool edited = false;
  ImGui::TextDisabled("%s",name);
  ImGui::SameLine();
  if (!drawing && ImGui::SmallButton("Draw new")) {
    draft = {id,frame,{}};
    drawing = true;
  }
  if (drawing) {
    draft.frame = frame;
    ImGui::BeginDisabled(draft.points.size() < minimum);
    if (ImGui::SmallButton(path ? "Finish path" : "Close outline")) {
      points = draft.points;
      edited = true;
      draft = {};
      drawing = false;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::SmallButton("Cancel")) {
      draft = {};
      drawing = false;
    }
  }
  auto& data = drawing ? draft.points : points;
  const float side = std::clamp(ImGui::GetContentRegionAvail().x,48.f,240.f);
  ImGui::InvisibleButton("##grid",{side,side},ImGuiButtonFlags_MouseButtonLeft|ImGuiButtonFlags_MouseButtonRight);
  auto* draw=ImGui::GetWindowDrawList();
  const auto start=ImGui::GetItemRectMin();
  auto pixel=[&](Point q) {
    return ImVec2(start.x + 7 + (q.x+.5f)*(side-14), start.y + 7 + (.5f-q.y)*(side-14));
  };
  const auto mouse=ImGui::GetMousePos();
  const Point cursor{std::clamp((mouse.x-start.x-7)/(side-14)-.5f,radial?0.f:-.5f,.5f),
                     std::clamp(.5f-(mouse.y-start.y-7)/(side-14),-.5f,.5f)};
  const bool hovered = ImGui::IsItemHovered();
  int nearest = -1;
  float distance = 8;
  for (int i=0; i<int(data.size()); ++i) {
    auto q = pixel(data[i]);
    float d = std::hypot(mouse.x-q.x,mouse.y-q.y);
    if (d < distance) { distance = d; nearest = i; }
  }
  const auto drag = ImGui::GetID("point");
  auto* storage = ImGui::GetStateStorage();
  if (hovered && ImGui::IsMouseClicked(0)) {
    storage->SetInt(drag,-1);
    if (drawing) {
      if (data.size() < limit) data.push_back(cursor);
    } else if (nearest >= 0) {
      storage->SetInt(drag,nearest);
    } else if (ImGui::IsMouseDoubleClicked(0) && data.size()>=2 && data.size() < limit) {
      // Insert on the closest edge, retaining the user's point order.
      float best = 1e10f;
      size_t edge = 0;
      for (size_t i=0; i+(path ? 1 : 0)<data.size(); ++i) {
        Point v = data[(i+1)%data.size()]-data[i];
        float u = std::clamp(glm::dot(cursor-data[i],v)/std::max(glm::dot(v,v),1e-12f),0.f,1.f);
        float d = glm::distance(cursor,data[i]+u*v);
        if (d<best) { best=d; edge=i; }
      }
      data.insert(data.begin()+edge+1,cursor);
      edited=true;
    }
  }
  if (hovered && ImGui::IsMouseClicked(1)) {
    if (drawing && !data.empty()) data.pop_back();
    else if (!drawing && nearest >= 0 && data.size()>minimum) {
      data.erase(data.begin()+nearest);
      edited = true;
    }
  }
  int selected=storage->GetInt(drag,-1);
  if (!drawing && ImGui::IsItemActive() && ImGui::IsMouseDragging(0) &&
      selected >= 0 && selected < int(data.size()) && data[selected] != cursor) {
    data[selected] = cursor;
    edited = true;
  }
  draw->AddRectFilled(start,ImGui::GetItemRectMax(),ImGui::GetColorU32(ImGuiCol_FrameBg),5);
  for (int i=0;i<=8;++i) {
    const float v = float(i)/8-.5f;
    const auto color = ImGui::GetColorU32(i==4 ? ImGuiCol_TextDisabled : ImGuiCol_Border);
    if (!radial || v>=0) draw->AddLine(pixel({v,-.5f}),pixel({v,.5f}),color);
    draw->AddLine(pixel({radial?0.f:-.5f,v}),pixel({.5f,v}),color);
  }
  const auto edgeColor=ImGui::GetColorU32(ImGuiCol_CheckMark);
  for (size_t i=0;i<data.size();++i) {
    if (i) draw->AddLine(pixel(data[i-1]),pixel(data[i]),edgeColor,2);
    draw->AddCircleFilled(pixel(data[i]),int(i)==nearest && hovered ? 5.f:3.f,ImGui::GetColorU32(ImGuiCol_Text));
  }
  if (!drawing && !path && !data.empty()) draw->AddLine(pixel(data.back()),pixel(data.front()),edgeColor,2);
  if (drawing && hovered && !data.empty()) draw->AddLine(pixel(data.back()),pixel(cursor),edgeColor);
  ImGui::SetItemTooltip("%s",drawing ? "Click to add a point. Right-click to undo." :
                      "Drag points. Double-click an edge to insert. Right-click a point to remove.");
  ImGui::PopID();
  return edited;
}

static bool CsgProfiles(Object& object, std::string& status)
{
  if (object.shape != PrimitiveShape::Box) return false;
  ImGui::PushID(int(object.id));
  auto next = object.profile;
  static constexpr const char* items[] = {"Box", "Extrude", "Wedge", "Roof", "Sweep", "Revolve"};
  int kind = int(next.kind);
  bool changed = ImGui::Combo("CSG profile",&kind,items,IM_ARRAYSIZE(items));
  if (changed) next = BrushProfile::Preset(ProfileKind(kind));
  const bool sweep = next.kind == ProfileKind::Sweep;
  const bool radial = next.kind == ProfileKind::Revolve;
  const bool plan = next.kind == ProfileKind::Extrude;
  if (next.kind != ProfileKind::Primitive) {
    ImGui::TextWrapped("Use Transform scale to set the overall dimensions.");
    changed |= EditProfileGrid(radial ? "Radius / height" : plan ? "Top outline" : "Front outline",next.points,false,radial);
    if (sweep) {
      changed |= EditProfileGrid("Top path",next.path,true,false);
      changed |= ImGui::SliderFloat("Sweep width",&next.sweepWidth,.01f,.9f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Fraction of the shorter horizontal dimension.");
    }
    if (radial) {
      changed |= ImGui::SliderInt("Segments",&next.segments,3,64,"%d",ImGuiSliderFlags_AlwaysClamp);
      changed |= ImGui::SliderFloat("Revolution",&next.degrees,1,360,"%.1f deg",ImGuiSliderFlags_AlwaysClamp);
    }
    changed |= ImGui::DragFloat("Inset",&next.inset,.005f,0,1000,"%.3f m",ImGuiSliderFlags_AlwaysClamp);
    changed |= ImGui::DragFloat("Hollow wall",&next.wall,.005f,0,1000,"%.3f m",ImGuiSliderFlags_AlwaysClamp);
    ImGui::SetItemTooltip("Set wall thickness. Zero makes a solid.");
    if (!sweep && !radial && next.wall>0)
      changed |= ImGui::Checkbox("Close shell ends",&next.shell);
    changed |= ImGui::Checkbox("Clip top",&next.clip);
    if (next.clip) {
      changed |= ImGui::SliderFloat("Angle",&next.clipAngle,-85,85,"%.1f deg",ImGuiSliderFlags_AlwaysClamp);
      changed |= ImGui::SliderFloat("Clip height",&next.clipHeight,-.49f,.5f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Fraction of the brush height above or below its center.");
    }
    changed |= ImGui::Checkbox("Mirror X",&next.mirrored);
    if (object.bevels != Bevels{}) ImGui::TextWrapped("Box bevels return when you switch back to Box.");
  }
  ImGui::PopID();
  if (!changed || next == object.profile) return false;
  std::string reason;
  if (next.kind != ProfileKind::Primitive && !BuildProfile(next,glm::abs(object.transform.scale),reason)) {
    status = reason;
    return false;
  }
  object.profile = std::move(next);
  status.clear();
  return true;
}
