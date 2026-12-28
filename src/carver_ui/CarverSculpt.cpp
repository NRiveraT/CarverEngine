#include "CarverEditor.h"
#include <carver/SurfaceBrush.h>
#include <live/LiveEditor.h>
#include <live/EditorUi.h>
#include <engine/scene/Picking.h>
#include <carver/Shapes.h>
#include <SDL3/SDL_timer.h>
#include <im3d.h>
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <utility>

namespace cave {
using namespace carver;
namespace {
bool VolumeBrush(int tool) { return tool==4 || tool==5; }

SculptLayer* SurfaceLayer(Layout& layout,uint32_t id)
{
  if (!id) return &layout.sculpt;
  if (auto* shape=layout.FindShape(id)) return &shape->sculpt;
  if (auto* chamber=layout.FindChamber(id)) return &chamber->sculpt;
  for (auto& passage:layout.passages) if (passage.id==id) return &passage.sculpt;
  return nullptr;
}

const char* SurfaceName(const Layout& layout,uint32_t id)
{
  if (const auto* shape=layout.FindShape(id)) return shape->name.c_str();
  if (const auto* chamber=layout.FindChamber(id)) return chamber->name.c_str();
  if (const auto* passage=layout.FindPassage(id)) return passage->name.c_str();
  return "World";
}
}

void CarverEditor::ClearSculptPreview()
{
  if (gpu_) for (auto& [key,c]:sculptPreview_) gpu_->DestroyMesh(c.mesh);
  sculptPreview_.clear();
  fullPreview_=false;
}

void CarverEditor::CancelSculpt()
{
  auto& s=sculpt_;
  s.dragging=false;
  s.previewWanted=false;
  s.draft.reset();
  s.layers.clear();
  s.stamps=0;
  ClearSculptPreview();
}

void CarverEditor::PollSculptPreview(App& app)
{
  CaveMesher::Preview result;
  if (!mesher_.PollPreview(result) || !sculpt_.previewWanted) return;
  if (!result.error.empty()) {
    sculpt_.message=result.error;
    return;
  }
  // Keep the previous draw until the complete replacement is ready. An
  // empty mesh intentionally suppresses the old surface of a cut chunk.
  size_t bytes=0;
  for (const auto& c:result.meshes)
    bytes+=c.mesh.vertices.size()*sizeof(Vertex)+c.mesh.indices.size()*sizeof(uint32_t);
  const auto& memory=app.gpu.memory;
  if (bytes && memory.Available() && !memory.FitsOptional(bytes*2+8*MemoryBudget::MiB)) {
    sculpt_.message="Live preview paused for GPU memory. Release to finish.";
    return;
  }
  PaintField field;
  for (const auto& stamp:app.scene.rockPaint) if (!field.Add(stamp)) break;
  decltype(sculptPreview_) next;
  std::vector<const MeshData*> upload;
  std::vector<SculptChunk*> visible;
  for (size_t i=0;i<result.keys.size();++i) {
    auto& c=next[result.keys[i]];
    auto& source=result.meshes[i];
    if (source.mesh.indices.empty()) continue;
    c.palette=source.palette;
    c.runs=c.palette.Active()?std::move(source.terrainSlots):PaintRuns(source.mesh,field,source.terrainSlots);
    upload.push_back(&source.mesh);
    visible.push_back(&c);
  }
  auto meshes=app.gpu.CreateMeshes(upload,false);
  if (app.gpu.UploadFailed()) {
    for (auto& m:meshes) app.gpu.DestroyMesh(m);
    sculpt_.message="Unable to show the latest sculpt preview.";
    return;
  }
  for (size_t i=0;i<meshes.size();++i) visible[i]->mesh=std::move(meshes[i]);
  ClearSculptPreview();
  sculptPreview_=std::move(next);
  fullPreview_=result.full;
}

bool CarverEditor::SculptTool(App& app)
{
  auto& s=sculpt_;
  const auto& tools=kSculptBrushes;
  const bool pinned=precisionEditor_ && precisionEditor_->precision_.plane!=0;
  if (!s.active || scatterPaint_>=0 || app.CurrentMode()!=Mode::Edit || viewportCovered_ || app.gameView ||
      app.actorEditorFocused || !app.placing.empty() || app.EditorRockHidden() || painting || app.options.tileCheck>=0) {
    if (s.dragging) CancelSculpt();
    s.active=false;
    return false;
  }
  const auto& io=ImGui::GetIO();
  const float priorRadius=s.radius;
  if (app.CursorInView() && !io.WantCaptureMouse && app.LevelShortcuts()) ui::BrushResize(s.radius,.1f,32.f);
  // Do not backfill the interval since the last large dab with smaller
  // stamps. The next pointer motion starts a fresh spacing interval.
  if (s.dragging && priorRadius!=s.radius) s.continuous=false;
  const uint32_t selection=app.focusOwner==this && !multi_ ? (shape_?shape_:chamber_?chamber_:passage_) : 0;
  const float pitch=.25f*layout_.params.voxelSize;
  if (s.open) {
  // Beside the level's right edge, clear of the tools and of what is being sculpted.
  const auto vp=app.viewRect;
  const auto fb=io.DisplayFramebufferScale;
  const float unit=ImGui::GetFontSize();
  ImGui::SetNextWindowSize({unit*21,unit*26},ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowPos({(vp.x+vp.z)/fb.x-unit,vp.y/fb.y+unit*4.5f},ImGuiCond_FirstUseEver,{1,0});
  if (ImGui::Begin("Sculpt terrain",&s.open)) {
    ImGui::BeginDisabled(s.dragging);
    ImGui::Combo("Brush",&s.tool,tools,IM_ARRAYSIZE(tools));
    const int activeTool=s.dragging?s.strokeTool:s.tool;
    if (!VolumeBrush(activeTool)) {
      ImGui::RadioButton("Object",&s.space,0);
      ImGui::SetItemTooltip("Move, rotate or scale the object and its detail together.");
      ImGui::SameLine();
      ImGui::RadioButton("World",&s.space,1);
      ImGui::SetItemTooltip("Edit the combined surface across objects. Detail stays in place.");
      const uint32_t id=s.draft?s.draft->id:s.space==1?0:selection;
      if (!id && !s.space) ImGui::TextWrapped("The first surface you touch sets the object for this drag.");
      else if (auto* layer=SurfaceLayer(layout_,id)) {
        ImGui::Text("Target   %s",SurfaceName(layout_,id));
        if (!layer->blocks.empty()) {
          const auto* shape=id?layout_.FindShape(id):nullptr;
          ImGui::BeginDisabled(shape && !shape->Editable());
          ImGui::Checkbox("Apply edits",&layer->enabled);
          ImGui::SetItemTooltip("Turn this target's sculpted detail off or on.");
          ImGui::SameLine();
          if (ImGui::Button("Clear edits")) ImGui::OpenPopup("Clear sculpt edits?");
          ImGui::SetItemTooltip("Remove this target's sculpted detail and free its storage.");
          if (ImGui::BeginPopupModal("Clear sculpt edits?",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("Clear surface edits on %s?",SurfaceName(layout_,id));
            if (ImGui::Button("Clear")) {
              *layer={};
              s.message.clear();
              ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
          }
          ImGui::EndDisabled();
        }
      }
      const size_t used=layout_.SculptBlockCount();
      ImGui::TextDisabled("Surface blocks   %zu / %zu",s.draft?
          SculptLayer::limit-s.blockBudget+s.draft->field.Data().blocks.size():used,SculptLayer::limit);
      ImGui::SetItemTooltip("All surface edits share this storage. Editing an existing block reuses it.");
    } else ImGui::TextWrapped("Fill and Cut create volume shapes.");
    ImGui::DragFloat("Radius",&s.radius,.025f,.1f,32.f,"%.2f m",ImGuiSliderFlags_AlwaysClamp);
    ImGui::SetItemTooltip("Press [ to shrink or ] to grow, even while dragging. Earlier stamps keep their size.");
    ImGui::SliderFloat("Strength",&s.Strength(activeTool),.05f,1.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
    ImGui::SliderFloat("Soft edge",&s.soft,0.f,.8f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
    ImGui::SliderFloat("Spacing",&s.spacing,.2f,1.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
    if (s.tool==6) ImGui::DragFloat("Elevation",&s.target,.05f,-10000,10000,"%.2f m",ImGuiSliderFlags_AlwaysClamp);
    if (s.tool==7) ImGui::TextWrapped("%s",pinned ? "Uses the current workplane." : "The first contact sets the plane for the stroke.");
    if (s.tool==8) ImGui::DragFloat("Step",&s.terrace,.025f,.1f,32.f,"%.2f m",ImGuiSliderFlags_AlwaysClamp);
    if (s.tool==9) ImGui::DragInt("Seed",&s.seed,.5f,0,1000000,"%d",ImGuiSliderFlags_AlwaysClamp);
    if (s.tool==SculptState::kSmooth || (s.dragging && s.strokeTool==SculptState::kSmooth)) {
      ImGui::Combo("Smooth",&s.mode,"All\0Peaks\0Valleys\0");
      ImGui::SliderInt("Passes",&s.iterations,1,12);
      ImGui::SetItemTooltip("More passes remove larger bumps.");
      ImGui::SliderFloat("Preserve shape",&s.preserve,0,1,"%.2f",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SetItemTooltip("Keep more of the original contour while smoothing.");
    }
    if (!VolumeBrush(activeTool)) {
      const auto id=s.draft?s.draft->id:s.space==1?0:selection;
      const auto* layer=SurfaceLayer(layout_,id);
      const float h=layer && !layer->blocks.empty()?layer->spacing:pitch;
      float band=h;
      if (band>0) while (s.radius>6.f*band) band*=2;
      const float cell=band<=pitch?pitch:2.f*pitch;
      ImGui::TextDisabled("Local detail   %.1f cm",100.f*cell);
      ImGui::SetItemTooltip("Small brushes add finer triangles near the stroke. Detail may fall back under memory pressure.");
      if (s.radius<2.f*std::max(h,cell))
        ImGui::TextWrapped("Try a radius of at least %.2f m.",2.f*std::max(h,cell));
    }
    if (VolumeBrush(activeTool) && !layout_.orderedShapes) {
      ImGui::TextWrapped("Fill and Cut use Outliner order. Switching can change existing overlaps.");
      if (ImGui::Button("Use Outliner order")) layout_.EnableShapeOrder();
    }
    ImGui::EndDisabled();
    ImGui::TextWrapped("Drag to sculpt. Shift+drag to smooth. [ and ] change the size.");
    if (s.dragging && !s.draft) ImGui::Text("%s   %zu stamps   %zu left in level",tools[s.strokeTool],s.stamps,s.remaining);
    if (!s.message.empty()) ImGui::TextWrapped("%s",s.message.c_str());
  }
  ImGui::End();
  }
  if (reloaded_) {
    s.active=false;
    if (s.dragging) CancelSculpt();
    return false;
  }
  face_={};
  auto sdf=mesher_.LastSdf();
  if (s.dragging && (s.revision!=layoutRevision_ || requestedRevision_!=layoutRevision_)) {
    CancelSculpt();
    s.message="Terrain changed. Stroke cancelled.";
    return true;
  }
  if (!sdf || (!s.dragging && mesher_.Busy()) || requestedRevision_!=layoutRevision_ || !mesher_.Error().empty()) {
    if (s.dragging) CancelSculpt();
    s.message=mesher_.Error().empty()?"Waiting for the updated surface.":"Fix the terrain error before sculpting.";
    return true;
  }
  if (s.message=="Waiting for the updated surface." || s.message=="Fix the terrain error before sculpting.") s.message.clear();
  // The worker's preview may lag input. Pick the current draft synchronously
  // so the next dab sees all earlier changes, even during one continuous drag.
  auto contact=[&](glm::vec2 pixels,SculptState::Dab& dab) {
    glm::vec3 ro,rd;
    app.RayAtPixels(pixels,ro,rd);
    float t=0,other=0;
    const auto* draft=s.draft.get();
    if (!sdf->Raycast(ro,rd,app.camera.Orthographic()?app.camera.farZ:500.f,t,draft) ||
        (RaycastScene(app.scene,ro,rd,other) && other<t)) return false;
    dab.p=ro+rd*t;
    if (!s.space && (!draft || draft->id)) dab.owner=sdf->ElementAt(dab.p,true,draft);
    if (dab.owner&kOtherSide) dab.owner=0;  // the wall of a hole that a building cut: it belongs to the ground
    if (draft && draft->id && draft->id!=dab.owner) return false;
    const float step=std::max(.001f,layout_.params.voxelSize*.1f);
    glm::vec3 n;
    for (int i=0;i<3;++i) {
      glm::vec3 d(0);
      d[i]=step;
      n[i]=sdf->EvalDraft(dab.p-d,draft)-sdf->EvalDraft(dab.p+d,draft);
    }
    if (!(glm::length(n)>.0001f)) return false;
    dab.n=glm::normalize(n);
    return true;
  };
  SculptState::Dab hit{};
  const auto cursor=app.input.mousePixels;
  const bool visible=app.CursorInView() && !ImGui::GetIO().WantCaptureMouse &&
                     !ImGui::IsMouseDown(1) && contact(cursor,hit);
  // What a stroke could not do is said where it ended, and only there.
  if (s.dragging || ImGui::IsMouseClicked(0)) s.noted=cursor;
  else if (glm::distance(cursor,s.noted)>2.f*ImGui::GetFontSize()*std::max(io.DisplayFramebufferScale.x,1.f)) s.message.clear();
  constexpr const char* inside="The camera is inside the rock. Fly out to sculpt it.";
  if (!visible && !s.dragging && !app.camera.Orthographic() && sdf->Eval(app.camera.position)>0) s.message=inside;
  else if (s.message==inside) s.message.clear();
  if (!visible && !s.dragging && ImGui::IsMouseClicked(0) && app.CursorInView() && !io.WantCaptureMouse && s.message.empty())
    s.message="There is no rock here. Sculpt works on land and caves.";
  if (visible) {
    const auto screen=[](glm::vec3 v){return Im3d::Vec3(v.x,v.y,v.z);};
    Im3d::DrawCircle(screen(hit.p+hit.n*.02f),screen(hit.n),s.radius,48);
  }
  const bool starting=visible && !s.dragging && ImGui::IsMouseClicked(0) && !app.clickConsumed;
  if (starting) {
    app.clickConsumed=true;
    s.strokeTool=ImGui::GetIO().KeyShift?SculptState::kSmooth:s.tool;
    if (VolumeBrush(s.strokeTool)) {
      if (!layout_.orderedShapes) {
        s.message="Enable Outliner order to use Fill or Cut.";
        return true;
      }
      if (!layout_.CanAddBrushes(1,1)) {
        s.message="Level shape limit reached. Remove a volume before drawing.";
        return true;
      }
    } else {
      const auto id=s.space==1?0u:(selection?selection:hit.owner);
      if (!s.space && id!=hit.owner) {  // no owner: the ground that belongs to no object
        s.message="Another thing is selected. Click empty space with Select first.";
        return true;
      }
      if (id) if (const auto* shape=layout_.FindShape(id); shape && (!shape->Editable() || !shape->Active())) {
        s.message="Choose an unlocked, visible object.";
        return true;
      }
      auto* source=SurfaceLayer(layout_,id);
      ShapeFrame frame;
      if (!source || !sdf->SculptFrame(id,frame) || !source->enabled) {
        s.message="Enable surface edits on the target or switch to World.";
        return true;
      }
      const size_t used=layout_.SculptBlockCount();
      if (used>SculptLayer::limit) {
        s.message="Surface edits exceed the level budget.";
        return true;
      }
      auto layer=*source;
      if (layer.blocks.empty()) layer.spacing=pitch;
      s.blockBudget=SculptLayer::limit-used+layer.blocks.size();
      s.draft=std::make_unique<SculptDraft>(SculptDraft{id,frame,SculptField(layer)});
    }
    s.message.clear();
    s.dragging=true;
    s.continuous=false;
    s.exhausted=false;
    s.first=hit;
    s.revision=layoutRevision_;
    s.submitted=0;
    s.nextPreview=0;
    s.remaining=s.draft?0:Layout::maxPrimitives-layout_.PrimitiveCount();
    s.layerRoom=s.draft?0:Layout::maxShapes-layout_.shapes.size();
    s.layers.clear();
    s.stamps=0;
  }
  if (!s.dragging) return true;
  app.clickConsumed=true;
  const bool release=ImGui::IsMouseReleased(0);
  if (!release && !ImGui::IsMouseDown(0)) {CancelSculpt();return true;}

  const int tool=s.strokeTool;
  // Surface movement from the previous dab must not count as pointer
  // travel. Otherwise a strong stroke can grow even with tiny mouse jitter.
  auto travel=[&](glm::vec3 p) {
    const auto d=p-s.last.p;
    return glm::length(s.draft?d-s.last.n*glm::dot(s.last.n,d):d);
  };
  auto dab=[&](SculptState::Dab sample) {
    if (s.exhausted) return;
    const auto p=sample.p;
    if (s.continuous && travel(p)<s.radius*s.spacing) return;
    const bool connected=s.continuous;
    s.last=sample;
    s.continuous=true;
    if (s.draft) {
      auto& draft=*s.draft;
      const auto& frame=draft.frame;
      const auto toLocal=glm::transpose(frame.rot);
      SurfaceBrush brush;
      brush.center=frame.ToLocal(p);
      brush.normal=toLocal*sample.n;
      brush.tool=tool;
      brush.seed=s.seed;
      brush.radius=s.radius;
      brush.strength=s.Strength(tool);
      brush.soft=s.soft;
      brush.iterations=s.iterations;
      brush.preserve=s.preserve;
      brush.mode=s.mode;
      glm::vec3 axis(0,1,0), anchor=s.first.p;
      if (tool<=1) axis=RaiseAxis(s.first.n,sample.n);
      else if (tool==7) {
        axis=s.first.n;
        if (pinned) {
          anchor=precisionEditor_->precision_.origin;
          axis=precisionEditor_->precision_.axes[1];
          if (glm::dot(axis,s.first.n)<0) axis=-axis;
        }
      } else if (tool==6) anchor.y=s.target;
      else if (tool==8) anchor.y=std::round(p.y/s.terrace)*s.terrace;
      brush.axis=toLocal*axis;
      brush.plane=glm::dot(axis,anchor-frame.origin);
      const auto result=SculptDab(draft.field,brush,s.blockBudget,
          [&](glm::vec3 local) {return sdf->SculptValue(local,draft);});
      if (result==SculptField::Result::Changed) ++s.stamps;
      else if (result==SculptField::Result::Full) {
        s.exhausted=true;
        s.message="Surface edit limit reached. Release to keep this part or press Escape to cancel.";
      }
      return;
    }
    // Only the explicit volume tools append CSG operations to the stack.
    Primitive stamp;
    stamp.kind=PrimitiveKind::Sphere;
    stamp.pos=p;
    stamp.size=glm::vec3(s.radius*s.depth);
    stamp.smooth=connected?s.radius*s.soft*.5f:0.f;
    const float blend=s.radius*s.soft;
    const auto mode=tool==4?ShapeMode::Fill:ShapeMode::Carve;
    Shape* layer=nullptr;
    for (auto it=s.layers.rbegin();it!=s.layers.rend() && it->blend==blend;++it)
      if (it->mode==mode) {layer=&*it;break;}
    if (!s.remaining || (!layer && !s.layerRoom)) {
      s.exhausted=true;
      s.message="Level budget reached. Release to keep the visible part of the stroke.";
      return;
    }
    if (!layer) {
      --s.layerRoom;
      auto where=s.layers.end();
      if (mode==ShapeMode::Fill && !s.layers.empty() && s.layers.back().blend==blend) --where;
      layer=&*s.layers.emplace(where);
      layer->blend=blend;
      layer->pos=p;
      layer->mode=mode;
      layer->floorCut=false;
      layer->name=tool==4?"Fill (additive)":"Cut (subtractive)";
    }
    stamp.pos-=layer->pos;
    layer->primitives.push_back(std::move(stamp));
    ++s.stamps;
    --s.remaining;
  };

  // Sample along the path of the pointer. Each intermediate point gets its
  // own surface ray, so crossing empty space cannot fill a straight bridge.
  if (visible && !s.exhausted && (starting || cursor!=s.cursor)) {
    const size_t priorStamps=s.stamps;
    if (s.continuous) {
      const float distance=travel(hit.p);
      const float step=s.radius*s.spacing;
      const float span=glm::distance(cursor,s.cursor);
      const int subdivisions=int(std::ceil(std::clamp(std::max(distance/step,span/10.f),1.f,tool==SculptState::kSmooth?8.f:32.f)));
      for (int i=1;i<subdivisions && !s.exhausted;++i) {
        SculptState::Dab mid{};
        if (contact(glm::mix(s.cursor,cursor,float(i)/subdivisions),mid)) dab(mid);
        else s.continuous=false;
      }
    }
    if (!s.draft || priorStamps==s.stamps || contact(cursor,hit)) dab(hit);
    else s.continuous=false;
  } else if (!visible) s.continuous=false;
  s.cursor=cursor;

  // Coalesce dabs while a worker is busy. Preview a private snapshot. The
  // authoritative layout remains unchanged until a single mouse release.
  if (!release) {
    const auto now=SDL_GetTicks();
    if (s.stamps!=s.submitted && !mesher_.Busy() && now>=s.nextPreview) {
      Layout snapshot=layout_;
      if (s.draft) {
        auto* target=SurfaceLayer(snapshot,s.draft->id);
        if (!target) {CancelSculpt();return true;}
        *target=s.draft->field.Data();
      }
      snapshot.shapes.reserve(snapshot.shapes.size()+s.layers.size());
      for (const auto& layer:s.layers) {
        snapshot.shapes.push_back(layer);
        snapshot.shapes.back().id=snapshot.NewId();
      }
      if (mesher_.Begin(snapshot,true,app.scene.rockPaint)) {
        s.submitted=s.stamps;
        s.nextPreview=now+33;
        s.previewWanted=true;
      }
    }
    return true;
  }

  s.dragging=false;
  if (!s.stamps) {
    if (s.draft && !s.exhausted && s.radius<s.draft->field.Pitch())
      s.message="Brush smaller than the edit grid. Press ] to grow it.";
    else if (s.draft && !s.exhausted)
      s.message=tool==SculptState::kSmooth?"Nothing to smooth here. Try a bigger brush or another place.":"Nothing changed here. Try a bigger brush or another place.";
    CancelSculpt();
    return true;
  }
  if (s.draft) {
    if (auto* target=SurfaceLayer(layout_,s.draft->id)) {
      *target=s.draft->field.Data();
      s.draft.reset();
      s.stamps=0;
    } else {
      CancelSculpt();
      s.message="The target changed. Stroke cancelled.";
    }
    return true;
  }
  const auto layers=s.layers.size();
  if (!layout_.CanAddBrushes(layers,s.stamps)) {
    CancelSculpt();
    s.message="Level changed. Stroke cancelled.";
    return true;
  }
  layout_.shapes.reserve(layout_.shapes.size()+layers);
  for (auto& layer:s.layers) {
    layer.id=layout_.NewId();
    layout_.shapes.push_back(std::move(layer));
  }
  s.layers.clear();
  s.stamps=0;
  // The last preview stays visible until ApplyBuild publishes the final
  // geometry. All layers enter LiveEditor's undo transaction together.
  return true;
}
} // namespace cave
