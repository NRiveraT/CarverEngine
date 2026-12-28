// Water as a thing of the level. The Water tool puts it down: a click fills the hollow under the pointer or lays a
// pond on open ground, a drag draws its size, a sea rises to the place that was clicked. Dots move its sides or
// center, squares resize corners and the arrow sets the level. Included inside namespace cave.
namespace {
// Values that belong together. Where the water is stays as it was.
struct WaterKind {
  const char* name;
  float waveHeight,choppiness,clarity;
  glm::vec3 color;
  float foam;
  void Set(WaterBody& body) const {
    body.waveHeight=waveHeight;
    body.waveLength=0;
    body.choppiness=choppiness;
    body.clarity=clarity;
    body.color.rgb=color;
    body.foam=foam;
  }
  bool Is(const WaterBody& body) const {
    return body.waveHeight==waveHeight && body.waveLength==0 && body.choppiness==choppiness && body.clarity==clarity &&
           body.color.rgb==color && body.foam==foam;
  }
};
constexpr WaterKind waterKinds[]={
  {"Still pool",.012f,.8f,9,{.010f,.055f,.060f},1},
  {"Calm lake",.05f,.9f,5,{.012f,.050f,.052f},1},
  {"Open sea",.55f,1,6,{.012f,.060f,.078f},1},
  {"Rough sea",2.4f,1.15f,4,{.012f,.045f,.055f},1.2f},
  {"Muddy water",.03f,.8f,.7f,{.105f,.075f,.038f},.8f},
};
constexpr int waterKindCount=int(std::size(waterKinds));

// Where a ray meets a height, at most so far along it.
std::optional<glm::vec3> AtHeight(glm::vec3 ro,glm::vec3 rd,float height,float reach)
{
  if (std::abs(rd.y)<1e-5f) return {};
  const float t=(height-ro.y)/rd.y;
  if (t<=0 || t>reach) return {};
  return ro+t*rd;
}

// How far along a ray it meets the surface of a water at rest.
std::optional<float> WaterHit(const WaterBody& body,glm::vec3 ro,glm::vec3 rd,float reach)
{
  const auto at=AtHeight(ro,rd,body.position.y,reach);
  if (!at || !body.enabled || !body.Covers({at->x,at->z})) return {};
  return glm::distance(ro,*at);
}

// Its outline as a box without height, for what picks and draws boxes.
glm::mat4 WaterBox(const WaterBody& body)
{
  return {glm::vec4(body.size.x*body.Axis(0),0),glm::vec4(0),glm::vec4(body.size.y*body.Axis(1),0),glm::vec4(body.position,1)};
}
}  // namespace

bool WaterKindCombo(const char* label,WaterBody& body)
{
  const WaterKind* now=nullptr;
  for (const auto& kind:waterKinds) if (kind.Is(body)) now=&kind;
  if (!ImGui::BeginCombo(label,now ? now->name : "Own values")) return false;
  bool set=false;
  for (const auto& kind:waterKinds) if (ImGui::Selectable(kind.name,&kind==now)) {
    kind.Set(body);
    set=true;
  }
  ImGui::EndCombo();
  return set;
}

void WaterKindCombo(const char* label,int& kind)
{
  kind=std::clamp(kind,0,waterKindCount-1);
  if (!ImGui::BeginCombo(label,waterKinds[kind].name)) return;
  for (int i=0;i<waterKindCount;++i) if (ImGui::Selectable(waterKinds[i].name,i==kind)) kind=i;
  ImGui::EndCombo();
}

WaterBody* LiveEditor::SelectedWater(App& app)
{
  return selection_.kind==Kind::Water ? app.scene.render.water.Find(selection_.id) : nullptr;
}

// The ground as the water search asks for it: everything that stands still and collides, as Play has it.
WaterGround LiveEditor::LevelGround(App& app)
{
  app.UpdateCollision();
  return CollidingGround(app.physics);
}

// Where a water is held: its middle. A sea has none: it is held where it was picked, and by the middle of the view
// once that place is out of sight.
glm::vec3 LiveEditor::WaterHandle(App& app,const WaterBody& body)
{
  if (!body.Endless()) return body.position;
  const float level=body.position.y;
  const glm::vec4& view=app.viewRect;
  const auto fresh=[&](bool pointer) {
    const auto aim=[&](glm::vec2 pixels) {
      glm::vec3 ro,rd;
      app.RayAtPixels(pixels,ro,rd);
      return AtHeight(ro,rd,level,200);
    };
    auto at=pointer && app.CursorInView() ? aim(app.input.mousePixels) : std::nullopt;
    if (!at) at=aim({view.x+.5f*view.z,view.y+.5f*view.w});
    // The view does not look at its surface: ahead of the eye then.
    const glm::vec3 eye=app.camera.Eye(),ahead=app.camera.Forward();
    return at ? *at : glm::vec3(eye.x+20*ahead.x,level,eye.z+20*ahead.z);
  };
  if (selection_!=LevelKey{Kind::Water,body.id}) return fresh(false);
  glm::vec2 pixel;
  const bool seen=seaHeld_==body.id && app.WorldToPixels(body.position+seaOffset_,pixel) &&
                  pixel.x>view.x+.05f*view.z && pixel.x<view.x+.95f*view.z && pixel.y>view.y+.15f*view.w && pixel.y<view.y+.95f*view.w;
  if (seaHeld_!=body.id || (!seen && drag_.axis<0 && !levelDrag_.active && !ImGui::IsMouseDown(0))) {
    const glm::vec3 at=fresh(seaHeld_!=body.id);
    seaOffset_={at.x-body.position.x,0,at.z-body.position.z};
    seaHeld_=body.id;
  }
  return body.position+seaOffset_;
}

// The Water tool, every frame while it aims. `at` is where it aims without ground under the pointer, and with
// `exact` (a workplane was laid out) also with it.
void LiveEditor::PlaceWater(App& app,glm::vec3 ro,glm::vec3 rd,glm::vec3 at,bool exact,bool click)
{
  const bool sea=app.placing=="scene.water.sea";
  auto& ghost=waterGhost_;
  auto& bodies=app.scene.render.water.bodies;
  const float reach=app.camera.farZ;
  if (!layingFootprint_) {
    // The search reads the ground that collides, so the place is looked for on it too.
    const WaterGround ground=LevelGround(app);
    if (RayHit hit; !exact && app.physics.Raycast(ro,rd,reach,hit,true)) at=hit.position;
    const bool moved=sea!=ghost.sea || glm::distance(at,ghost.place)>.05f;
    if (click || app.placeNow || (moved && ImGui::GetTime()>=ghost.next)) {
      ghost.place=at;
      ghost.sea=sea;
      ghost.next=ImGui::GetTime()+.1;
      WaterSpotRules rules;
      // A pond on open ground is as wide as it takes to see it from here.
      const float away=app.camera.Orthographic() ? app.camera.orthoHeight : glm::distance(app.camera.position,at);
      rules.pond=std::clamp(std::round(.5f*away),4.f,40.f);
      ghost.spot=sea ? WaterSpot{at,glm::vec2(0),false} : FindWaterSpot(at,ground,rules);
    }
  }
  const float level=ghost.spot.middle.y;
  glm::vec3 middle=ghost.spot.middle;
  glm::vec2 size=ghost.spot.size;
  // Water of the same level that is there already: a second one on top of it would only flicker.
  if (!layingFootprint_ && std::any_of(bodies.begin(),bodies.end(),[&](const WaterBody& b) {
        return b.enabled && std::abs(b.position.y-level)<.02f && b.Covers({middle.x,middle.z});})) {
    if (app.CursorInView() && !ImGui::GetIO().WantCaptureMouse) cursorNote_="Water of this level is here already";
    if (app.placeNow) {
      status_="Water of this level is there already.";
      FinishPlacing(app);
    }
    return;
  }
  bool put=app.placeNow;
  if (click) {
    // The button is down: from now on Esc takes it back.
    layingFootprint_=true;
    const auto press=AtHeight(ro,rd,level,reach);
    ghost.press=press ? *press : middle;
  }
  if (layingFootprint_) {
    app.clickConsumed=true;
    const ImVec2 pulled=ImGui::GetMouseDragDelta(0);
    const auto end=AtHeight(ro,rd,level,reach);
    if (!sea && end && (pulled.x!=0 || pulled.y!=0)) {
      const glm::vec2 span(SnapMove(app,end->x-ghost.press.x),SnapMove(app,end->z-ghost.press.z));
      size=glm::clamp(glm::abs(span),glm::vec2(minWaterSpan),glm::vec2(maxWaterSpan));
      const auto step=glm::sign(span)*size;
      middle=ghost.press+.5f*glm::vec3(step.x,0,step.y);
    }
    if (!ImGui::IsMouseDown(0)) {
      layingFootprint_=false;
      put=true;
    }
  }
  WaterBody water;
  waterKinds[std::clamp(waterKind_[sea],0,waterKindCount-1)].Set(water);
  water.position=glm::round(100.f*middle)/100.f;
  water.size=sea ? glm::vec2(0) : glm::round(100.f*size)/100.f;
  if (!put) {
    // Shown as the water it will be, and its whole outline: the ground hides the part that lies in it.
    water.id=~0u;
    app.waterPreview=water;
    Im3d::PushColor(Im3d::Color(1,.85f,.3f,.9f));
    Im3d::PushSize(Px(2.f));
    Im3d::BeginLineLoop();
    for (const glm::vec3& corner:water.Corners()) Im3d::Vertex(I3(corner));
    Im3d::End();
    Im3d::PopSize();
    Im3d::PopColor();
    return;
  }
  water.id=app.scene.NewId();
  water.name=sea ? "Sea" : "Water";
  for (int n=2;std::any_of(bodies.begin(),bodies.end(),[&](const WaterBody& b) {return b.name==water.name;});++n)
    water.name=std::string(sea ? "Sea " : "Water ")+std::to_string(n);
  bodies.push_back(water);
  selection_={Kind::Water,water.id};
  app.focusOwner=this;
  ghost.place=glm::vec3(1e30f);
  char text[160];
  if (sea) std::snprintf(text,sizeof(text),"%s stands at %.2f m. Everything below that is under water.",water.name.c_str(),water.position.y);
  else if (size!=ghost.spot.size)
    std::snprintf(text,sizeof(text),"%s lies at %.2f m, %.1f by %.1f m.",water.name.c_str(),water.position.y,water.size.x,water.size.y);
  else if (ghost.spot.hollow) std::snprintf(text,sizeof(text),"%s fills the hollow up to %.2f m.",water.name.c_str(),water.position.y);
  else std::snprintf(text,sizeof(text),"No hollow holds water here: %s is a pond of %.0f m on open ground.",water.name.c_str(),water.size.x);
  status_=text;
  FinishPlacing(app);
}

// Water stays horizontal even when turned. Edges and corners resize along
// its local axes. The center moves in world XZ and the arrow changes level.
void LiveEditor::WaterDots(App& app,WaterBody& body)
{
  if (app.focusOwner!=this) {
    drag_={};
    return;
  }
  if (drag_.axis>=0 && drag_.waterId!=body.id) drag_={};
  const ImGuiIO& io=ImGui::GetIO();
  const auto planeHit=[&](bool corner) -> std::optional<glm::vec3> {
    glm::vec3 ro,rd;
    app.CursorRay(ro,rd);
    if (corner && std::abs(rd.y)<.05f) return {};
    return AtHeight(ro,rd,body.position.y,app.camera.farZ);
  };
  const char* issue=nullptr;
  if (drag_.axis>=0) {
    app.clickConsumed=true;
    const glm::vec2 size(drag_.size.x,drag_.size.z);
    if (drag_.axis==FaceDrag::waterMove || drag_.axis==FaceDrag::waterCorner) {
      const bool corner=drag_.axis==FaceDrag::waterCorner;
      if (const auto at=planeHit(corner)) {
        const glm::vec3 way=*at-drag_.mouse.origin;
        if (!corner) {
          body.position=drag_.center+glm::vec3(SnapMove(app,way.x),0,SnapMove(app,way.z));
        } else {
          const auto x=body.Axis(0),z=body.Axis(1);
          const auto grip=drag_.center+.5f*(drag_.corner.x*size.x*x+drag_.corner.y*size.y*z);
          auto target=grip+way;
          const bool snapped=PrecisionSnap(app,target);
          const auto delta=snapped ? target-grip : way;
          glm::vec2 step(glm::dot(delta,x),glm::dot(delta,z));
          if (!snapped) step={SnapMove(app,step.x),SnapMove(app,step.y)};
          ResizeWater(body,drag_.center,size,drag_.corner,step,drag_.mirrored);
        }
      } else issue="View the water from above or below to drag in the XZ plane.";
    } else {
      const auto along=drag_.mouse.dir,start=drag_.mouse.origin;
      const float travel=drag_.mouse.Travel(app);
      glm::vec3 target=start+along*travel;
      const float step=PrecisionSnap(app,target,along) ? glm::dot(target-start,along) : SnapMove(app,travel);
      if (drag_.axis==1) body.position.y=drag_.center.y+step;
      else {
        const glm::vec2 side=drag_.axis==0 ? glm::vec2(drag_.sign,0) : glm::vec2(0,drag_.sign);
        ResizeWater(body,drag_.center,size,side,side*step,drag_.mirrored);
      }
    }
    if (!ImGui::IsMouseDown(0)) drag_={};
  }

  // Resolve one closest grip before handling the press. A small or distant
  // pool can put several grips under the same pixel.
  struct Grip {
    ImVec2 pixel;
    int axis;
    glm::vec2 sides;
    const char* label;
  };
  std::array<Grip,10> grips; // four sides, four corners, center and level
  int count=0;
  auto* list=ImGui::GetBackgroundDrawList();
  const float radius=ImGui::GetFontSize()*.4f;
  const auto held=WaterHandle(app,body);
  if (!body.Endless()) {
    for (int x=-1;x<=1;++x) for (int z=-1;z<=1;++z) {
      if (!x && !z) continue;
      const glm::vec2 sides(x,z);
      const auto at=held+.5f*(sides.x*body.size.x*body.Axis(0)+sides.y*body.size.y*body.Axis(1));
      ImVec2 pixel;
      if (!ToScreen(app,at,pixel)) continue;
      const int axis=x && z ? FaceDrag::waterCorner : x ? 0 : 2;
      grips[count++]={pixel,axis,sides,axis==0 ? "Width X" : axis==2 ? "Length Z" : "Resize X and Z"};
    }
  }
  ImVec2 middle;
  constexpr ImU32 dark=IM_COL32(10,16,20,240),gold=IM_COL32(255,191,60,255);
  if (ToScreen(app,held,middle)) {
    ImVec2 above(middle.x,middle.y-7.3f*radius);
    // The far edge can project directly onto the arrow. Keep both reachable.
    for (int i=0;i<count;++i) {
      const auto p=grips[i].pixel;
      if (std::abs(p.x-above.x)<3*radius && std::abs(p.y-above.y)<4*radius)
        above.y=p.y-4*radius;
    }
    list->AddLine(middle,above,dark,3.5f);
    list->AddLine(middle,above,gold,1.5f);
    if (body.Endless()) list->AddCircleFilled(middle,radius*.5f,gold);
    else grips[count++]={middle,FaceDrag::waterMove,{},"Move on X and Z"};
    grips[count++]={above,1,{},"Raise or lower water"};
  }
  int hover=-1;
  if (app.CursorInView() && !io.WantCaptureMouse && !app.clickConsumed && drag_.axis<0 && !io.KeyCtrl) {
    float best=radius*1.8f;
    for (int i=0;i<count;++i) {
      auto p=grips[i].pixel;
      const float distance=std::hypot(p.x-io.MousePos.x,p.y-io.MousePos.y);
      if (distance<=best) {hover=i;best=distance;}
    }
  }
  for (int i=0;i<count;++i) {
    const auto& grip=grips[i];
    const auto p=grip.pixel;
    const float r=radius*(hover==i ? 1.24f : 1.f);
    const ImU32 fill=hover==i ? IM_COL32_WHITE :
      grip.axis==0 ? IM_COL32(255,126,110,255) : grip.axis==2 ? IM_COL32(113,187,255,255) :
      grip.axis==1 ? IM_COL32(145,230,119,255) : grip.axis==FaceDrag::waterCorner ? IM_COL32(95,237,211,255) : gold;
    if (grip.axis==FaceDrag::waterCorner) {
      const auto square=[&](float w,ImU32 color){list->AddRectFilled({p.x-w,p.y-w},{p.x+w,p.y+w},color,1);};
      square(r+1.5f,dark);square(r,fill);square(.42f*r,dark);
    } else if (grip.axis==1) {
      for (const float way:{-1.f,1.f}) {
        const ImVec2 tip(p.x,p.y+way*2*r),a(p.x-r,p.y+way*2),b(p.x+r,p.y+way*2);
        list->AddTriangleFilled(tip,a,b,fill);
        list->AddTriangle(tip,a,b,dark);
      }
    } else {
      list->AddCircleFilled(p,r+1.5f,dark);
      list->AddCircleFilled(p,r,fill);
    }
  }
  if (hover>=0 && ImGui::IsMouseClicked(0)) {
    const auto& g=grips[hover];
    app.clickConsumed=true;
    const bool corner=g.axis==FaceDrag::waterCorner;
    const float sign=g.axis==0 ? g.sides.x : g.axis==2 ? g.sides.y : 1.f;
    const glm::vec3 size(body.size.x,0,body.size.y);
    if (corner || g.axis==FaceDrag::waterMove) {
      if (const auto at=planeHit(corner)) {
        drag_={g.axis,sign,io.KeyAlt,{},body.position,size,g.sides,body.id};
        drag_.mouse.origin=*at;
      } else issue="View the water from above or below to drag in the XZ plane.";
    } else {
      const auto out=g.axis==1 ? glm::vec3(0,1,0) : sign*body.Axis(g.axis/2);
      drag_={g.axis,sign,io.KeyAlt,{},body.position,size,{},body.id};
      drag_.mouse.Begin(app,held+.5f*size[g.axis]*out,out);
    }
  }
  if (issue) ImGui::SetTooltip("%s",issue);
  else if (drag_.axis==1) ImGui::SetTooltip("Level Y  %.3f m",body.position.y);
  else if (drag_.axis==FaceDrag::waterMove)
    ImGui::SetTooltip("Center X  %.3f m    Z  %.3f m",body.position.x,body.position.z);
  else if (drag_.axis>=0) {
    const bool limited=glm::any(glm::lessThanEqual(body.size,glm::vec2(minWaterSpan))) ||
                       glm::any(glm::greaterThanEqual(body.size,glm::vec2(maxWaterSpan)));
    ImGui::SetTooltip("X  %.3f m    Z  %.3f m\n%s%s",body.size.x,body.size.y,
      drag_.mirrored ? "Center fixed" : "Opposite side fixed",limited ? "\nAt size limit" : "");
  } else if (hover>=0) {
    const auto& g=grips[hover];
    ImGui::SetTooltip("%s%s",g.label,g.axis==1 || g.axis==FaceDrag::waterMove ? "" : "\nAlt-drag to keep the center fixed");
  }
}

// Everything about one water. What matters most stands on top, the rest is folded.
void LiveEditor::WaterDetails(App& app,WaterBody& body)
{
  ImGui::TextUnformatted(ICON_LC_WAVES);
  ImGui::SameLine();
  ImGui::TextUnformatted(body.name.c_str());
  ImGui::Separator();
  inspect::Inspect("name",body.name);
  ImGui::Checkbox(ui::Label("Visible"),&body.enabled);
  ImGui::DragFloat(ui::Label("Water level"),&body.position.y,.02f,0,0,"%.3f m");
  WaterKindCombo(ui::Label("Kind"),body);
  ImGui::SetItemTooltip("Sets its waves and colour. The place and size stay.");
  if (!app.renderer.waterStatus.empty()) ImGui::TextWrapped("%s",app.renderer.waterStatus.c_str());
  if (ImGui::CollapsingHeader("Place and size")) {
    bool endless=body.Endless();
    if (ImGui::Checkbox(ui::Label("No end"),&endless)) {
      // A sea that gets an end keeps the place it is held at as its middle.
      const glm::vec3 held=WaterHandle(app,body);
      body.position={held.x,body.position.y,held.z};
      body.size=glm::vec2(endless ? 0.f : 40.f);
    }
    ImGui::SetItemTooltip("A sea to the horizon. Turn off for a lake or pool with a size.");
    if (!endless) {
      ImGui::DragFloat(ui::Label("Middle X"),&body.position.x,.05f,0,0,"%.2f m");
      ImGui::DragFloat(ui::Label("Middle Z"),&body.position.z,.05f,0,0,"%.2f m");
      ImGui::DragFloat(ui::Label("Width X"),&body.size.x,.05f,minWaterSpan,maxWaterSpan,"%.3f m",ImGuiSliderFlags_AlwaysClamp);
      ImGui::DragFloat(ui::Label("Length Z"),&body.size.y,.05f,minWaterSpan,maxWaterSpan,"%.3f m",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SliderFloat(ui::Label("Turn"),&body.turnDeg,-180,180,"%.0f deg");
      if (ImGui::Button("Fit to the shore")) {
        const auto shore=FindShore(body.position,body.turnDeg,LevelGround(app));
        if (!shore) status_="The middle of "+body.name+" is not over ground that lies under it. Move it over its water first.";
        else if (!shore->hollow) status_="Nothing holds "+body.name+" within 128 m of its middle. Size it by hand.";
        else {
          body.position=glm::round(100.f*shore->middle)/100.f;
          body.size=glm::max(glm::round(100.f*shore->size)/100.f,glm::vec2(minWaterSpan));
          status_=body.name+" reaches as far as the ground holds it.";
        }
      }
      ImGui::SetItemTooltip("Makes it as wide as the hollow it stands in, at its level.\nThe ground hides what lies in it, so a little too large does no harm.");
    }
  }
  if (ImGui::CollapsingHeader("Waves")) {
    ImGui::SliderFloat(ui::Label("Wave height"),&body.waveHeight,0,12,"%.3f m",ImGuiSliderFlags_AlwaysClamp|ImGuiSliderFlags_Logarithmic);
    ImGui::SetItemTooltip("From trough to crest. From 0.04 m on, waves break at the shore.");
    ImGui::SliderFloat(ui::Label("Wave length"),&body.waveLength,0,400,body.waveLength>0 ? "%.1f m" : "From height",ImGuiSliderFlags_AlwaysClamp|ImGuiSliderFlags_Logarithmic);
    ImGui::SliderFloat(ui::Label("Sharp crests"),&body.choppiness,0,1.5f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
    ImGui::SliderFloat(ui::Label("Foam"),&body.foam,0,3,"%.2f",ImGuiSliderFlags_AlwaysClamp);
    ImGui::TextDisabled("Where the waves run to is set for all water, in World Settings.");
  }
  if (ImGui::CollapsingHeader("Colour")) {
    ImGui::SliderFloat(ui::Label("Clear for"),&body.clarity,.05f,60,"%.2f m",ImGuiSliderFlags_AlwaysClamp|ImGuiSliderFlags_Logarithmic);
    ImGui::SetItemTooltip("How far one can look into the water. Small values are mud.");
    ImGui::ColorEdit3(ui::Label("Deep colour"),&body.color.rgb.x,ImGuiColorEditFlags_Float);
  }
  ImGui::Spacing();
  if (ImGui::Button("Remove water")) DeleteSelection(app);
}

// What all water of the level shares. The water itself is put down with the Water tool.
void LiveEditor::WaterSettings(App& app)
{
  if (!ImGui::CollapsingHeader(ICON_LC_WAVES "  Water")) return;
  auto& water=app.scene.render.water;
  ImGui::PushID("water");
  ImGui::SliderFloat(ui::Label("Waves run towards"),&water.windDeg,-180,180,"%.0f deg");
  ImGui::SetItemTooltip("Of all water in the level. 0 is +Z, 90 is +X.");
  if (!water.bodies.empty() && !app.renderer.waterStatus.empty()) ImGui::TextWrapped("%s",app.renderer.waterStatus.c_str());
  ImGui::TextWrapped("Water is put down with the Water tool and moved like everything else in the level. Its own values are in Details.");
  if (ImGui::Button("Water tool")) SetTool(app,EditTool::Water);
  ImGui::PopID();
}
