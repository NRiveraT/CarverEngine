// Text-only inspection for Carver entries outside the editing selection.
// Keep references const. Normal property editors normalize values, create
// missing handles and offer operations that do not belong in this panel.
namespace carver_readout {
using namespace carver;

static void Field(const char* label,const std::string& value)
{
  ImGui::TableNextRow();
  ImGui::TableNextColumn();
  ImGui::PushStyleColor(ImGuiCol_Text,ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  ImGui::TextWrapped("%s",label);
  ImGui::PopStyleColor();
  ImGui::TableNextColumn();
  ImGui::TextWrapped("%s",value.c_str());
}

static void Fields(const char* id,auto draw)
{
  if (!ImGui::BeginTable(id,2,ImGuiTableFlags_NoSavedSettings|ImGuiTableFlags_NoPadOuterX)) return;
  ImGui::TableSetupColumn("Property",ImGuiTableColumnFlags_WidthFixed,
                          std::min(ImGui::GetFontSize()*8.f,ImGui::GetContentRegionAvail().x*.4f));
  ImGui::TableSetupColumn("Value",ImGuiTableColumnFlags_WidthStretch);
  draw();
  ImGui::EndTable();
}

using inspect::ValueText;
static std::string Metres(float x) {return ValueText(x)+" m";}

static void Dimensions(const Primitive& p)
{
  using K=PrimitiveKind;
  Field("Local XYZ (m)",ValueText(p.pos));
  Field("Rotation (deg)",ValueText(p.rotationDeg));
  switch (p.kind) {
  case K::Box: Field("Half extents (m)",ValueText(p.size)); break;
  case K::Ellipsoid: Field("Radii (m)",ValueText(p.size)); break;
  case K::Sphere: Field("Radius",Metres(p.size.x)); break;
  case K::Torus:
    Field("Ring radius",Metres(p.size.x));
    Field("Tube radius",Metres(p.size.y));
    break;
  case K::Capsule:
    Field("Radius",Metres(p.size.x));
    Field("Half segment",Metres(p.size.y));
    break;
  case K::Cone:
    Field("Base radius",Metres(p.size.x));
    Field("Top radius",Metres(p.size.z));
    Field("Half height",Metres(p.size.y));
    break;
  case K::Cylinder:
    Field("Radius",Metres(p.size.x));
    Field("Half height",Metres(p.size.y));
    break;
  }
  if (p.kind==K::Box || p.kind==K::Cylinder) Field("Rounding",Metres(p.rounding));
  Field("Stretch",ValueText(p.stretch));
  for (size_t i=0;i<p.bevels.width.size();++i) if (p.bevels.width[i]>0)
    Field(("Bevel "+std::to_string(i)).c_str(),Metres(p.bevels.width[i])+" / "+
          std::to_string(p.bevels.segments[i])+" segments");
}

static void Profile(const TrailProfile& p)
{
  Field("Width",Metres(p.width));
  Field("Left / right",Metres(p.left)+" / "+Metres(p.right));
  Field("Bank",ValueText(p.bankDeg)+" deg");
}

static void ShapeFields(const Shape& s,float voxel,bool canPreview,bool& outline,int& part)
{
  const auto& t=s.terrain;
  const bool land=t.kind==TerrainKind::Landmass;
  Fields("shape",[&] {
    if (land) {
      const int shape=ChoiceOf(s);
      Field("Shape",shape<0 ? "Own lines" : LandChoices()[size_t(shape)].name);
      if (CanUseLandLook(s)) Field("Look",LandLookName(s,voxel));
      Field("Plants",t.plants.preset.empty() ? "Inherited" : t.plants.preset);
    }
    if (s.IsTerrain()) Field("Material",t.material.empty()?"Inherited":t.material);
    else if (s.IsSmooth()) Field("Samples",std::to_string(s.primitives.size()));
    else {
      Field("Operation",ValueText(s.mode));
      Field("Geometry",LevelItems::ShapeParts(s));
      if (s.mode==ShapeMode::Carve) Field("Floor cut",ValueText(s.floorCut));
    }
    Field(s.attach.kind==AttachKind::None?"Position (m)":"Offset (m)",ValueText(s.pos));
    Field("Rotation (deg)",ValueText(s.rotationDeg));
    Field(s.exact && s.IsTerrain() ? "Edges" : "Blend",Metres(s.blend));
    if (s.terrain.set.On()) Field("Rock set",ValueText(s.terrain.set.pattern));
    if (land) {
      const auto size=MeasureLandmass(s).size;
      Field("Width (local X)",Metres(size.x));
      Field("Length (local Z)",Metres(size.z));
    }
    if (land || t.solidPath) Field("Depth",Metres(t.depth));
    if (land) {
      Field("Skirt",Metres(t.skirt));
      Field("Noise",Metres(t.noise));
      Field("Frequency",ValueText(t.frequency)+" / m");
    } else if (s.IsTerrain()) {
      Profile(t.profile);
      Field("Grading",t.solidPath?"Solid path":ValueText(t.grading));
      Field("Reach",Metres(t.reach));
      Field("Relative",ValueText(t.relative));
      Field("Slope limit",ValueText(t.slopeLimit)+" deg");
    } else if (!s.pathPoints.empty()) Field("Radius",Metres(s.pathRadius));
    if (s.IsTerrain()) Field("Refinement",ValueText(t.refine));
    Field("Layer",std::string(s.Active()?"Active":"Muted")+" / "+ValueText(s.layer.strength*100.f)+"% strength");
    if (s.layer.support) Field("Support","#"+std::to_string(s.layer.support));
    if (s.attach.kind!=AttachKind::None)
      Field("Attached to",ValueText(s.attach.kind)+" #"+std::to_string(s.attach.id));
  });
  if (land && t.relief.enabled && ImGui::TreeNode("Mountain relief")) {
    const auto& r=t.relief;
    Fields("relief",[&] {
      Field("Height",Metres(r.height));
      Field("Scale",Metres(r.scale));
      Field("Azimuth",ValueText(r.azimuth));
      Field("Ridge",ValueText(r.ridge));
      Field("Fracture",ValueText(r.fracture));
      Field("Erosion",ValueText(r.erosion));
      Field("Strata",ValueText(r.strata));
      Field("Seed",ValueText(r.seed));
    });
    ImGui::TreePop();
  }
  if (!s.pathPoints.empty() && ImGui::TreeNode("points","%s points (%zu)  /  %s",
      land?"Outline":"Path",s.pathPoints.size(),land || s.closedPath?"Closed":"Open")) {
    ImGui::TextDisabled("Local X, Y, Z in metres");
    for (size_t i=0;i<s.pathPoints.size();++i) {
      ImGui::PushID(int(i));
      const auto xyz=ValueText(s.pathPoints[i]);
      if (i>=t.overrides.size()) ImGui::BulletText("%zu    %s",i+1,xyz.c_str());
      else if (ImGui::TreeNode("point","%zu    %s",i+1,xyz.c_str())) {
        const auto& o=t.overrides[i];
        Fields("settings",[&] {
          Field("Corner",Metres(o.corner)+" / "+std::to_string(o.cornerSegments)+" segments");
          if (land) Field("Rim",Metres(o.rim)+" / "+std::to_string(o.rimSegments)+" segments");
          if (o.enabled && !land) Profile(o.profile);
          if (o.bezier) {
            Field("Incoming (m)",ValueText(o.incoming));
            Field("Outgoing (m)",ValueText(o.outgoing));
          }
        });
        ImGui::TreePop();
      }
      ImGui::PopID();
    }
    ImGui::TreePop();
  }
  if (!s.primitives.empty()) {
    ImGui::SeparatorText(s.IsSmooth()?"Smooth samples":"Primitives");
    for (size_t i=0;i<s.primitives.size();++i) {
      const auto& p=s.primitives[i];
      ImGui::PushID(int(i));
      if (canPreview && !s.IsSmooth() && s.pathPoints.empty() && s.primitives.size()>1) {
        const bool solo=part==int(i);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(ImGui::GetStyle().FramePadding.x,0));
        const bool toggle=ImGui::Button(solo?"All":"Solo",{ImGui::CalcTextSize("Solo").x+12.f,0});
        ImGui::PopStyleVar();
        ImGui::SetItemTooltip(solo?"Show the whole brush.":"Outline only this primitive. Press F to frame it.");
        ImGui::SameLine();
        if (toggle) {
          outline=true;
          part=solo?-1:int(i);
          if (!solo) ImGui::SetNextItemOpen(true);
        }
      }
      if (ImGui::TreeNodeEx("part",i==0?ImGuiTreeNodeFlags_DefaultOpen:0,"%zu    %s    /    %s",
                             i+1,ValueText(p.kind).c_str(),s.IsSmooth()?"Smooth":i?ValueText(p.op).c_str():"Base")) {
        Fields("dimensions",[&] {
          if (i && !s.IsSmooth()) Field("Smooth blend",Metres(p.smooth));
          Dimensions(p);
        });
        ImGui::TreePop();
      }
      ImGui::PopID();
    }
  }
}

static void Sculpt(const SculptLayer& sculpt)
{
  if (sculpt.blocks.empty() && sculpt.lifts.empty()) return;
  ImGui::SeparatorText("Local sculpt");
  Fields("sculpt",[&] {
    Field("Enabled",ValueText(sculpt.enabled));
    Field("Spacing",Metres(sculpt.spacing));
    Field("Blocks",std::to_string(sculpt.blocks.size()));
    Field("Lifts",std::to_string(sculpt.lifts.size()));
  });
}
} // namespace carver_readout

void LiveEditor::CarverInspectionPanel(App& app)
{
  using namespace carver_readout;
  const auto& layout=carver_.layout_;
  const auto k=inspecting_;
  ImGui::PushID(int(k.kind));
  ImGui::PushID(int(k.id));
  auto header=[&](const auto& item,const char* type) {
    ImGui::TextColored({.49f,.81f,.75f,1.f},"%s    ID %u",type,k.id);
    ImGui::SetItemTooltip("Stable object ID. Numbered Outliner rows show brush order.");
    ImGui::SameLine();
    ImGui::TextDisabled(ICON_LC_LOCK "  Read-only");
    ImGui::TextWrapped("%s",item.name.c_str());
    ImGui::TextDisabled("%s",InspectionReason(app,k));
    if (ImGui::SmallButton(ICON_LC_FOCUS "  Focus  F")) FocusSelection(app);
    ImGui::SetItemTooltip("Frame this item in the viewport.");
    ImGui::SameLine();
    ImGui::BeginDisabled(app.EditorRockHidden());
    if (ImGui::Checkbox("Outline",&inspectionOutline_)) inspectionPart_=-1;
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Preview only this item's outline. Editing guides stay unchanged.");
    if (ImGui::GetContentRegionAvail().x>ImGui::CalcTextSize("Copy JSON").x+24.f) ImGui::SameLine();
    if (ImGui::SmallButton("Copy JSON")) ImGui::SetClipboardText(json(item).dump(2).c_str());
    ImGui::SetItemTooltip("Copy this object's full saved fields to the clipboard.");
    ImGui::Separator();
  };
  if (k.kind==Kind::Shape) {
    if (const auto* s=layout.FindShape(k.id)) {
      header(*s,LevelItems::ShapeType(*s));
      ShapeFields(*s,layout.params.voxelSize,!app.EditorRockHidden(),inspectionOutline_,inspectionPart_);
      Sculpt(s->sculpt);
    }
  } else if (k.kind==Kind::Chamber) {
    if (const auto* c=layout.FindChamber(k.id)) {
      header(*c,"Chamber");
      Fields("room",[&] {
        Field("Position (m)",ValueText(c->pos));
        Field("Up",ValueText(c->up));
        Field("Yaw",ValueText(c->yawDeg)+" deg");
        Field("Radius",Metres(c->radius));
        Field("Height",Metres(c->height));
        Field("Dome start",c->autoDomeStart?"Auto":Metres(c->domeStart));
        Field("Footprint",std::to_string(c->footprint.size())+" points");
        Field("Walls",std::to_string(c->wallPaths.size())+" profiles");
        Field("Shell",ValueText(c->shell.mode));
      });
      Sculpt(c->sculpt);
    }
  } else if (k.kind==Kind::Passage) {
    if (const auto* p=layout.FindPassage(k.id)) {
      header(*p,"Passage");
      Fields("passage",[&] {
        Field("From",ValueText(p->fromAttach.kind)+" #"+std::to_string(p->fromAttach.id));
        Field("To",ValueText(p->toAttach.kind)+" #"+std::to_string(p->toAttach.id));
        Field("Width",Metres(p->width));
        Field("Height",Metres(p->height));
        Field("Points",std::to_string(p->points.size()));
        Field("Walls",std::to_string(p->wallPaths.size())+" profiles");
        Field("Shell",ValueText(p->shell.mode));
      });
      Sculpt(p->sculpt);
    }
  }
  ImGui::PopID();
  ImGui::PopID();
}
