// One selection model for procedural shapes and Manifold operands. Nothing
// stores a pointer into the scene or a generated mesh beyond the current frame.
namespace {
enum class Feature { Edge, Corner, Rim, Bend, Cut };
struct BevelHandle {
  Feature type;
  int index;
  glm::vec3 a, b;
  float width, limit;
  Object* owner = nullptr;
  CutBevel cut{};
  std::vector<glm::vec3> ring;
  int segments = 1;
};

const char* FeatureName(Feature type)
{
  switch (type) {
    case Feature::Corner: return "Corner";
    case Feature::Rim: return "Rim";
    case Feature::Cut: return "Cut edge";
    case Feature::Bend: return "Bend";
    default: return "Edge";
  }
}

void DrawBevelHandles(App& app, const std::vector<BevelHandle>& handles, std::vector<int>& selected, bool cutsOnly)
{
  const auto& io = ImGui::GetIO();
  auto* draw = ImGui::GetForegroundDrawList();
  const auto rect = app.viewRect;
  const auto fb = io.DisplayFramebufferScale;
  draw->PushClipRect({rect.x/fb.x,rect.y/fb.y},{(rect.x+rect.z)/fb.x,(rect.y+rect.w)/fb.y},true);
  const bool hoverable = app.CursorInView() && !io.WantCaptureMouse && !app.actorEditorFocused &&
                         !ImGui::IsMouseDown(1) && !app.clickConsumed;
  auto project = [&](glm::vec3 world, ImVec2& pt) {
    glm::vec2 pixel;
    if (!app.WorldToPixels(world,pixel)) return false;
    pt = {pixel.x/fb.x,pixel.y/fb.y};
    return true;
  };
  int hover = -1;
  float best = 10.f;
  for (int pass = 0; pass < 2; ++pass) {
    for (int i = 0; i < int(handles.size()); ++i) {
      const auto& h = handles[i];
      if (cutsOnly && h.type != Feature::Cut) continue;
      ImVec2 a,b;
      if (!project(h.a,a) || !project(h.b,b)) continue;
      const ImVec2 mid((a.x+b.x)*.5f,(a.y+b.y)*.5f);
      const bool point = h.a == h.b;
      auto ringSegments = [&](auto line) {
        for (size_t k=1; k<h.ring.size(); ++k) {
          ImVec2 start, end;
          if (project(h.ring[k-1],start) && project(h.ring[k],end)) line(start,end);
        }
      };
      if (pass == 0) {
        if (!hoverable) continue;
        auto scoreAt = [&](ImVec2 near, float priority) {
          const float dx = near.x-io.MousePos.x, dy = near.y-io.MousePos.y;
          const float score = std::sqrt(dx*dx+dy*dy) - priority;
          if (score < best) { best = score; hover = i; }
        };
        // Give a corner priority over either of its incident edge lines.
        scoreAt(point ? a : ImLineClosestPoint(a,b,io.MousePos),point ? 6.f : 0.f);
        ringSegments([&](ImVec2 s,ImVec2 e){ scoreAt(ImLineClosestPoint(s,e,io.MousePos),0); });
        continue;
      }
      const bool active = std::find(selected.begin(),selected.end(),i) != selected.end();
      const auto color = i == hover ? IM_COL32_WHITE : active ? IM_COL32(255,187,60,255) :
                         h.width > 0 ? IM_COL32(61,241,175,255) :
                         h.type == Feature::Cut ? IM_COL32(255,140,197,245) : IM_COL32(104,194,255,210);
      ringSegments([&](ImVec2 s,ImVec2 e){ draw->AddLine(s,e,color,i == hover || active ? 3.f : 1.5f); });
      if (!point) {
        draw->AddLine(a,b,IM_COL32(10,20,25,160),4.f);
        draw->AddLine(a,b,color,i == hover || active ? 3.f : 1.5f);
      }
      const float r = (point ? 6.f : 4.f) + (i == hover ? 2.f : 0.f);
      draw->AddCircleFilled(mid,r+1.5f,IM_COL32(8,14,21,240));
      draw->AddCircleFilled(mid,r,color);
    }
  }
  draw->PopClipRect();
  if (hover >= 0) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const auto& h = handles[hover];
    if (!h.ring.empty()) ImGui::SetTooltip("%s rim    %.3f m    %d segments",h.index==20 ? "Lower" : "Upper",h.width,h.segments);
    else {
      const bool boxCorner = h.type == Feature::Corner && handles.front().type == Feature::Edge;
      ImGui::SetTooltip("%s %d    %.3f m    %d segments",FeatureName(h.type),boxCorner ? h.index-11 : h.index+1,h.width,h.segments);
    }
  }
  if (!hoverable || !ImGui::IsMouseClicked(0)) return;
  if (!io.KeyCtrl && !io.KeyShift) selected.clear();
  if (hover < 0) return; // A miss belongs to the level picker.
  app.clickConsumed = true;
  auto it = std::find(selected.begin(),selected.end(),hover);
  if (it == selected.end()) selected.push_back(hover);
  else if (io.KeyCtrl) selected.erase(it);
}
} // namespace

bool LiveEditor::CanBevel(App& app)
{
  if (selected_.keys.size() != 1 || !app.placing.empty() || carver_.painting ||
      carver_.pointGesture_.Active() || levelDrag_.active || app.gameView) return false;
  if (auto* o = SelectedObject(app)) return o->brushType != BrushType::Standalone;
  auto* s = carver_.SelectedShape();
  if (!s) return false;
  if (s->IsTerrain()) return true;
  const int part = s->primitives.size() == 1 ? 0 : carver_.primitive_;
  if (part < 0 || part >= int(s->primitives.size())) return false;
  auto kind = s->primitives[part].kind;
  return kind == carver::PrimitiveKind::Box || kind == carver::PrimitiveKind::Cylinder;
}

void LiveEditor::ToggleBevel(App& app)
{
  if (!CanBevel(app)) return;
  if (carver_.bevelMode_) {
    carver_.bevelMode_ = false;
    bevel_ = {};
    return;
  }
  const int part = carver_.primitive_;
  carver_.ClearPoint();
  carver_.primitive_ = part;
  bevel_ = {};
  carver_.bevelMode_ = true;
  marquee_ = false;
  drag_ = {};
  carver_.face_ = {};
  Im3d::GetContext().resetId();
}

void LiveEditor::BevelTool(App& app, bool viewport)
{
  auto& mode = carver_.bevelMode_;
  auto* o = SelectedObject(app);
  auto* shape = carver_.SelectedShape();
  const bool terrain = shape && shape->IsTerrain();
  const bool land = terrain && shape->terrain.kind == carver::TerrainKind::Landmass;
  const int part = shape && shape->primitives.size() == 1 ? 0 : carver_.primitive_;
  auto* prim = shape && part >= 0 && part < int(shape->primitives.size()) ? &shape->primitives[part] : nullptr;
  const bool brush = o && o->brushType != BrushType::Standalone;
  const bool box = brush ? o->shape == PrimitiveShape::Box : prim && prim->kind == carver::PrimitiveKind::Box;
  const bool cylinder = brush ? o->shape == PrimitiveShape::Cylinder : prim && prim->kind == carver::PrimitiveKind::Cylinder;
  const int kind = land ? 1 : terrain ? 2 : box ? 3 : cylinder ? 4 : 5;
  const auto key = selected_.Primary();
  if (!CanBevel(app)) {
    mode = false;
    bevel_ = {};
    return;
  }
  if (key != bevel_.target || bevel_.part != part || bevel_.kind != kind) {
    if (bevel_.target) mode = false;
    bevel_ = {};
    bevel_.target = key;
    bevel_.part = part;
    bevel_.kind = kind;
  }
  if (!mode) return;
  carver::ShapeFrame frame;
  glm::vec3 half{};
  Bevels* widths = nullptr;
  if (brush) {
    frame = {o->transform.position,RotationMatrix(o->transform.rotationDeg)};
    half = glm::abs(o->transform.scale) * .5f;
    widths = &o->bevels;
  } else {
    auto it = carver_.shapeView_.find(shape->id);
    if (it == carver_.shapeView_.end() || !it->second.valid) return;
    frame = it->second.frame;
    if (!terrain) {
      frame.origin = frame.ToWorld(prim->pos);
      frame.rot *= carver::RotationFromEulerDeg(prim->rotationDeg);
      half = carver::PrimitiveExtent(*prim);
      widths = &prim->bevels;
    }
  }
  std::vector<BevelHandle> handles;
  if (terrain) {
    const int n = int(shape->pathPoints.size());
    const auto& overrides = shape->terrain.overrides;
    auto point = [&](int i) { return carver_.PointWorld(*shape,frame,(i+n)%n); };
    auto distance = [](glm::vec3 v) {return glm::length(glm::vec2(v.x,v.z));};
    for (int i = 0; i < n; ++i) {
      const auto p = point(i), next = point(i+1);
      const auto profile = i < int(overrides.size()) ? overrides[i] : carver::TrailOverride{};
      if (land) handles.push_back({Feature::Rim,i,p,next,profile.rim,std::min(.95f*shape->terrain.depth,.48f*distance(next-p))});
      if (land || shape->closedPath || (i > 0 && i+1 < n)) {
        const float limit = std::max(0.f,.48f*(std::min(distance(point(i-1)-p),distance(next-p))-.011f));
        handles.push_back({land ? Feature::Corner : Feature::Bend,i,p,p,profile.corner,limit});
      }
    }
  } else if (box) {
    for (int i=0; i<20; ++i) {
      const auto p = BoxFeature(i) * half;
      glm::vec3 run(0);
      if (i<12) run[i/4] = half[i/4];
      handles.push_back({i<12 ? Feature::Edge : Feature::Corner,i,frame.ToWorld(p-run),frame.ToWorld(p+run),
                         widths->width[i],FeatureLimit(i,half)});
    }
  } else if (cylinder) {
    // Carver bevels are evaluated in the cylinder's unscaled local frame.
    const auto bevelHalf = brush ? half : carver::PrimitiveExtent(prim->kind,prim->size);
    for (int i=20; i<22; ++i) {
      auto p = frame.ToWorld({half.x,i==20 ? -half.y : half.y,0});
      handles.push_back({Feature::Rim,i,p,p,widths->width[i],FeatureLimit(i,bevelHalf)});
      for (int k=0; k<=32; ++k) {
        const float angle = float(k) * 6.28318531f / 32;
        handles.back().ring.push_back(frame.ToWorld({half.x*std::cos(angle),i==20 ? -half.y : half.y,half.z*std::sin(angle)}));
      }
    }
  }
  std::vector<glm::vec3> endpoints;
  bool limited = false;
  if (brush) {
    const auto geometry = app.scene.Geometry();
    for (const auto& [id,island] : geometry->islands) {
      if (std::none_of(island->inputs.begin(),island->inputs.end(),[&](auto& obj){return obj.id==o->id;})) continue;
      limited = island->cutsLimited;
      for (const auto& edge : island->cuts) {
        if (edge.owner != o->id && edge.other != o->id) continue;
        auto owner = std::find_if(app.scene.objects.begin(),app.scene.objects.end(),[&](auto& obj){return obj.id==edge.owner;});
        if (owner == app.scene.objects.end()) continue;
        const auto local = glm::transpose(RotationMatrix(owner->transform.rotationDeg));
        CutBevel cut{edge.other,local*(edge.a-owner->transform.position),local*(edge.b-owner->transform.position),0};
        for (const auto& saved : owner->cutBevels.entries)
          if (MatchesCut(saved,cut.other,cut.a,cut.b)) { cut.width = saved.width; cut.segments = saved.segments; break; }
        handles.push_back({Feature::Cut,int(endpoints.size()/2),edge.a,edge.b,cut.width,edge.limit,&*owner,cut});
        endpoints.push_back(edge.a);
        endpoints.push_back(edge.b);
      }
      break;
    }
  }
  for (auto& h : handles) {
    if (h.owner) h.segments = BevelSegments(h.cut.segments);
    else if (terrain) {
      const auto& profiles = shape->terrain.overrides;
      if (h.index < int(profiles.size())) {
        const auto& p = profiles[h.index];
        h.segments = BevelSegments(h.type == Feature::Rim ? p.rimSegments : p.cornerSegments);
      }
    } else h.segments = BevelSegments(widths->segments[h.index]);
  }
  auto& selected = bevel_.selected;
  if (endpoints != bevel_.cutEndpoints) {
    std::erase_if(selected,[&](int i){return i >= int(handles.size()) || handles[i].type == Feature::Cut;});
    bevel_.cutEndpoints = std::move(endpoints);
  }
  std::erase_if(selected,[&](int i){return i >= int(handles.size());});
  if (viewport) {
    if (!flying_) DrawBevelHandles(app,handles,selected,bevel_.cutsOnly);
    return;
  }
  ImGui::PushID("bevelSettings");
  ImGui::TextWrapped("Click a line or dot. Shift adds, Ctrl toggles. Delete clears widths. Esc exits.");
  if (limited) ImGui::TextWrapped("Cut edge budget reached. Some cuts are unavailable.");
  if (bevel_.cutEndpoints.empty()) bevel_.cutsOnly = false;
  else if (ImGui::Checkbox("Only cut edges",&bevel_.cutsOnly)) selected.clear();
  if (handles.empty()) ImGui::TextDisabled(terrain ? "Add a third point to create a bend." : "No eligible edges.");
  if (!selected.empty()) {
    float limit = 1000.f;
    float value = handles[selected.front()].width;
    bool mixed = false, mixedSegments = false;
    int segments = 0;
    for (int i : selected) {
      const auto& h = handles[i];
      limit = std::min(limit,h.limit);
      mixed |= value != h.width;
      if (h.width > 0) {
        if (!segments) segments = h.segments;
        mixedSegments |= segments != h.segments;
      }
    }
    ImGui::Text("%d selected    Max %.3f m",int(selected.size()),limit);
    if (cylinder && brush && half.x != half.z) ImGui::TextWrapped("Radial width follows the shorter axis of the ellipse.");
    if (cylinder && !brush && carver::PrimitiveStretch(*prim) != glm::vec3(1.f))
      ImGui::TextWrapped("Bevel width is measured before scaling the cylinder.");
    bool editWidth = ImGui::DragFloat("Bevel width",&value,.01f,0,limit,mixed ? "Mixed" : "%.3f m",ImGuiSliderFlags_AlwaysClamp);
    const bool hasWidth = segments > 0;
    if (!hasWidth) segments = 1;
    ImGui::BeginDisabled(!hasWidth);
    const bool editSegments = ImGui::SliderInt("Segments",&segments,1,kMaxBevelSegments,
        mixedSegments ? "Mixed" : segments == 1 ? "1  Flat" : "%d  Rounded",ImGuiSliderFlags_AlwaysClamp);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("Set a width first. More segments round the edge.");
    if (terrain) ImGui::TextWrapped("Short bends and dense outlines may use fewer segments.");
    if (ImGui::Button("Clear selected") || (!ImGui::GetIO().WantCaptureKeyboard && !app.actorEditorFocused &&
        (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)))) {
      editWidth = true;
      value = 0;
    }
    if (!brush && value > 0 && value < 2*carver_.layout_.params.voxelSize)
      ImGui::TextWrapped("Below two voxels. The mesh may hide this bevel.");
    if (editWidth || editSegments) for (int i : selected) {
      const auto& h = handles[i];
      const float width = editWidth ? BevelWidth(value,h.limit) : h.width;
      if (!width && !editWidth) continue;
      const int count = width ? (editSegments ? BevelSegments(segments) : h.segments) : 1;
      if (h.owner) {
        auto& entries = h.owner->cutBevels.entries;
        auto match = [&](const auto& c) {return MatchesCut(c,h.cut.other,h.cut.a,h.cut.b);};
        auto it = std::find_if(entries.begin(),entries.end(),match);
        if (!width) std::erase_if(entries,match);
        else if (it != entries.end()) {
          it->width = width;
          it->segments = count;
        } else if (entries.size() < CutBevels::limit) {
          auto saved = h.cut;
          saved.width = width;
          saved.segments = count;
          entries.push_back(saved);
        } else status_ = "Cut bevel limit reached";
      } else if (terrain) {
        auto& profiles = shape->terrain.overrides;
        profiles.resize(shape->pathPoints.size());
        auto& control = profiles[h.index];
        if (h.type == Feature::Rim) {
          control.rim = width;
          control.rimSegments = count;
        } else {
          control.corner = width;
          control.cornerSegments = count;
        }
      } else {
        widths->width[h.index] = width;
        widths->segments[h.index] = uint8_t(count);
      }
    }
  }
  if (brush && !o->cutBevels.entries.empty() && ImGui::Button("Clear cuts stored on this brush"))
    o->cutBevels.entries.clear();
  ImGui::Separator();
  ImGui::PopID();
}
