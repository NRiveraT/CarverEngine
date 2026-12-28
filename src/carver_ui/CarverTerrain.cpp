#include "CarverEditor.h"

#include <carver/LandShape.h>
#include <carver/LandmassResize.h>
#include <live/LiveEditor.h>
#include <live/Inspector.h>
#include <im3d.h>
#include <imgui.h>
#include <algorithm>
#include <cmath>

namespace cave {
using namespace carver;
namespace {
void Distance(const char* label, float& value, float lo, float hi)
{
  ImGui::DragFloat(label, &value, .05f, lo, hi, "%.2f m", ImGuiSliderFlags_AlwaysClamp);
}

void Profile(TrailProfile& p)
{
  Distance("Tread width", p.width, .2f, 64.f);
  Distance("Left shoulder", p.left, 0, 32);
  Distance("Right shoulder", p.right, 0, 32);
  ImGui::DragFloat("Bank", &p.bankDeg, .25f, -45, 45, "%.1f deg", ImGuiSliderFlags_AlwaysClamp);
}

void Insert(Shape& s, int at, glm::vec3 local)
{
  if (!s.terrain.overrides.empty()) {
    s.terrain.overrides.resize(s.pathPoints.size());
    TrailOverride inserted;
    // Splitting a selected rim creates two pieces of the same bevel.
    if (s.terrain.kind == TerrainKind::Landmass && at > 0) {
      inserted.rim = s.terrain.overrides[at-1].rim;
      inserted.rimSegments = s.terrain.overrides[at-1].rimSegments;
    }
    s.terrain.overrides.insert(s.terrain.overrides.begin() + at, inserted);
  }
  s.pathPoints.insert(s.pathPoints.begin() + at, local);
}

float Reference(const TerrainField* land, glm::vec3 pos, uint32_t support)
{
  pos.y = 0;
  return land ? land->ReferenceHeight(pos, support) : 0;
}
} // namespace

glm::vec3 CarverEditor::PointWorld(const Shape& s, const ShapeFrame& frame, int i) const
{
  auto p = frame.ToWorld(s.pathPoints[i]);
  if (s.terrain.kind == TerrainKind::SurfacePath && s.terrain.relative && shapeSdf_) p.y += Reference(shapeSdf_->Land(), p, s.layer.support);
  return p;
}

glm::vec3 CarverEditor::PointLocal(const Shape& s, const ShapeFrame& frame, glm::vec3 p) const
{
  if (s.terrain.kind == TerrainKind::SurfacePath && s.terrain.relative && shapeSdf_) p.y -= Reference(shapeSdf_->Land(), p, s.layer.support);
  return frame.ToLocal(p);
}

namespace {
bool OnPointPlane(App& app, float y, glm::vec3& hit)
{
  glm::vec3 ro, rd;
  app.CursorRay(ro, rd);
  if (std::abs(rd.y) < .0001f) return false;
  const float t = (y - ro.y) / rd.y;
  if (t < 0 || t > (app.camera.Orthographic()?app.camera.farZ:500.f)) return false;
  hit = ro + t * rd;
  return true;
}
} // namespace

bool CarverEditor::StartPointDrag(Shape& s, int index, bool duplicate)
{
  if (pointGesture_.drag.Begin(layout_, s, index, duplicate)) return true;
  status_ = "Path point limit reached";
  pointGesture_.cancelled = true;
  return false;
}

bool CarverEditor::PickPathPoint(App& app)
{
  auto* s = SelectedShape();
  if (!s || s->pathPoints.empty() || !app.CursorInView()) return false;
  const auto hit = PickAt(app,true);
  if (hit.pick != Pick::PathPoint || hit.id != s->id) return false;
  app.clickConsumed = true;
  app.focusOwner = this;
  primitive_ = -1;
  pathPoint_ = hit.index;
  auto& g = pointGesture_;
  g.origin = PointWorld(*s, shapeView_.at(s->id).frame, pathPoint_);
  if (!OnPointPlane(app, g.origin.y, g.press)) {
    status_ = "Look down at the path or drag a W axis to extend it";
    return true;
  }
  if (StartPointDrag(*s, pathPoint_, ImGui::GetIO().KeyAlt)) g.direct = true;
  return true;
}

// Press a point of the selected tunnel and drag it at once, over the level plane it lies in.
bool CarverEditor::PickPassagePoint(App& app)
{
  const auto* p = SelectedPassage();
  if (!p || !app.CursorInView()) return false;
  const auto hit = PickAt(app,true);
  if (hit.pick != Pick::PassagePoint || hit.id != p->id) return false;
  app.clickConsumed = true;
  app.focusOwner = this;
  ClearPoint();
  passagePoint_ = hit.index;
  auto& g = pointGesture_;
  g.origin = p->points[hit.index].pos;
  if (!OnPointPlane(app, g.origin.y, g.press)) return true;
  g.passage = p->id;
  g.direct = true;
  return true;
}

void CarverEditor::UpdatePointDrag(App& app)
{
  auto& g = pointGesture_;
  if (!g.Active()) return;
  if (!ImGui::IsMouseDown(0)) { g = {}; return; }
  app.clickConsumed = true;
  if (g.cancelled) return;
  if (g.passage) {
    auto* p = SelectedPassage();
    if (!p || p->id != g.passage || passagePoint_ < 0 || passagePoint_ >= int(p->points.size())) { g.cancelled = true; return; }
    auto& at = p->points[passagePoint_].pos;
    glm::vec3 hit;
    if (app.CurrentMode() != Mode::Edit) {
      at = g.origin;
      g.cancelled = true;
    } else if (ImGui::IsMouseDragging(0, 1.f) && OnPointPlane(app, g.origin.y, hit)) {
      auto delta = hit - g.press;
      const float step = app.view.snapMove;
      if (step > 0 && app.view.snap != ImGui::GetIO().KeyCtrl) delta = glm::round(delta / step) * step;
      at = g.origin + glm::vec3(delta.x, 0, delta.z);
    }
    return;
  }
  auto* s = SelectedShape();
  if (!s || s->id != g.drag.shape || pathPoint_ < 0 || multi_ || bevelMode_ || app.gameView || viewportCovered_ ||
      app.CurrentMode() != Mode::Edit) {
    if (auto* original = layout_.FindShape(g.drag.shape)) {
      const int restored = g.drag.Restore(*original);
      if (s == original) pathPoint_ = restored;
    }
    g.cancelled = true;
    return;
  }
  glm::vec3 hit;
  if (!g.direct || !ImGui::IsMouseDragging(0, 1.f) || !OnPointPlane(app, g.origin.y, hit)) return;
  auto delta = hit - g.press;
  delta.y = 0;
  const float step = app.view.snapMove;
  if (step > 0 && app.view.snap != ImGui::GetIO().KeyCtrl) delta = glm::round(delta / step) * step;
  const auto view = shapeView_.find(s->id);
  if (view == shapeView_.end() || !view->second.valid) return;
  const auto& frame = view->second.frame;
  auto q=g.origin+delta;
  if (precisionEditor_) precisionEditor_->PrecisionSnap(app,q);
  pathPoint_ = g.drag.Move(*s, frame, PointLocal(*s, frame, q));
}

void CarverEditor::RemoveTerrainPoint(Shape& s)
{
  if (pathPoint_ < 0 || pathPoint_ >= int(s.pathPoints.size()) ||
      s.pathPoints.size() <= ((s.closedPath || s.terrain.kind == TerrainKind::Landmass) ? 3u : 2u))
    return;
  s.pathPoints.erase(s.pathPoints.begin() + pathPoint_);
  auto& overrides = s.terrain.overrides;
  if (pathPoint_ < int(overrides.size())) overrides.erase(overrides.begin() + pathPoint_);
  pathPoint_ = -1;
}

void CarverEditor::InsertTerrainPoint(App& app, Shape& s)
{
  if (s.pathPoints.size()<2 || s.pathPoints.size()>=TerrainField::maxPoints ||
      (s.IsTerrain() && !CanAddTerrainPoint(layout_,s))) return;
  auto frame = shapeView_[s.id].frame;
  glm::vec3 origin, dir;
  app.CursorRay(origin, dir);
  float t;
  const bool boundary = s.terrain.kind == TerrainKind::Landmass;
  const float reach=app.camera.Orthographic()?app.camera.farZ:500.f;
  if (boundary || !shapeSdf_ || !shapeSdf_->Raycast(origin, dir, reach, t)) {
    if (std::abs(dir.y)>.0001f) t = (frame.origin.y - origin.y) / dir.y;
    else if (app.camera.Orthographic() && !boundary) {
      // In an elevation, extend a path in the plane of the selected point.
      const int at=pathPoint_>=0 && pathPoint_<int(s.pathPoints.size()) ? pathPoint_ : int(s.pathPoints.size())-1;
      t=glm::dot(PointWorld(s,frame,at)-origin,dir);
    } else return;
    if (t < 0 || t > reach) return;
  }
  auto hit=origin+t*dir;
  if (precisionEditor_) precisionEditor_->PrecisionSnap(app,hit);
  auto q = PointLocal(s, frame, hit);
  int at = pathPoint_==0 ? 0 : int(s.pathPoints.size());
  if (boundary || s.closedPath) {
    float best = 1e30f;
    for (int i = 0; i < int(s.pathPoints.size()); ++i) {
      auto a = s.pathPoints[i], b = s.pathPoints[(i + 1) % s.pathPoints.size()];
      const glm::vec2 v(b.x - a.x, b.z - a.z), w(q.x - a.x, q.z - a.z);
      const float u = glm::clamp(glm::dot(v, w) / std::max(1e-6f, glm::dot(v, v)), 0.f, 1.f);
      const float distance = glm::length(w - u * v);
      if (distance < best) {
        best = distance;
        at = i + 1;
        if (boundary) q.y = glm::mix(a.y, b.y, u);
      }
    }
  }
  Insert(s, at, q);
  pathPoint_ = at;
}


std::vector<SplineSample> CarverEditor::SplineSamples(const Shape& shape) const
{
  std::vector<SplineSample> line;
  const int n=int(shape.pathPoints.size());
  if (n<2 || shape.pathPoints.size()>TerrainField::maxPoints) return line;
  ShapeFrame frame;
  if (!ShapeFrameOf(layout_,shape,frame)) return line;
  auto add=[&](glm::vec3 pos,float bank,int span) {
    if (!line.empty() && glm::distance(pos,line.back().p)<.0001f) return;
    auto& sample=line.emplace_back();
    sample.p=pos;
    sample.bankDeg=bank;
    sample.span=span;
  };
  const bool land=shape.terrain.kind==TerrainKind::Landmass;
  const bool closed=land || (shape.closedPath && n>2);
  // Use the same compiled spans as grading and collision. This also
  // includes trimmed corners and the resolved heights of dependent paths.
  const auto form=shape.IsTerrain() && shapeSdf_ && shapeSdf_->Land()?shapeSdf_->Land()->Find(shape.id):nullptr;
  if (form && !form->spans.empty()) {
    const auto& start=form->spans.front();
    add(start.a,start.start.bankDeg,0);
    int index=0;
    for (const auto& span:form->spans) add(span.b,span.end.bankDeg,index++);
  } else if (land) {
    for (int i=0;i<=n;++i) add(PointWorld(shape,frame,i%n),0,i%n);
  } else {
    const auto& cfg=shape.terrain;
    std::vector<glm::vec3> points;
    points.reserve(n);
    for (int i=0;i<n;++i) points.push_back(PointWorld(shape,frame,i));
    const int steps=SplineSteps(cfg,n);
    auto bank=[&](int j) {
      if (!shape.IsTerrain()) return SplineDimensions(shape,j).z;
      const auto c=SplineControl(cfg,j);
      return c.enabled ? c.profile.bankDeg : cfg.profile.bankDeg;
    };
    add(points[0],bank(0),0);
    for (int i=0;i<(closed?n:n-1);++i) {
      const float a=bank(i), b=bank((i+1)%n);
      for (int j=1;j<=steps;++j) {
        const float u=float(j)/steps;
        add(SplinePosition(points,cfg,closed,i,u,frame.rot),glm::mix(a,b,u),i);
      }
    }
  }
  for (const auto& sample:line)
    if (!glm::all(glm::lessThan(glm::abs(sample.p),glm::vec3(100000.f))) || !std::isfinite(sample.bankDeg)) return {};
  BankSpline(line);
  return line;
}

void CarverEditor::SplineSection(Shape& s)
{
  const auto line=SplineSamples(s);
  if (line.size()<2) {
    ImGui::TextWrapped("Move at least two points apart to measure the path.");
    return;
  }
  float steepest=0, at=0, curvature=0;
  for (size_t i=1;i<line.size();++i) {
    const auto delta=line[i].p-line[i-1].p;
    const float run=glm::length(glm::vec2(delta.x,delta.z));
    const float slope=glm::degrees(std::atan2(std::abs(delta.y),run));
    if (slope>steepest) {steepest=slope; at=line[i-1].dist;}
    if (i>1) {
      const auto previous=line[i-1].p-line[i-2].p;
      const float turn=std::atan2(glm::length(glm::cross(previous,delta)),glm::dot(previous,delta));
      curvature=std::max(curvature,turn/std::max(.0001f,.5f*(line[i].dist-line[i-2].dist)));
    }
  }
  ImGui::Text("Length %.2f m    Rise %+.2f m",line.back().dist,line.back().p.y-line.front().p.y);
  ImGui::Text("Steepest %.1f deg    Curvature %.3f /m",steepest,curvature);
  ImGui::SetItemTooltip("Largest direction change per metre of sampled path.");
  ImGui::DragFloat("Slope warning",&s.terrain.slopeLimit,.25f,0,90,"%.1f deg",ImGuiSliderFlags_AlwaysClamp);
  ImGui::SetItemTooltip("Warn above this slope. Zero turns the warning off.");
  if (s.terrain.slopeLimit>0 && steepest>s.terrain.slopeLimit)
    ImGui::TextColored({1.f,.58f,.18f,1.f},"Exceeds slope at %.2f m",at);
  if (s.IsTerrain() && mesher_.Busy()) ImGui::TextDisabled("Showing the previous build.");
}

void CarverEditor::SplineControlSection(Shape& s,int i)
{
  if (s.pathPoints.size()>TerrainField::maxPoints) return;
  auto& cfg=s.terrain;
  auto control=SplineControl(cfg,i);
  const bool surface=s.terrain.kind==TerrainKind::SurfacePath;
  const int n=int(s.pathPoints.size());
  auto store=[&]() {
    cfg.overrides.resize(s.pathPoints.size());
    cfg.overrides[i]=control;
  };
  if (ImGui::Checkbox("Bezier handles",&control.bezier)) {
    if (control.bezier) {
      const auto prev=s.pathPoints[i==0?(s.closedPath?n-1:0):i-1];
      const auto next=s.pathPoints[i+1==n?(s.closedPath?0:n-1):i+1];
      const auto tangent=(next-prev)/(s.closedPath || (i>0 && i+1<n)?6.f:3.f);
      control.incoming=-tangent;
      control.outgoing=tangent;
    }
    store();
  }
  ImGui::SetItemTooltip("Adjust the curve at this point. Turn off to restore the automatic tangent.");
  if (control.bezier) {
    if ((i>0 || s.closedPath) && ImGui::DragFloat3("Incoming (m)",&control.incoming.x,.02f,-512.f,512.f,
                                                  "%.3f",ImGuiSliderFlags_AlwaysClamp)) store();
    if ((i+1<n || s.closedPath) && ImGui::DragFloat3("Outgoing (m)",&control.outgoing.x,.02f,-512.f,512.f,
                                                    "%.3f",ImGuiSliderFlags_AlwaysClamp)) store();
    ImGui::TextDisabled("Use W to drag the tangent handles.");
  }
  if (ImGui::Checkbox("Override cross-section",&control.enabled)) {
    if (control.enabled) {
      control.profile=cfg.profile;
      if (!surface) {
        control.profile.width=control.height=2.f*s.pathRadius;
        control.profile.bankDeg=0;
      }
    }
    store();
  }
  if (control.enabled) {
    if (surface) Profile(control.profile);
    else {
      Distance("Width",control.profile.width,.2f,100.f);
      Distance("Height",control.height,.2f,100.f);
      ImGui::DragFloat("Roll",&control.profile.bankDeg,.25f,-180,180,"%.1f deg",ImGuiSliderFlags_AlwaysClamp);
    }
    const auto& old=cfg.overrides[i];
    if (old.height!=control.height || old.profile.width!=control.profile.width || old.profile.left!=control.profile.left ||
        old.profile.right!=control.profile.right || old.profile.bankDeg!=control.profile.bankDeg) store();
  }
  if (ImGui::SmallButton("Copy profile")) {
    copiedSection_=control;
    if (!control.enabled) {
      copiedSection_.profile=cfg.profile;
      if (!surface) copiedSection_.profile.width=copiedSection_.height=2.f*s.pathRadius;
    }
    hasSection_=true;
    copiedSurface_=surface;
  }
  ImGui::SameLine();
  ImGui::BeginDisabled(!hasSection_ || surface!=copiedSurface_);
  if (ImGui::SmallButton("Paste profile")) {
    control.enabled=true;
    control.profile=copiedSection_.profile;
    control.height=copiedSection_.height;
    store();
  }
  ImGui::EndDisabled();
}

void CarverEditor::TerrainSection(App& app, Shape& s)
{
  auto& cfg = s.terrain;
  auto& points = s.pathPoints;
  const bool land = cfg.kind == TerrainKind::Landmass;
  const auto initialPosition=s.pos,initialRotation=s.rotationDeg;
  inspect::Inspect("position", s.pos);
  inspect::Inspect("rotation (deg)", s.rotationDeg);
  if (!s.sculpt.blocks.empty() && (initialPosition!=s.pos || initialRotation!=s.rotationDeg))
    cfg.LockDomain(initialPosition,initialRotation);
  ImGui::SeparatorText(land ? "Landmass" : "Surface Path");
  if (land) {
    if (LandShapeRow(app, s)) return;  // another land now: its rows come with the next picture
    if (LandLookRow(app,s)) return;
    auto size = MeasureLandmass(s).size;
    bool changed = ImGui::DragFloat("Width (X)", &size.x, .05f, 0, 0, "%.3f m");
    ImGui::SetItemTooltip("Local outline span. Drag or click to type. The center stays fixed.");
    changed |= ImGui::DragFloat("Length (Z)", &size.z, .05f, 0, 0, "%.3f m");
    ImGui::SetItemTooltip("Local outline span before base expansion, bevels and cuts.");
    changed |= ImGui::DragFloat("Depth below origin", &size.y, .05f, TerrainField::minDepth, TerrainField::maxDepth, "%.3f m");
    ImGui::SetItemTooltip("Keeps the top reference plane fixed. Use the upper handle in Resize (Q) to keep the base fixed.");
    if (changed)
      if (const auto error = ResizeLandmass(s, size)) {
        if (precisionEditor_) precisionEditor_->status_ = error;
        else ImGui::TextWrapped("%s", error);
      }
    // Plant presets can reveal a long list. Keep the size and the preset
    // that just changed in a fixed place above it.
    LandPlants(s);
    ImGui::SeparatorText("Surface");
  }
  ImGui::Checkbox("Fine detail (half voxel)", &cfg.refine);
  ImGui::SetItemTooltip("Sample this area at half the usual spacing. This costs more memory and build time.");
  if (cfg.refine) ImGui::TextDisabled("Requested spacing  %.3f m",layout_.params.voxelSize*.5f);
  if (!mesher_.Error().empty()) ImGui::TextWrapped("%s", mesher_.Error().c_str());
  if (land) {
    Distance("Base expansion", cfg.skirt, -64, 64);
    ImGui::SetItemTooltip("Positive values widen the base. Negative values create an overhang.");
    EdgesRow("Edges");
    RockSetRows();
    ImGui::SliderFloat("Blend with other land", &cfg.join, 0, 16, cfg.join > .0005f ? "%.2f m" : "off", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic);
    ImGui::SetItemTooltip("How softly this land flows into the land it touches. The later one in the list decides.");
    // Edit displayed metres, keeping the erosion input in source units.
    auto dimension=[](const char* label,float& source,float lo,float hi,float factor) {
      float metres=source*factor;
      if (ImGui::DragFloat(label,&metres,.05f,lo*factor,hi*factor,"%.2f m",ImGuiSliderFlags_AlwaysClamp))
        source=std::clamp(metres/factor,lo,hi);
    };
    const auto scale=cfg.domainScale;
    auto& r=cfg.relief;
    const bool solved=ShapeOf(cfg)==LandShape::Solved;
    if (solved) MountainSection(app,s);
    else {
      ImGui::Checkbox("Mountain relief",&r.enabled);
      ImGui::SetItemTooltip("Raise a ridge inside this landmass. Paths and cave cuts use the same terrain.");
    }
    if (r.enabled && !solved) {
      dimension("Peak height",r.height,.1f,256.f,scale.y);
      dimension("Rock scale",r.scale,1.f,512.f,std::sqrt(scale.x*scale.z));
      ImGui::SliderFloat("Ridge direction",&r.azimuth,-180.f,180.f,"%.1f deg",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SliderFloat("Ridge width",&r.ridge,.1f,1.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SliderFloat("Fractures",&r.fracture,0.f,1.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SliderFloat("Drainage erosion",&r.erosion,0.f,1.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Cut channels along drainage routes and move loose rock downhill on steep slopes.");
      dimension("Rock layer spacing",r.strata,0,16,scale.y);
      ImGui::SetItemTooltip("Set to zero for a continuous slope. Layers finer than the voxel size may disappear.");
      ImGui::DragInt("Mountain seed",&r.seed,1.f,0,1000000,"%d",ImGuiSliderFlags_AlwaysClamp);
    }
    dimension("Surface noise",cfg.noise,0,16,scale.y);
    if (cfg.noise > 0)
      ImGui::DragFloat("Noise frequency", &cfg.frequency, .005f, .001f, 4.f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
  } else {
    const bool hasLand = shapeSdf_ && shapeSdf_->HasLandmass();
    ImGui::Checkbox("Build solid tread", &cfg.solidPath);
    ImGui::SetItemTooltip("Build a closed trail with its own underside. Turn off to reshape a landmass.");
    if (cfg.solidPath) {
      Distance("Tread depth", cfg.depth, .25f, 256);
      EdgesRow("Edges");
      if (cfg.depth < 2.f * layout_.params.voxelSize)
        ImGui::TextWrapped("For a continuous surface, use a depth of at least %.2f m.", 2.f * layout_.params.voxelSize);
    } else {
      if (!hasLand) ImGui::TextWrapped("No landmass to grade. Enable Build solid tread to create geometry here.");
      else ImGui::TextWrapped("Move the centerline above or below the land to raise or cut the trail.");
      const char* modes[] = {"Both", "Subtractive", "Additive"};
      int mode = int(cfg.grading);
      if (ImGui::Combo("Grading", &mode, modes, 3)) cfg.grading = Grading(mode);
      ImGui::SetItemTooltip("Subtractive only lowers ground. Additive only raises it.");
      inspect::Reset(cfg.grading, Grading::Both);
      Distance("Vertical reach", cfg.reach, .1f, 64);
      ImGui::SetItemTooltip(
          "Limit changes above and below the tread. Keep reach smaller than the separation between stacked trails.");
    }
    bool relative = cfg.relative;
    ImGui::BeginDisabled(!hasLand && !relative);
    if (ImGui::Checkbox("Follow land at control points", &relative)) {
      const auto frame = shapeView_[s.id].frame;
      for (size_t i = 0; i < points.size(); ++i) {
        auto q = frame.ToWorld(points[i]);
        q.y += (relative ? -1.f : 1.f) * Reference(shapeSdf_ ? shapeSdf_->Land() : nullptr, q, s.layer.support);
        points[i] = frame.ToLocal(q);
      }
      cfg.relative = relative;
    }
    ImGui::EndDisabled();
    if (cfg.relative) {
      auto& id = s.layer.support;
      const auto* current = layout_.FindShape(id);
      if (current && current->terrain.kind != TerrainKind::Landmass) current = nullptr;
      const char* label = !id ? "Highest landmass" : current ? current->name.c_str() : "Missing landmass";
      if (ImGui::BeginCombo("Follow", label)) {
        if (ImGui::Selectable("Highest landmass", !id)) id = 0;
        for (const auto& candidate : layout_.shapes) {
          if (candidate.terrain.kind != TerrainKind::Landmass) continue;
          ImGui::PushID(int(candidate.id));
          if (ImGui::Selectable(candidate.name.c_str(), id == candidate.id)) id = candidate.id;
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
      ImGui::SetItemTooltip("Use point heights as offsets from this landmass. Muting the landmass pauses the path.");
      if (id && (!current || !current->Active())) ImGui::TextWrapped("Path paused. Select an enabled landmass.");
    }
    if (points.size() >= 3) ImGui::Checkbox("Closed loop", &s.closedPath);
    if (!s.closedPath && points.size() > 2 && ImGui::Button("Even grade between ends")) {
      const auto frame = shapeView_[s.id].frame;
      std::vector<float> distance(points.size());
      const auto first = PointWorld(s, frame, 0), last = PointWorld(s, frame, int(points.size()) - 1);
      for (size_t i = 1; i < points.size(); ++i) {
        const auto delta = frame.rot * (points[i] - points[i - 1]);
        distance[i] = distance[i - 1] + glm::length(glm::vec2(delta.x, delta.z));
      }
      if (distance.back() > .01f)
        for (int i = 1; i + 1 < int(points.size()); ++i) {
          auto p = PointWorld(s, frame, i);
          p.y = glm::mix(first.y, last.y, distance[i] / distance.back());
          points[i] = PointLocal(s, frame, p);
        }
    }
    Profile(cfg.profile);
    ImGui::BeginDisabled(!hasSection_ || !copiedSurface_);
    if (ImGui::SmallButton("Use copied trail profile")) cfg.profile=copiedSection_.profile;
    ImGui::EndDisabled();
  }
  MaterialPicker(land ? "Surface material" : "Trail material", cfg.material, app.scene.materials, true);
  ImGui::SeparatorText(land ? "Boundary" : "Centerline");
  SplineSection(s);
  ImGui::TextWrapped(land ? "Drag a point or use W for axes. Alt-drag copies it. Shift-click near an edge to insert."
                          : "Drag a point or use W for axes. Alt-drag copies it. Shift-click with an end selected to extend it.");
  if (ImGui::Button("Whole shape")) pathPoint_ = -1;
  ImGui::SameLine();
  ImGui::BeginDisabled(points.size() < 2 || !CanAddTerrainPoint(layout_, s));
  if (ImGui::Button("Add point")) {
    const int n = int(points.size());
    const int at = pathPoint_ >= 0 && pathPoint_ < n ? pathPoint_ + 1 : n;
    const auto p = at < n || land || s.closedPath ? (points[at - 1] + points[at % n]) * .5f : 2.f * points.back() - points[n - 2];
    Insert(s, at, p);
    pathPoint_ = at;
  }
  ImGui::EndDisabled();
  for (int i = 0; i < int(points.size()); ++i) {
    ImGui::PushID(i);
    const auto name = "Point " + std::to_string(i + 1);
    if (ImGui::Selectable(name.c_str(), pathPoint_ == i)) {
      pathPoint_ = i;
      bevelMode_ = false;
    }
    if (pathPoint_ == i) {
      inspect::Inspect("local position", points[i]);
      if (!land) SplineControlSection(s,i);
      if (points.size() > ((land || s.closedPath) ? 3u : 2u) && ImGui::SmallButton("Remove point")) RemoveTerrainPoint(s);
    }
    ImGui::PopID();
  }
}

void CarverEditor::TerrainOutline(const Shape& s, const ShapeFrame& frame, bool selected) const
{
  const bool land = s.terrain.kind == TerrainKind::Landmass;
  const auto* compiled = shapeSdf_ && shapeSdf_->Land() ? shapeSdf_->Land()->Find(s.id) : nullptr;
  const Im3d::Color edge(.26f, .9f, .77f, selected ? 1.f : .5f), guide(1.f, .73f, .25f, .85f);
  Im3d::BeginLines();
  auto line = [&](glm::vec3 a, glm::vec3 b, Im3d::Color c) {
    for (auto p : {a, b}) Im3d::Vertex({p.x, p.y, p.z}, selected ? 2.f : 1.f, c);
  };
  const int n = int(s.pathPoints.size());
  for (int i = 0; i < n; ++i) {
    auto p = PointWorld(s, frame, i);
    if (i + 1 < n || land || s.closedPath) line(p, PointWorld(s, frame, (i + 1) % n), edge);
    if (land && selected) line(p, {p.x, frame.origin.y - s.terrain.depth, p.z}, guide);
  }
  if (selected && !land) {
    auto outlineSpan = [&](glm::vec3 a, glm::vec3 b, const TrailProfile& start, const TrailProfile& end) {
      const auto d = b - a;
      if (d.x * d.x + d.z * d.z < 1e-8f) return;
      const auto side = glm::normalize(glm::vec3(-d.z, 0, d.x));
      auto rim = [&](glm::vec3 p, const TrailProfile& profile, float sign) {
        return p + (side + glm::vec3(0, std::tan(glm::radians(profile.bankDeg)), 0)) * (sign * .5f * profile.width);
      };
      for (float sign : {-1.f, 1.f}) {
        const auto topA = rim(a, start, sign), topB = rim(b, end, sign);
        line(topA, topB, guide);
        if (s.terrain.solidPath) {
          const auto down = glm::vec3(0, s.terrain.depth, 0);
          const auto baseA = topA + side * (sign < 0 ? -start.left : start.right) - down;
          const auto baseB = topB + side * (sign < 0 ? -end.left : end.right) - down;
          line(baseA, baseB, edge);
          line(topA, baseA, edge);
          line(topB, baseB, edge);
        }
      }
    };
    if (compiled) {
      for (const auto& span : compiled->spans) outlineSpan(span.a, span.b, span.start, span.end);
    } else {
      // The placement ghost has no compiled field yet.
      for (int i = 1; i < n; ++i)
        outlineSpan(PointWorld(s, frame, i - 1), PointWorld(s, frame, i), s.terrain.profile, s.terrain.profile);
    }
  }
  Im3d::End();
}
} // namespace cave
