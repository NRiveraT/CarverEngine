// Shared by the Outliner and the world viewport. The last selected item
// drives Details. Tool-specific control points never enter the level set.
void LiveEditor::SelectLevel(App& app,LevelKey key,bool add,bool toggle)
{
  if (key && !CanSelectLevel(app,key)) return;
  LevelHierarchy{app.scene}.Pick(selected_,key,add,toggle);
  std::erase_if(selected_.keys,[&](LevelKey k){return !CanSelectLevel(app,k);});
  const auto active=selected_.Primary();
  carver_.multi_=selected_.keys.size()>1;
  carver_.face_={};
  carver_.ClearPoint();
  carver_.bevelMode_=false;
  bevel_={};
  carver_.SelectShape(0);
  carver_.SelectChamber(0);
  carver_.passage_=0;
  carver_.footprintPoint_=carver_.passagePoint_=carver_.primitive_=carver_.pathPoint_=-1;
  selection_=active;
  if (active.Carver()) {
    carver_.SelectElement(active.id);
    app.focusOwner=&carver_;
  } else app.focusOwner=active ? this : nullptr;
}

void LiveEditor::SyncLevelSelection(App& app)
{
  LevelItems items{app.scene,carver_.layout_,carver_.shapeSdf_.get()};
  auto active=selection_;
  if (app.focusOwner==&carver_) {
    auto& c=carver_;
    active=items.CarverKey(c.shape_ ? c.shape_ : c.passage_ ? c.passage_ : c.chamber_);
  }
  if ((active && !CanSelectLevel(app,active)) ||
      std::any_of(selected_.keys.begin(),selected_.keys.end(),[&](auto k){return !CanSelectLevel(app,k);})) {
    SelectLevel(app,{});
    return;
  }
  if (active!=selected_.Primary()) {
    selected_.Pick(active);
    selection_=active;
    carver_.multi_=false;
  }
  if (!active.Carver() || selected_.keys.size()!=1 || app.focusOwner!=&carver_)
    carver_.ClearPoint();
}

void LiveEditor::LevelTree(App& app)
{
  LevelItems items{app.scene,carver_.layout_,carver_.shapeSdf_.get()};
  if (outlinerFilter_.PassFilter(app.playerAsset.name.c_str())) {
    ImGui::TableNextRow();ImGui::TableNextColumn();
    if (ImGui::Selectable((std::string(ICON_LC_PERSON_STANDING "  ")+app.playerAsset.name).c_str(),
                          false,ImGuiSelectableFlags_SpanAllColumns)) openActorIndex=-1;
    ImGui::TableNextColumn();ImGui::TextDisabled("Player asset");
  }
  LevelHierarchy tree{app.scene};
  using Row=LevelItems::Row;
  std::map<LevelKey,std::vector<Row>> children;
  std::map<std::string,std::vector<Row>> roots;
  // Global operation indices survive filtering, folders and parent links.
  std::vector<LevelKey> csg, shapes;
  auto stack = [&](LevelKey key) -> auto& { return key.Carver() ? shapes : csg; };
  for (auto& row:items.Rows()) {
    if (row.rank) stack(row.key).push_back(row.key);
    auto* r=tree.Find(row.key);
    if (outlinerFilter_.IsActive()) {
      if (outlinerFilter_.PassFilter(row.name.c_str()) || outlinerFilter_.PassFilter(row.type.c_str()))
        roots[""].push_back(row);
    } else if (r && r->parent) children[r->parent].push_back(row);
    else roots[r ? r->folder : ""].push_back(row);
  }
  OperationMove reorder;
  auto accept=[&](LevelKey target,const std::string* folder=nullptr, bool brush=false){
    if (!ImGui::BeginDragDropTarget()) return;
    const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
    auto payload = ImGui::GetDragDropPayload();
    if (payload && payload->IsDataType("LEVEL_LINK")) {
      const auto k = *static_cast<const LevelKey*>(payload->Data);
      const auto& sourceStack = stack(k);
      const bool brushes = brush && std::find(sourceStack.begin(),sourceStack.end(),k) != sourceStack.end();
      const float y = (ImGui::GetMousePos().y - lo.y) / std::max(1.f,hi.y-lo.y);
      const RowDrop zone = OutlinerDrop(k,target,brushes,y);
      const bool attach = zone == RowDrop::Parent;
      const auto flags = ImGuiDragDropFlags_AcceptBeforeDelivery |
                         (attach ? 0 : ImGuiDragDropFlags_AcceptNoDrawDefaultRect);
      if (const auto* drop = ImGui::AcceptDragDropPayload("LEVEL_LINK",flags)) {
        if (!attach) {
          const float edge = y < .5f ? lo.y : hi.y;
          auto color = zone == RowDrop::Incompatible ? IM_COL32(239,115,88,255) : IM_COL32(87,226,197,255);
          ImGui::GetWindowDrawList()->AddLine({lo.x,edge},{hi.x,edge},color,3.f);
        }
        if (drop->IsDelivery()) {
          LevelSelection moving;
          if (selected_.Has(k)) moving=selected_;
          else tree.Pick(moving,k,false,false);
          if (zone == RowDrop::Incompatible) status_="Carver and CSG have separate operation orders";
          else if (!attach) reorder = {k,target,zone == RowDrop::After,std::move(moving)};
          else if (!tree.ParentTo(moving,target)) status_="Cannot attach an item to itself or its descendant";
          else {
            if (folder) for (auto child:moving.keys) tree.Edit(child).folder=*folder;
            app.MarkCollisionDirty();
          }
        }
      }
    }
    ImGui::EndDragDropTarget();
  };
  auto draw=[&](auto& self,const Row& row)->void {
    const auto k=row.key;
    ImGui::TableNextRow();ImGui::TableNextColumn();
    ImGui::PushID(int(k.kind));ImGui::PushID(int(k.id));
    const bool branch=children.contains(k);
    auto flags=ImGuiTreeNodeFlags_SpanAllColumns|ImGuiTreeNodeFlags_OpenOnArrow|
      (branch?0:ImGuiTreeNodeFlags_Leaf|ImGuiTreeNodeFlags_NoTreePushOnOpen)|
      (selected_.Has(k)?ImGuiTreeNodeFlags_Selected:0);
    auto* r=tree.Find(k);
    const bool editable=CanSelectLevel(app,k);
    if (!editable) ImGui::PushStyleColor(ImGuiCol_Text,ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    auto icon=k.Carver()?ICON_LC_SHAPES:k.kind==Kind::Light?ICON_LC_LIGHTBULB:
              k.kind==Kind::Fog?ICON_LC_CLOUD_FOG:k.kind==Kind::Reflection?ICON_LC_APERTURE:ICON_LC_BOX;
    const bool legacy = k.Carver() && !items.layout.orderedShapes;
    const char* system = k.Carver() ? "Carver" : "CSG";
    const bool open = row.rank ?
      ImGui::TreeNodeEx("##level",flags,"%s  %s%d  %s",icon,legacy ? "~" : "#",row.rank,row.name.c_str()) :
      ImGui::TreeNodeEx("##level",flags,"%s  %s",icon,row.name.c_str());
    if (!editable) ImGui::PopStyleColor();
    if (editable) {
    if (row.rank && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
      ImGui::SetTooltip("%s %d  /  %s\n%s\nDrop on an edge to reorder or the center to parent.",
          system,row.rank,row.type.c_str(),legacy ? "Legacy rules. Reorder to enable top-to-bottom evaluation."
                                                  : "Operations run from first to last across folders.");
    }
    const auto& io=ImGui::GetIO();
    if (!ImGui::IsItemToggledOpen() && (ImGui::IsItemClicked() ||
         (ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Enter)))) {
      if (!selected_.Has(k) || io.KeyShift || io.KeyCtrl) SelectLevel(app,k,io.KeyShift,io.KeyCtrl);
      if (ImGui::IsMouseDoubleClicked(0) && k.kind==Kind::Actor) openActor=k.id;
    }
    if (ImGui::IsItemHovered() && !ImGui::IsMouseDoubleClicked(0) && ImGui::IsMouseReleased(0) && !ImGui::IsMouseDragPastThreshold(0)
        && !io.KeyCtrl && !io.KeyShift && !ImGui::IsItemToggledOpen()) SelectLevel(app,k);
    if (ImGui::BeginDragDropSource()) {
      ImGui::SetDragDropPayload("LEVEL_LINK",&k,sizeof(k));
      ImGui::TextUnformatted(row.name.c_str());
      if (row.rank) ImGui::Text("Top / bottom   Reorder %s brushes",system);
      ImGui::TextUnformatted("Center   Attach to parent");
      ImGui::EndDragDropSource();
    }
    accept(k,nullptr,row.rank != 0);
    if (ImGui::BeginPopupContextItem()) {
      if (ImGui::MenuItem("Detach from parent")) {LevelSelection one;one.Pick(k);tree.ParentTo(one,{});}
      if (ImGui::MenuItem("Remove from folder")) tree.Edit(k).folder.clear();
      if (ImGui::MenuItem("Select only this item")) {selected_.Pick(k);selection_=k;
        if (k.Carver()) carver_.SelectElement(k.id);
        app.focusOwner=k.Carver()?static_cast<ToolLayer*>(&carver_):this;
        carver_.multi_=false;carver_.ClearPoint();}
      if (row.rank) {
        auto& keys = stack(k);
        ImGui::Separator();
        ImGui::TextDisabled("%s order   %d / %d",system,row.rank,int(keys.size()));
        if (ImGui::MenuItem("Move earlier",nullptr,false,row.rank > 1))
          reorder = {k,keys[row.rank-2],false};
        if (ImGui::MenuItem("Move later",nullptr,false,row.rank < int(keys.size())))
          reorder = {k,keys[row.rank],true};
      }
      ImGui::EndPopup();
    }
    }
    ImGui::TableNextColumn();
    if (!editable) ImGui::TextDisabled(app.EditorHidden(k)?"Hidden":"Protected");
    else if (row.scope && row.rank) {
      ImGui::TextColored({.96f,.75f,.4f,1.f},"C%u",row.scope);ImGui::SameLine();
    }
    r=tree.Find(k);
    if (editable && r && r->prototype) {ImGui::TextDisabled("Link #%u",r->prototype.id);ImGui::SameLine();}
    if (editable && r && r->group) {ImGui::TextColored({.49f,.81f,.75f,1},"G%u",r->group);ImGui::SameLine();}
    auto motion=app.Motion().nodes.find(k);
    if (!editable) {} else if (motion!=app.Motion().nodes.end() && motion->second.blocked) {
      ImGui::TextColored({1,.7f,.25f,1},"Fixed in Play");
      ImGui::SetItemTooltip("Select the child to inspect its attachment in Details.");
    } else ImGui::TextDisabled("%s",row.type.c_str());
    if (open && branch) {
      for (auto& child:children.at(k)) self(self,child);
      ImGui::TreePop();
    }
    ImGui::PopID();ImGui::PopID();
  };
  ImGui::TableNextRow();ImGui::TableNextColumn();
  ImGui::Selectable("World root",false,ImGuiSelectableFlags_SpanAllColumns);
  const std::string empty;
  accept({},&empty);
  for (auto& [name,rows]:roots) {
    if (name.empty()) {for (auto& r:rows) draw(draw,r);continue;}
    ImGui::TableNextRow();ImGui::TableNextColumn();
    bool open=ImGui::TreeNodeEx(name.c_str(),ImGuiTreeNodeFlags_DefaultOpen|ImGuiTreeNodeFlags_SpanAllColumns);
    accept({},&name);
    if (open) {for (auto& r:rows) draw(draw,r);ImGui::TreePop();}
  }
  // Commit only after the tree traversal. The normal level transaction
  // records the order and any compatibility change together for undo.
  auto apply = [&](const OperationMove& move) {
    if (LevelCommands{app.scene,items.layout}.Reorder(move)) {
      pickDirty_=true;
      app.MarkCollisionDirty();
      status_ = move.source.Carver() ? "Carver order updated" : "CSG order updated";
    } else status_="Operation order unchanged";
  };
  constexpr auto title = "Use Outliner order for Carver?";
  if (reorder.source) {
    if (reorder.source.Carver() && !items.layout.orderedShapes && !reorder.moving.Has(reorder.target)) {
      pendingOrder_ = std::move(reorder);
      ImGui::OpenPopup(title);
    } else apply(reorder);
  }
  if (ImGui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::TextUnformatted("This level uses legacy brush rules. Numbered Carver shapes will run\n"
                           "in Outliner order across the whole level. Overlaps and floor blends\n"
                           "may change. Undo restores the previous rules and order.");
    if (ImGui::Button("Use order and move")) {
      apply(pendingOrder_);
      pendingOrder_ = {};
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
      pendingOrder_ = {};
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}

void LiveEditor::Highlight(App& app,LevelKey k,bool hover)
{
  LevelItems items{app.scene,carver_.layout_,carver_.shapeSdf_.get()};
  const bool active=k==selected_.Primary();
  const Im3d::Color line=hover ? Im3d::Color(.25f,.95f,1.f,1.f) :
      Im3d::Color(1.f,active?.72f:.43f,.1f,1.f);
  const Im3d::Color tint=hover ? Im3d::Color(.25f,.95f,1.f,.075f) : Im3d::Color(1,.55f,.1f,.03f);
  auto edge=[&](glm::vec3 a,glm::vec3 b) {
    Im3d::BeginLines();
    for (auto p:{a,b}) Im3d::Vertex(I3(p),Px(active?2.5f:1.7f),line);
    Im3d::End();
  };
  auto quad=[&](glm::vec3 a,glm::vec3 b,glm::vec3 c,glm::vec3 d) {
    Im3d::BeginTriangles();
    for (auto p:{a,b,c,a,c,d}) Im3d::Vertex(I3(p),tint);
    Im3d::End();
  };
  if (k.kind==Kind::Chamber) if (auto* room=items.layout.FindChamber(k.id)) {
    const auto loop=ChamberOutline(*room);
    auto lift=room->up*room->height;
    for (size_t i=0;i<loop.size();i++) {
      auto a=FootprintToWorld(*room,loop[i]),b=FootprintToWorld(*room,loop[(i+1)%loop.size()]);
      edge(a,b);edge(a+lift,b+lift);
      if (i%std::max<size_t>(1,loop.size()/8)==0) edge(a,a+lift);
      if (hover) quad(a,b,b+lift,a+lift);
    }
    return;
  }
  if (k.kind==Kind::Passage) if (auto* tunnel=items.layout.FindPassage(k.id)) {
    const auto& path=carver_.PathOf(*tunnel).line;
    for (size_t i=1;i<path.size();i++) {
      const auto& a=path[i-1];const auto& b=path[i];
      auto u=a.b*a.halfWidth,v=b.b*b.halfWidth;
      edge(a.p-u,b.p-v);edge(a.p+u,b.p+v);
      if (hover) quad(a.p-u,b.p-v,b.p+v,a.p+u);
    }
    return;
  }
  if (k.kind==Kind::Shape) if (auto* s=items.layout.FindShape(k.id);s && s->pathPoints.size()>1) {
    carver::ShapeFrame f;
    if (!ShapeFrameOf(items.layout,*s,f)) return;
    const bool land=s->terrain.kind==carver::TerrainKind::Landmass;
    int n=int(s->pathPoints.size());
    for (int i=0;i<(land || s->closedPath?n:n-1);i++) {
      auto a=carver_.PointWorld(*s,f,i), b=carver_.PointWorld(*s,f,(i+1)%n);
      glm::vec3 side(0,-s->terrain.depth,0);
      if (!land) {
        side=glm::cross(b-a,glm::vec3(0,1,0));
        if (glm::length(side)<.0001f) {edge(a,b);continue;}
        side=glm::normalize(side)*(s->IsTerrain()?s->terrain.profile.width:2*s->pathRadius);
        a-=side*.5f;b-=side*.5f;
      }
      edge(a,b);edge(a+side,b+side);
      quad(a,b,b+side,a+side);
    }
    return;
  }
  // Tint transformed primitives directly. Large imported meshes and actor
  // assemblies get bounds so selection never allocates another mesh.
  if (k.kind==Kind::Object) for (auto& o:app.scene.objects) if (o.id==k.id && o.model.empty()) {
    const auto transform=ToMatrix(o.transform);
    auto point=[&](glm::vec3 p){return glm::vec3(transform*glm::vec4(p,1));};
    if (o.shape==PrimitiveShape::Cylinder || o.shape==PrimitiveShape::Sphere) {
      for (int i=0;i<32;i++) {
        auto ring=[](int j){float a=glm::radians(11.25f*j);return glm::vec3(.5f*std::cos(a),0,.5f*std::sin(a));};
        auto a=ring(i),b=ring(i+1);
        if (o.shape==PrimitiveShape::Cylinder) {
          const glm::vec3 up{0,.5f,0};
          edge(point(a+up),point(b+up));edge(point(a-up),point(b-up));
          if (i%8==0) edge(point(a-up),point(a+up));
          if (hover) quad(point(a-up),point(b-up),point(b+up),point(a+up));
        } else {
          edge(point(a),point(b));
          edge(point({a.x,a.z,0}),point({b.x,b.z,0}));
          edge(point({0,a.x,a.z}),point({0,b.x,b.z}));
          if (hover) for (int j=-4;j<4;j++) {
            auto latitude=[&](glm::vec3 v,int h){float r=glm::radians(22.5f*h);
              return point(v*std::cos(r)+glm::vec3(0,.5f*std::sin(r),0));};
            quad(latitude(a,j),latitude(b,j),latitude(b,j+1),latitude(a,j+1));
          }
        }
      }
    } else {
      const bool plane=o.shape==PrimitiveShape::Plane;
      auto v=[&](int i){return point({(i&1)-.5f,plane?0.f:((i>>1)&1)-.5f,((i>>2)&1)-.5f});};
      for (int i=0;i<8;i++) for (int bit:{1,2,4}) if (!(i&bit)) edge(v(i),v(i|bit));
      if (hover) for (int face:{1,2,4}) for(int i:{0,face}) {
        int j=face==1?2:1,l=7-face-j;
        quad(v(i),v(i|j),v(i|j|l),v(i|l));
      }
    }
    return;
  }
  const auto box=items.Bounds(k,app.actorAssets);
  if (!box.Valid()) return;
  auto v=[&](int i){return LevelItems::Corner(box,i);};
  for (int i=0;i<8;i++) for (int bit:{1,2,4}) if (!(i&bit)) edge(v(i),v(i|bit));
  if (hover) for (int face:{1,2,4}) for(int i:{0,face}) {
    int j=face==1?2:1, l=7-face-j;
    quad(v(i),v(i|j),v(i|j|l),v(i|l));
  }
}

void LiveEditor::PickLevel(App& app)
{
  auto& io=ImGui::GetIO();
  LevelItems items{app.scene,carver_.layout_,carver_.shapeSdf_.get()};
  for (auto k:selected_.keys) Highlight(app,k,false);
  const bool click=ImGui::IsMouseClicked(0);
  if (!LevelPickAllowed(carver_.HasPoint(),carver_.bevelMode_,click,io.KeyShift,io.KeyCtrl,io.KeyAlt,app.clickConsumed) ||
      !app.CursorInView() || io.WantCaptureMouse || flying_ || !app.placing.empty() ||
      Im3d::GetHotId()!=Im3d::Id_Invalid || Im3d::GetActiveId()!=Im3d::Id_Invalid) {
    pickDirty_=true;
    if (!ImGui::IsMouseDown(0)) marquee_=false;
    return;
  }
  const bool cycle=app.LevelShortcuts() && ImGui::IsKeyPressed(ImGuiKey_Tab,false);
  if (marquee_ && (ImGui::IsMouseDragging(0) || ImGui::IsMouseReleased(0))) {
    const auto p=io.MousePos;
    const ImVec2 a(std::min(p.x,marqueeStart_.x),std::min(p.y,marqueeStart_.y));
    const ImVec2 b(std::max(p.x,marqueeStart_.x),std::max(p.y,marqueeStart_.y));
    if (ImGui::IsMouseReleased(0)) marquee_=false;
    if (b.x-a.x>4 && b.y-a.y>4) {
      auto* draw=ImGui::GetBackgroundDrawList();
      draw->AddRectFilled(a,b,IM_COL32(48,192,240,28));draw->AddRect(a,b,IM_COL32(90,220,248,220));
      if (!marquee_) {
        if (!io.KeyShift && !io.KeyCtrl) SelectLevel(app,{});
        std::set<uint32_t> visitedGroups;
        LevelHierarchy tree{app.scene};
        for (auto& row:items.Rows()) {
          auto box=items.Bounds(row.key,app.actorAssets);
          if (!box.Valid()) continue;
          bool inside=true;
          for (int i=0;i<8 && inside;i++) {
            ImVec2 q;
            inside=ToScreen(app,LevelItems::Corner(box,i),q) && q.x>=a.x && q.x<=b.x && q.y>=a.y && q.y<=b.y;
          }
          if (!inside) continue;
          auto* link=tree.Find(row.key);
          if (link && link->group && !visitedGroups.insert(link->group).second) continue;
          SelectLevel(app,row.key,true,io.KeyCtrl);
        }
      }
      return;
    }
  }
  // CPU picks are throttled on hover. Clicks always get a fresh depth sort.
  glm::vec3 ro,rd;app.CursorRay(ro,rd);
  const bool helpers=!DiagnosticFor(app.view.mode) || io.KeyAlt;
  const bool changed=pickDirty_ || ro!=lastEye_ || rd!=lastRay_ ||
        helpers_!=helpers || pickedBuild_!=carver_.buildCount_;
  if (click || cycle || (changed && ImGui::GetTime()>=nextPick_)) {
    nextPick_=ImGui::GetTime()+.066;
    lastEye_=ro;lastRay_=rd;
    pickedBuild_=carver_.buildCount_;helpers_=helpers;
    pickDirty_=false;
    std::vector<std::pair<float,LevelKey>> hits;
    std::vector<std::pair<float,uint32_t>> meshHits;
    uint32_t id=0;float t=1e30f;
    RaycastObjects(app.scene,ro,rd,t,id,nullptr,&meshHits);
    for (auto [d,key]:meshHits) hits.push_back({d,{Kind::Object,key}});
    meshHits.clear();
    bool geometryOnly=DiagnosticFor(app.view.mode) && !io.KeyAlt;
    PickActor(app.scene,app.actorAssets,ro,rd,t,id,geometryOnly,&meshHits);
    for (auto [d,key]:meshHits) hits.push_back({d,{Kind::Actor,key}});
    if (auto sdf=carver_.mesher_.LastSdf();sdf && sdf->Raycast(ro,rd,app.camera.Orthographic()?app.camera.farZ:500.f,t)) {
      auto owner=items.CarverKey(sdf->ElementAt(ro+rd*t));
      if (owner) hits.push_back({t,owner});
      if (cycle) for (const auto& e:sdf->Elements())
        if (e.bounds.Distance(ro+rd*t)<.1f && items.CarverKey(e.id))
          hits.push_back({t+.01f,items.CarverKey(e.id)});
    }
    if (!geometryOnly) {
      auto helper=[&](auto k,auto pos){if (RayHitsSphere(pos,kLightPickRadius,ro,rd,t)) hits.push_back({t,k});};
      if (app.view.show.lightIcons) for (auto& l:app.scene.lights) helper(LevelKey{Kind::Light,l.id},l.position);
      auto volume=[&](LevelKey key,const glm::mat4& world){
        helper(key,glm::vec3(world[3]));
        // A wire is selectable at its edges without blocking objects inside.
        auto v=[&](int i){return glm::vec3(world*glm::vec4((i&1)-.5f,((i>>1)&1)-.5f,((i>>2)&1)-.5f,1));};
        for (int i=0;i<8;i++) for (int bit:{1,2,4}) if (!(i&bit)) {
          auto a=v(i),b=v(i|bit);
          ImVec2 p,q;
          if (!ToScreen(app,a,p) || !ToScreen(app,b,q)) continue;
          auto d=ImLineClosestPoint(p,q,io.MousePos);
          if (ImLengthSqr(ImVec2(d.x-io.MousePos.x,d.y-io.MousePos.y))<25.f) {
            float w=std::sqrt(ImLengthSqr(ImVec2(d.x-p.x,d.y-p.y))/
                    std::max(.00001f,ImLengthSqr(ImVec2(q.x-p.x,q.y-p.y))));
            auto forward=app.camera.Forward();
            if (app.camera.Orthographic()) hits.push_back({glm::dot(glm::mix(a,b,w)-ro,forward),key});
            else {
              float z=glm::mix(1.f/glm::dot(a-ro,forward),1.f/glm::dot(b-ro,forward),w);
              hits.push_back({1.f/(z*glm::dot(rd,forward)),key});
            }
          }
        }
      };
      for (auto& z:app.scene.render.reflectionProbes) volume({Kind::Reflection,z.id},ToMatrix(z.transform));
      for (auto& z:app.scene.render.fogZones) volume({Kind::Fog,z.id},ToMatrix(z.transform));
      for (const auto& a:app.scene.actors) if (a.enabled) {
        const auto* asset=FindActorAsset(app.actorAssets,a.asset);
        if (!asset) continue;
        for (int i=0;i<int(asset->components.size());i++)
          if (auto* part=std::get_if<MeshPart>(&asset->components[i]);part && part->triggerBox)
            volume({Kind::Actor,a.id},ToMatrix(a.transform)*PartTransform(asset->components,i));
      }
    }
    std::sort(hits.begin(),hits.end());
    candidates_.clear();
    for (auto& [distance,key]:hits)
      if (CanSelectLevel(app,key) && std::find(candidates_.begin(),candidates_.end(),key)==candidates_.end()) candidates_.push_back(key);
    hover_=candidates_.empty()?LevelKey{}:candidates_.front();
  }
  if (cycle && !candidates_.empty()) {
    auto i=std::find(candidates_.begin(),candidates_.end(),selected_.Primary());
    hover_=i==candidates_.end() || ++i==candidates_.end() ? candidates_.front() : *i;
    SelectLevel(app,hover_);
  }
  if (hover_ && !CanSelectLevel(app,hover_)) {hover_={};pickDirty_=true;}
  if (hover_) {
    Highlight(app,hover_,true);
    if (!ImGui::IsMouseDown(0)) items.Visit([&](LevelKey k,const auto& x){
      if (k==hover_) ImGui::SetTooltip("%s%s",x.name.c_str(),candidates_.size()>1?"  [Tab]":"");
    });
  }
  if (click) {
    if (carver_.bevelMode_ && hover_ && hover_==selected_.Primary()) return;
    marquee_=!hover_ || io.KeyShift;
    marqueeStart_=io.MousePos;
    SelectLevel(app,hover_,io.KeyShift,io.KeyCtrl);
    if (ImGui::IsMouseDoubleClicked(0)) {
      if (hover_.kind==Kind::Actor) openActor=hover_.id;
    }
  }
}
