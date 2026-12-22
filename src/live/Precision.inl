// Included by BlockTool.cpp inside namespace cave. No mesh copies or retained
// element pointers. One query serves placement, measurement and handle drags.
namespace {
constexpr ImU32 precisionColor = IM_COL32(95, 237, 211, 255);

bool PrecisionBox(glm::vec3 ro, glm::vec3 rd, glm::vec3 lo, glm::vec3 hi, float end)
{
  float begin = 0;
  for (int j=0; j<3; ++j) {
    if (std::abs(rd[j]) < 1e-10f) {
      if (ro[j]<lo[j] || ro[j]>hi[j]) return false;
      continue;
    }
    const float a=(lo[j]-ro[j])/rd[j], b=(hi[j]-ro[j])/rd[j];
    begin=std::max(begin,std::min(a,b));
    end=std::min(end,std::max(a,b));
    if (end<begin) return false;
  }
  return true;
}

void PrecisionMark(const App& app, glm::vec3 p)
{
  glm::vec2 pixel;
  if (!app.WorldToPixels(p,pixel)) return;
  const auto vp=app.viewRect;
  if(pixel.x<vp.x || pixel.y<vp.y || pixel.x>vp.x+vp.z || pixel.y>vp.y+vp.w) return;
  auto* list=ImGui::GetForegroundDrawList();
  list->AddCircle(Screen(pixel),6,IM_COL32_BLACK,16,4.f);
  list->AddCircle(Screen(pixel),6,precisionColor,16,2.f);
}

// Join a pair of triangles only when they demonstrably form one rectangle.
// Otherwise the visible triangle is the face. Never snap to a pre-cut box or
// through a cutout. Bound the adjacency search on large imported meshes.
int PrecisionFace(const MeshData& mesh, size_t triangle, const glm::mat4& world, glm::vec3 (&p)[4])
{
  auto vertex=[&](size_t i) {return glm::vec3(world*glm::vec4(mesh.vertices[mesh.indices[i]].position,1.f));};
  for (int j=0;j<3;++j) p[j]=vertex(triangle+j);
  if (mesh.indices.size()>3*4096) return 3;
  for (int j=0;j<3;++j) {
    const auto a=p[j], b=p[(j+1)%3], c=p[(j+2)%3];
    const float ab=glm::length(b-a), ac=glm::length(c-a);
    if (std::abs(glm::dot(b-a,c-a))>1e-5f*ab*ac) continue;
    const auto d=b+c-a;
    const float epsilon=1.e-5f*std::min(ab,ac);
    for (size_t i=0;i+2<mesh.indices.size();i+=3) {
      if (i==triangle) continue;
      unsigned found=0;
      for (int k=0;k<3;++k) {
        const auto v=vertex(i+k);
        if (glm::distance(v,b)<=epsilon) found|=1;
        if (glm::distance(v,c)<=epsilon) found|=2;
        if (glm::distance(v,d)<=epsilon) found|=4;
        if (!found) break;
      }
      if (found==7) { p[0]=a; p[1]=b; p[2]=d; p[3]=c; return 4; }
    }
    break;
  }
  return 3;
}
} // namespace

bool LiveEditor::PrecisionTarget(App& app, glm::vec3 ro, glm::vec3 rd, glm::vec3& point,
                                 glm::vec3& normal, bool skipEdited)
{
  const auto geometry=app.scene.Geometry();
  const auto sdf=carver_.mesher_.LastSdf();
  const MeshData* hit=nullptr;
  size_t index=0;
  glm::mat4 transform(1);
  float distance=app.camera.farZ;
  const bool skipRock=skipEdited && sdf && std::any_of(selected_.keys.begin(),selected_.keys.end(),[](LevelKey key) {
    return key.kind==Kind::Shape || key.kind==Kind::Chamber || key.kind==Kind::Passage;
  });
  auto scan=[&](const MeshData& mesh, const glm::mat4& world, glm::vec3 origin, glm::vec3 ray,
                size_t first, size_t end, bool rock) {
    for (size_t i=first;i+2<end;i+=3) {
      auto v=[&](size_t j) { return mesh.vertices[mesh.indices[i+j]].position; };
      glm::vec2 uv;
      float t=0;
      if (!glm::intersectRayTriangle(origin,ray,v(0),v(1),v(2),uv,t) || !(t>0 && t<distance)) continue;
      if (rock && sdf) {
        const auto id=sdf->ElementAt(ro+rd*t);
        const auto* shape=carver_.layout_.FindShape(id);
        const auto kind=shape?Kind::Shape:carver_.layout_.FindChamber(id)?Kind::Chamber:Kind::Passage;
        if (id && (app.EditorHidden({kind,id}) || (skipRock && selected_.Has({kind,id})) ||
                   (shape && !shape->layer.visible))) continue;
      }
      hit=&mesh;
      index=i;
      distance=t;
      transform=world;
    }
  };
  for (const auto& object:app.scene.objects) {
    if (app.EditorHidden({Kind::Object,object.id})) continue;
    if (skipEdited && (selected_.Has({Kind::Object,object.id}) || (app.focusOwner==this && selection_==LevelKey{Kind::Object,object.id}))) continue;
    if (object.brushType!=BrushType::Standalone) {
      auto it=geometry->surfaces.find(object.id);
      if (it!=geometry->surfaces.end() && it->second)
        scan(*it->second,glm::mat4(1),ro,rd,0,it->second->indices.size(),false);
      continue;
    }
    if (glm::any(glm::lessThan(glm::abs(object.transform.scale),glm::vec3(1.e-6f)))) continue;
    const auto world=ToMatrix(object.transform), inverse=glm::inverse(world);
    const glm::vec3 origin(inverse*glm::vec4(ro,1)), ray(inverse*glm::vec4(rd,0));
    const auto* asset=object.model.empty()?nullptr:FindModel(app.scene,object.model);
    const auto* mesh=asset?asset->Geometry():object.model.empty()?&UnitMesh(object.shape):nullptr;
    if (!mesh) continue;
    size_t first=0;
    if (asset) for (const auto& slot:asset->slots) {
      if (slot.count%3 || slot.count>mesh->indices.size()-first) break;
      if (slot.lo==slot.hi || PrecisionBox(origin,ray,slot.lo,slot.hi,distance))
        scan(*mesh,world,origin,ray,first,first+slot.count,false);
      first+=slot.count;
    }
    scan(*mesh,world,origin,ray,first,mesh->indices.size(),false);
  }
  const float voxel=carver_.builtLayout_.params.voxelSize;
  if (!app.EditorRockHidden()) for (const auto& [key,chunk]:carver_.mesher_.Chunks()) {
    const auto bounds=carver::ChunkBounds(key,voxel);
    // Surface nets keep one layer of shared border cells.
    if (!PrecisionBox(ro,rd,bounds.min-2*voxel,bounds.max+2*voxel,distance)) continue;
    scan(chunk.mesh,glm::mat4(1),ro,rd,0,chunk.mesh.indices.size(),true);
  }
  if (!hit) return false;
  glm::vec3 p[4];
  const int mode=app.view.snap!=ImGui::GetIO().KeyCtrl?precision_.target:int(PrecisionState::Grid);
  const bool features=mode!=PrecisionState::Grid && mode!=PrecisionState::Surface;
  int count=3;
  if (features || precision_.tool==PrecisionState::PickPlane) count=PrecisionFace(*hit,index,transform,p);
  else for (int i=0;i<3;++i) p[i]=glm::vec3(transform*glm::vec4(hit->vertices[hit->indices[index+i]].position,1));
  const auto cross=glm::cross(p[1]-p[0],p[2]-p[0]);
  if (!(glm::length(cross)>1.e-10f)) return false;
  normal=glm::normalize(cross);
  if (glm::dot(normal,rd)>0) normal=-normal;
  if (precision_.tool==PrecisionState::PickPlane && ImGui::IsMouseClicked(0) && !app.clickConsumed) {
    precision_.pinCount=count;
    std::copy_n(p,count,precision_.pinned);
  }
  const auto surface=ro+distance*rd;
  point=surface;
  if (mode==PrecisionState::Face) {
    point={};
    for (int i=0;i<count;++i) point+=p[i];
    point/=float(count);
  } else if (features) {
    float best=1e30f;
    for (int i=0;i<count;++i) {
      const auto a=p[i], d=p[(i+1)%count]-a;
      const float u=mode==PrecisionState::VertexPoint ? 0.f : mode==PrecisionState::Midpoint ? .5f :
        glm::clamp(glm::dot(surface-a,d)/std::max(1e-20f,glm::dot(d,d)),0.f,1.f);
      const auto q=a+u*d;
      const float error=glm::distance(q,surface);
      if (error<best) {point=q; best=error;}
    }
  }
  return true;
}

glm::mat3 LiveEditor::WorkAxes(const App& app) const
{
  if (!precision_.plane && app.camera.Orthographic())
    return glm::mat3(app.camera.Right(),-app.camera.Forward(),-app.camera.Up());
  return precision_.axes;
}

bool LiveEditor::WorkPoint(const App& app, glm::vec3 ro, glm::vec3 rd, glm::vec3& point) const
{
  const auto& camera=app.camera;
  if (!precision_.plane && !camera.Orthographic()) return false;
  const auto basis=WorkAxes(app);
  // Orthographic panning must never move the grid in its own plane.
  const auto anchor=precision_.plane ? precision_.origin :
    basis[1]*glm::dot(basis[1],camera.sectionEnabled?camera.Eye():camera.orthoCenter);
  const float denom=glm::dot(rd,basis[1]);
  if (std::abs(denom)<1.e-5f) return false;
  const float t=glm::dot(anchor-ro,basis[1])/denom;
  if (!(t>=-1.e-4f && t<=camera.farZ)) return false;
  const auto delta=(ro+rd*t)-anchor;
  point=anchor+basis[0]*Snap(app,glm::dot(basis[0],delta))+basis[2]*Snap(app,glm::dot(basis[2],delta));
  return true;
}

bool LiveEditor::PrecisionPlacement(App& app, glm::vec3 ro, glm::vec3 rd, glm::vec3& at)
{
  if (precision_.numeric && app.placeNow && app.placing==precision_.numericItem) {
    at=precision_.position;
    return true;
  }
  glm::vec3 normal;
  if (precision_.target!=PrecisionState::Grid && app.view.snap!=ImGui::GetIO().KeyCtrl &&
      PrecisionTarget(app,ro,rd,at,normal,false)) {
    PrecisionMark(app,at);
    return true;
  }
  return WorkPoint(app,ro,rd,at);
}

bool LiveEditor::PrecisionSnap(App& app, glm::vec3& world, glm::vec3 axis)
{
  if (precision_.target==PrecisionState::Grid || app.view.snap==ImGui::GetIO().KeyCtrl || !app.CursorInView()) return false;
  glm::vec3 ro,rd,point,normal;
  app.CursorRay(ro,rd);
  if (!PrecisionTarget(app,ro,rd,point,normal,true)) return false;
  const float length2=glm::dot(axis,axis);
  world=length2>1.e-8f ? world+axis*(glm::dot(point-world,axis)/length2) : point;
  PrecisionMark(app,point);
  return true;
}

bool LiveEditor::PrecisionInput(App& app)
{
  auto& p=precision_;
  const bool active=p.tool!=PrecisionState::None;
  if (!active && !p.count && !(p.showGrid && (p.plane || app.camera.Orthographic()))) return false;
  if (active && (!app.placing.empty() || (!ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Escape)))) {
    p.tool=PrecisionState::None;
    p.count=0;
    return true;
  }

  const auto v=viewRectPoints_;
  auto* list=ImGui::GetForegroundDrawList();
  list->PushClipRect({v.x,v.y+toolbarHeight_},{v.x+v.z,v.y+v.w},true);
  auto line=[&](glm::vec3 a, glm::vec3 b, ImU32 color, float width) {
    glm::vec2 pa,pb;
    if (app.WorldToPixels(a,pa) && app.WorldToPixels(b,pb)) list->AddLine(Screen(pa),Screen(pb),color,width);
  };
  glm::vec3 ro,rd,q{},normal{},grid{};
  app.CursorRay(ro,rd);
  const bool onGrid=WorkPoint(app,ro,rd,grid);
  if (p.showGrid && p.plane==4)
    for (int i=0;i<p.pinCount;++i) line(p.pinned[i],p.pinned[(i+1)%p.pinCount],precisionColor,1.5f);
  if (p.showGrid && onGrid && app.CursorInView()) {
    const auto axes=WorkAxes(app);
    const float step=std::max(.01f,app.view.snapMove);
    // Bound overlay work independently of camera zoom or authored extents.
    const auto anchor=p.plane?p.origin:glm::vec3(0);
    for (int j:{0,2}) {
      const auto edge=axes[j]*step, across=axes[2-j]*step;
      const float index=glm::dot(grid-anchor,axes[j])/step;
      for (int i=-10;i<=10;++i) {
        const float n=std::round(index)+float(i);
        const auto center=grid+edge*(n-index);
        line(center-across*10.f,center+across*10.f,IM_COL32(115,232,220,n==0.f?150:55),1.f);
      }
    }
  }

  bool preview=false;
  const bool picking=p.tool==PrecisionState::PickPlane;
  if (active && app.CursorInView() && !flying_ && !ImGui::GetIO().WantCaptureMouse && !ImGui::IsMouseDown(1)) {
    const bool feature=p.target!=PrecisionState::Grid && app.view.snap!=ImGui::GetIO().KeyCtrl;
    if (picking || feature || !onGrid) preview=PrecisionTarget(app,ro,rd,q,normal,false);
    if (!preview && onGrid && !picking) { q=grid; preview=true; }
    if (preview) {
      PrecisionMark(app,q);
      if (picking) line(q,q+normal*.5f,precisionColor,2.f);
      else p.points[p.count]=q;
    }
    if (ImGui::IsMouseClicked(0) && !app.clickConsumed) {
      app.clickConsumed=true;
      if (preview && picking) {
        const auto ref=std::abs(normal.x)<.95f?glm::vec3(1,0,0):glm::vec3(0,0,-1);
        const auto x=glm::normalize(ref-normal*glm::dot(normal,ref));
        p.axes=glm::mat3(x,normal,glm::cross(x,normal));
        p.origin=q;
        p.plane=4;
        p.tool=PrecisionState::None;
      } else if (preview && (!p.count || glm::distance(p.points[p.count-1],q)>1.e-5f)) {
        if (++p.count==(p.tool==PrecisionState::Angle?3:2)) p.tool=PrecisionState::None;
        preview=false;
      }
    }
  }

  const int count=p.count+int(preview && !picking);
  for (int i=0;i<count;++i) {
    if (i) line(p.points[i-1],p.points[i],precisionColor,2.f);
    if (i<p.count) PrecisionMark(app,p.points[i]);
  }
  auto label=[&](float y,const char* text) {
    const auto size=ImGui::CalcTextSize(text);
    const float x=v.x+12.f;
    list->AddRectFilled({x-5,y-3},{x+size.x+5,y+size.y+3},IM_COL32(11,18,22,226),3.f);
    list->AddText({x,y},precisionColor,text);
  };
  const float bottom=v.y+v.w-ImGui::GetTextLineHeight()-12.f;
  if (p.tool!=PrecisionState::None)
    label(bottom-ImGui::GetTextLineHeight()-10.f,picking?"Pick a face for the workplane   |   Esc to cancel":
      p.tool==PrecisionState::Angle?"Pick three points. The middle point is the corner.   |   Esc to cancel":
      "Pick two points to measure   |   Esc to cancel");
  if (count>=2) {
    char text[200];
    const auto delta=p.points[1]-p.points[0];
    const float run=glm::length(glm::vec2(delta.x,delta.z));
    std::snprintf(text,sizeof(text),"Length %.3f m   |   Height %+.3f m   |   Run %.3f m   |   Slope %+.2f\xc2\xb0",
      glm::length(delta),delta.y,run,glm::degrees(std::atan2(delta.y,run)));
    if (count==3) {
      const auto leg=p.points[2]-p.points[1];
      if (glm::length(leg)>1.e-5f)
        std::snprintf(text,sizeof(text),"Angle %.2f\xc2\xb0   |   Arms %.3f m and %.3f m",
          glm::degrees(std::atan2(glm::length(glm::cross(-delta,leg)),glm::dot(-delta,leg))),glm::length(delta),glm::length(leg));
    }
    label(bottom,text);
  }
  list->PopClipRect();
  return active;
}
