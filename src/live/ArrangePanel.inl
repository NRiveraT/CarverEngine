// Session visibility is separate from Boolean membership and runtime parenting.
bool LiveEditor::CanSelectLevel(const App& app,LevelKey k) const
{
  if (app.EditorHidden(k) || app.editorLocked.contains(k)) return false;
  if (k.kind==Kind::Shape) if (auto* s=carver_.layout_.FindShape(k.id))
    return s->layer.visible && !s->layer.locked;
  return true;
}

void LiveEditor::ArrangePanel(App& app)
{
  const bool filtered=!app.editorHidden.empty() || !app.editorLocked.empty();
  if (ImGui::SmallButton(filtered?"Arrange *":"Arrange")) ImGui::OpenPopup("Arrange selection");
  ImGui::SetItemTooltip("Align, repeat, build stairs, group cuts or filter the viewport.");
  if (!ImGui::BeginPopup("Arrange selection")) return;
  ImGui::PushItemWidth(164.f);
  auto& a=arrange_;
  auto& scene=app.scene;
  auto& layout=carver_.layout_;
  LevelItems items{scene,layout,carver_.shapeSdf_.get()};
  LevelHierarchy tree{scene};
  ArrangeLevel ops{items,app.actorAssets};
  auto primary=selected_.Primary();
  const bool valid=primary && !carver_.HasPoint();
  auto active=valid?LevelCommands{scene,layout}.Anchor(primary):Transform{};
  carver::Aabb bounds;
  for (auto k:selected_.keys) {
    auto b=items.Bounds(k,app.actorAssets);
    if (b.Valid()) bounds.Expand(b);
  }
  glm::vec3 pivot=active.position;
  if ((pivotMode_==0 || pivotMode_==2) && bounds.Valid()) pivot=(bounds.min+bounds.max)*.5f;
  if (pivotMode_==3) pivot=customPivot_;
  auto finish=[&](const char* message) {
    pickDirty_=true;
    hover_={};
    status_=message;
    ImGui::CloseCurrentPopup();
  };

  ImGui::BeginDisabled(!valid);
  ImGui::Combo("Axis",&a.axis,"X\0Y\0Z\0");
  ImGui::Combo("Reference",&a.side,"Minimum\0Center\0Maximum\0");
  ImGui::BeginDisabled(!bounds.Valid());
  if (ImGui::Button("Pivot on bounds")) {
    customPivot_=(bounds.min+bounds.max)*.5f;
    customPivot_[a.axis]=glm::mix(bounds.min[a.axis],bounds.max[a.axis],.5f*float(a.side));
    pivotMode_=3;
    finish("Custom pivot set");
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Pivot on origin")) {
    customPivot_=active.position;
    pivotMode_=3;
    finish("Custom pivot set");
  }
  ImGui::BeginDisabled(selected_.keys.size()<2);
  if (ImGui::Button("Align to active"))
    finish(ops.Align(selected_,a.axis,a.side-1,false)?"Aligned":"Select two independent items with bounds");
  ImGui::SetItemTooltip("Match the chosen edge or center to the last selected root.");
  ImGui::SameLine();
  if (ImGui::Button("Distribute"))
    finish(ops.Align(selected_,a.axis,a.side-1,true)?"Distributed":"Select three independent items with bounds");
  ImGui::SetItemTooltip("Space the chosen edges or centers evenly between the outer items.");
  ImGui::EndDisabled();
  if (ImGui::Button("Mirror across pivot"))
    finish(ops.Mirror(selected_,a.axis,pivot)?"Mirrored":"Mirroring would break an attachment, wall profile or cut bevel");
  ImGui::SetItemTooltip("Reflect around the chosen world axis. Imported assets keep their original handedness.");
  if (ImGui::TreeNode("Repeat selection")) {
    ImGui::SliderInt("Copies",&a.copies,1,64);
    const auto* previous=layout.FindShape(a.path);
    if (!previous || !previous->Active() || previous->pathPoints.size()<2 || selected_.Has({Kind::Shape,a.path})) a.path=0;
    std::string pathName=a.path?previous->name:"";
    if (ImGui::BeginCombo("Along path",a.path?pathName.c_str():"None")) {
      if (ImGui::Selectable("None",a.path==0)) a.path=0;
      for (const auto& s:layout.shapes) {
        if (s.pathPoints.size()<2 || s.terrain.kind==carver::TerrainKind::Landmass ||
            !s.Active() || selected_.Has({Kind::Shape,s.id})) continue;
        ImGui::PushID(int(s.id));
        if (ImGui::Selectable(s.name.c_str(),a.path==s.id)) a.path=s.id;
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
    if (a.path) {
      ImGui::Checkbox("Follow path rotation",&a.follow);
      ImGui::DragFloat2("Side / up (m)",&a.offset.x,.05f,-1000,1000,"%.2f",ImGuiSliderFlags_AlwaysClamp);
      ImGui::TextDisabled("Copies span the path. The source stays in place.");
    } else {
    ImGui::DragFloat3("Step (m)",&a.step.x,.05f,-1000.f,1000.f,"%.3f");
    ImGui::DragFloat("Turn per copy",&a.degrees,.5f,-360.f,360.f,"%.2f deg");
    if (ImGui::SmallButton("Full circle")) {
      a.step={};
      a.degrees=360.f/float(1+std::clamp(a.copies,1,64));
    }
    ImGui::SetItemTooltip("Set a custom pivot and choose the rotation axis.");
    }
    if (ImGui::Button("Create copies")) {
      std::vector<carver::SplineSample> line;
      const auto* route=layout.FindShape(a.path);
      if (route) line=carver_.SplineSamples(*route);
      if (a.path && (line.size()<2 || !(line.back().dist>.001f))) status_="Choose a valid path";
      else if (ops.Repeat(selected_,a.copies,a.step,a.degrees,pivot,a.axis,line,a.follow,a.offset,route && route->closedPath)) {
        RestoreSelection(app,selected_);
        finish("Copies created");
      } else status_="Copies exceed the level limits or have invalid dimensions";
    }
    ImGui::TreePop();
  }
  std::set<uint32_t> groups;
  size_t brushes=0;
  uint32_t activeScope=0;
  for (const auto& o:scene.objects) if (LevelItems::IsBrush(o)) {
    groups.insert(o.booleanScope);
    if (selected_.Has({Kind::Object,o.id})) ++brushes;
    if (primary==LevelKey{Kind::Object,o.id}) activeScope=o.booleanScope;
  }
  if (brushes && ImGui::TreeNode("Local CSG")) {
    ImGui::TextDisabled("%d brushes",int(brushes));
    auto assign=[&](uint32_t id) {
      for (auto& o:scene.objects) if (LevelItems::IsBrush(o) && selected_.Has({Kind::Object,o.id}))
        o.booleanScope=id;
      app.MarkCollisionDirty();
      finish(id?"Brushes share a local cut order":"Brushes returned to world order");
    };
    if (ImGui::Button("New cut group")) {
      uint32_t id=1;
      while (groups.contains(id)) ++id;
      assign(id);
    }
    ImGui::SetItemTooltip("Only cut solids in this group. Keep the Outliner order.");
    ImGui::SameLine();
    if (ImGui::Button("World")) assign(0);
    if (activeScope && ImGui::Button("Join active cut group")) assign(activeScope);
    ImGui::TreePop();
  }
  if (ImGui::TreeNode("Linked copies")) {
    ImGui::DragFloat3("Offset (m)",&a.step.x,.05f,-1000,1000,"%.3f",ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::Button("Create linked copy")) {
      if (LinkedMembers::Place({scene,layout},selected_,a.step)) {
        RestoreSelection(app,selected_);
        finish("Linked copy created");
      } else status_="Linked copy exceeds the selection or level budget";
    }
    ImGui::SetItemTooltip("Follow source properties in this level. Keep placement, bindings and locally changed values.");
    if (ImGui::Button("Detach copies")) {
      auto members=tree.Descendants(selected_);
      for (auto& link:scene.organization) if (members.Has(link.key)) link.prototype={};
      tree.Compact();
      finish("Detached linked copies");
    }
    if (const auto* link=tree.Find(selected_.Primary());link && link->prototype) {
      auto key=link->prototype;
      if (ImGui::Button("Select source")) {
        if (items.Bounds(key,app.actorAssets).Valid() && CanSelectLevel(app,key)) {
          SelectLevel(app,key);
          FocusSelection(app);
          finish("Source selected");
        } else status_="Source is unavailable, hidden or locked";
      }
    }
    ImGui::TreePop();
  }
  ImGui::EndDisabled();
  if (ImGui::TreeNode("Build stairs")) {
    ImGui::Combo("Shape",&a.stairKind,"Straight\0Curved\0Spiral\0");
    ImGui::SliderInt("Steps",&a.steps,2,128);
    ImGui::DragFloat("Rise (m)",&a.rise,.005f,.02f,1.f,"%.3f",ImGuiSliderFlags_AlwaysClamp);
    ImGui::DragFloat("Width (m)",&a.width,.05f,.2f,20.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
    if (a.stairKind==0) ImGui::DragFloat("Run (m)",&a.tread,.01f,.1f,3.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
    else {
      ImGui::DragFloat("Radius (m)",&a.radius,.05f,.25f,100.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
      ImGui::DragFloat("Sweep",&a.sweep,1.f,-(a.stairKind==1?180.f:1080.f),
                       a.stairKind==1?180.f:1080.f,"%.1f deg",ImGuiSliderFlags_AlwaysClamp);
    }
    const int count=std::clamp(a.steps,2,128);
    const float turn=a.stairKind?glm::radians(a.sweep/float(count)):0;
    const float run=a.stairKind?2.f*(a.radius+a.width*.5f)*std::tan(std::abs(turn)*.5f):a.tread;
    const bool safe=scene.objects.size()+count<=4096 && run>.01f && run<100.f &&
                    (!a.stairKind || (a.radius>a.width*.5f && std::abs(turn)<=glm::radians(45.f)));
    ImGui::Text("Total rise %.2f m",count*a.rise);
    if (!safe) ImGui::TextWrapped("Check the object limit, radius, sweep and number of steps.");
    ImGui::BeginDisabled(!safe);
    if (ImGui::Button("Create stairs")) {
      const glm::vec3 base=valid || pivotMode_==3?pivot:SpawnPoint(app);
      uint32_t id=1;
      while (groups.contains(id)) ++id;
      LevelSelection steps;
      for (int i=0;i<count;++i) {
        Object o;
        o.id=scene.NewId();
        o.name="Stair "+std::to_string(i+1);
        o.booleanScope=id;
        o.transform.rotationDeg.y=glm::degrees(turn*(i+.5f));
        const auto axes=RotationMatrix(o.transform.rotationDeg);
        const float height=a.stairKind==2?a.rise:(i+1)*a.rise;
        const auto offset=a.stairKind ? axes*glm::vec3(a.radius,0,0) : glm::vec3(0,0,run*(i+.5f));
        o.transform.position=base+offset+glm::vec3(0,(i+1)*a.rise-height*.5f,0);
        o.transform.scale={a.width,height,run};
        steps.Pick({Kind::Object,o.id},true);
        scene.objects.push_back(std::move(o));
      }
      tree.Group(steps,false);
      RestoreSelection(app,std::move(steps));
      finish("Stairs created as editable brushes");
    }
    ImGui::SetItemTooltip("Start at the selection pivot or in front of the camera. Curved stairs use the pivot as the center.");
    ImGui::EndDisabled();
    ImGui::TreePop();
  }
  ImGui::SeparatorText("Editor only");
  ImGui::BeginDisabled(!valid);
  auto filter=[&](int action) {
    auto targets=tree.Descendants(selected_);
    bool rock=false;
    for (auto k:targets.keys) rock|=k.Carver();
    items.Visit([&](LevelKey k,const auto&){
      if (action==2) {
        if (targets.Has(k)) app.editorLocked.insert(k);
        return;
      }
      // A merged volume has no independent draw for a source operation.
      // Hide it as a unit. Individual layers have their own enable control.
      const bool inside=k.Carver()?rock:targets.Has(k);
      if (inside==(action==0)) app.editorHidden.insert(k);
      else if (action==1) app.editorHidden.erase(k);
    });
    if (action!=1) SelectLevel(app,{});
    else FocusSelection(app);
    finish(action==2?"Selection locked":action==1?"Selection isolated":"Selection hidden");
  };
  if (ImGui::Button("Hide")) filter(0);
  ImGui::SetItemTooltip("Hide selected surfaces. All fused Carver geometry hides together.");
  ImGui::SameLine();
  if (ImGui::Button("Isolate")) filter(1);
  ImGui::SetItemTooltip("Keep the selection and its children visible. Carver is a single surface.");
  ImGui::SameLine();
  if (ImGui::Button("Lock picking")) filter(2);
  ImGui::EndDisabled();
  if (ImGui::Button("Show all")) { app.editorHidden.clear();finish("Visibility restored"); }
  ImGui::SameLine();
  if (ImGui::Button("Unlock picking")) { app.editorLocked.clear();finish("Picking restored"); }
  ImGui::PopItemWidth();
  ImGui::EndPopup();
}

// Local dimensions stay editable in the viewport. The face tools and the
// numeric fields both write primitive extents, never a compound scale factor.
void LiveEditor::SelectionDimensions(App& app)
{
  if (!app.pointerMode || selected_.keys.size()!=1 || !app.placing.empty() || flying_ ||
      carver_.bevelMode_ || carver_.scatterPaint_>=0 || carver_.sculpt_.active || carver_.painting || precision_.tool!=PrecisionState::None) return;
  auto* o=SelectedObject(app);
  auto* shape=selected_.Primary().kind==Kind::Shape?carver_.SelectedShape():nullptr;
  carver::Primitive* prim=nullptr;
  if (shape && shape->pathPoints.empty() && shape->Editable()) {
    const int i=shape->primitives.size()==1?0:carver_.primitive_;
    if (i>=0 && size_t(i)<shape->primitives.size()) prim=&shape->primitives[i];
  }
  if (o && (!o->model.empty() || o->shape==PrimitiveShape::Plane)) return;
  if (!o && !prim) return;
  auto dims=o?o->transform.scale:2.f*carver::PrimitiveExtent(*prim);
  const auto& v=viewRectPoints_;
  if (v.z<330 || v.w<160) return;
  ImGui::SetNextWindowPos({v.x+10,v.y+v.w-12},ImGuiCond_Always,{0,1});
  ImGui::SetNextWindowBgAlpha(.85f);
  if (ImGui::Begin("##local_dimensions",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoSavedSettings|
                   ImGuiWindowFlags_NoDocking|ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoFocusOnAppearing)) {
    ImGui::PushID(int(selected_.Primary().kind));
    ImGui::PushID(int(selected_.Primary().id));
    ImGui::PushID(prim?carver_.primitive_:-1);
    ImGui::SetNextItemWidth(222.f);
    if (ImGui::DragFloat3("Size (m)",&dims.x,.01f,prim?.1f:.01f,1000.f,"%.3f",ImGuiSliderFlags_AlwaysClamp) &&
        glm::all(glm::lessThanEqual(glm::abs(dims),glm::vec3(1000.f)))) {
      if (prim) carver::ResizePrimitive(*shape,*prim,dims*.5f);
      else {
        auto old=o->transform;
        o->transform.scale=dims;
        LevelCommands{app.scene,carver_.layout_}.TransformSet(selected_,old.position,{},glm::mat3(1.f),
            dims/glm::max(old.scale,glm::vec3(.001f)),false,RotationMatrix(old.rotationDeg),selected_.Primary());
      }
    }
    ImGui::SetItemTooltip("Local X, Y and Z. Ctrl-click a number to type its exact size.");
    ImGui::PopID();ImGui::PopID();ImGui::PopID();
  }
  ImGui::End();
}
