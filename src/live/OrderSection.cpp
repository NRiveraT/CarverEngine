#include "LiveEditor.h"
#include "LevelCommands.h"
#include <carver/SharedCuts.h>
#include <engine/App.h>
#include <live/EditorUi.h>

#include <imgui.h>

namespace cave {
namespace {
using K=LevelKind;

struct Solid {
  LevelKey key;
  std::string name;
  carver::Aabb box;
};

bool Buildings(LevelKey key) { return key.kind==K::Object; }
CutScope OwnKind(LevelKey key) { return Buildings(key) ? CutScope::Buildings : CutScope::Rock; }

// What a cut can be limited to: the solids it reaches. First the one it takes the largest part of.
std::vector<Solid> Reached(App& app,const LevelItems& items,LevelKey cut)
{
  const auto box=items.Bounds(cut,app.actorAssets);
  std::vector<Solid> all;
  items.Visit([&](LevelKey k,const auto& x) {
    if constexpr (requires {LevelItems::IsCut(x);})
      if (LevelItems::InOrder(x) && !LevelItems::IsCut(x))
        if (const auto own=items.Bounds(k,app.actorAssets); !own.Valid() || !box.Valid() || own.Overlaps(box)) all.push_back({k,x.name,own});
  });
  const auto part=[&](const Solid& s) {
    if (!s.box.Valid() || !box.Valid()) return 0.f;
    const auto taken=glm::max(glm::min(s.box.max,box.max)-glm::max(s.box.min,box.min),glm::vec3(0))/glm::max(s.box.max-s.box.min,glm::vec3(.01f));
    return taken.x*taken.y*taken.z;
  };
  std::stable_sort(all.begin(),all.end(),[&](const Solid& a,const Solid& b){return part(a)>part(b);});
  return all;
}
}  // namespace

void OrderSection(App& app,carver::Layout& layout,LevelKey key,std::string& status)
{
  LevelItems items{app.scene,layout};
  int place=0,count=0;
  LevelKey last;
  for (const auto& row:items.Rows()) if (row.rank) {
    if (row.rank>count) { count=row.rank; last=row.key; }
    if (row.key==key) place=row.rank;
  }
  if (!place) return;
  bool cuts=false,editable=true;
  CutRule* rule=nullptr;
  uint32_t* order=nullptr;
  items.Visit([&](LevelKey k,auto& x) {
    if constexpr (requires {LevelItems::IsCut(x);}) if (k==key) {
      cuts=LevelItems::IsCut(x);
      rule=&x.cut;
      order=&x.order;
      if constexpr (requires {x.Editable();}) editable=x.Editable();
    }
  });
  ImGui::PushID("order");
  ImGui::BeginDisabled(!editable);
  ImGui::AlignTextToFramePadding();
  ImGui::Text("Placed %d of %d",place,count);
  ImGui::SetItemTooltip("A cut opens what was placed before it. What comes later stays whole.\nThe numbers in the Outliner show the same order. Drag rows there to change it.");
  ImGui::SameLine();
  ImGui::BeginDisabled(place==count);
  if (ImGui::Button("Apply last") && LevelCommands{app.scene,layout}.Reorder({key,last,true,{}})) {
    status="Now the last one placed";
    app.MarkCollisionDirty();
    // The lists were sorted. What the pointers name has moved.
    rule=nullptr;
  }
  ImGui::EndDisabled();
  ImGui::SetItemTooltip(cuts ? "Cut everything it touches, also what was placed after it." : "Stay whole: no cut placed so far opens it.");
  if (cuts && rule) {
    int scope=rule->One() ? 3 : int(rule->scope);
    const char* scopes[]={"Everything","Only rock","Only buildings","One object"};
    if (ImGui::Combo(ui::Label("Cuts"),&scope,scopes,4)) {
      if (scope<3) { rule->scope=CutScope(scope); rule->target=0; }
      else if (const auto reached=Reached(app,items,key); reached.empty()) status="This cut touches nothing";
      else {
        rule->scope=Buildings(reached.front().key) ? CutScope::OneBuilding : CutScope::OneRock;
        rule->target=reached.front().key.id;
      }
    }
    ImGui::SetItemTooltip("What this cut may open.");
    if (rule->One()) {
      const auto reached=Reached(app,items,key);
      const LevelKind kind=rule->scope==CutScope::OneBuilding ? K::Object : K::Shape;
      std::string name="Deleted object";
      items.Visit([&](LevelKey k,const auto& x) { if (k==LevelKey{kind,rule->target}) name=x.name; });
      if (ImGui::BeginCombo(ui::Label("Object"),name.c_str())) {
        for (const auto& s:reached) {
          ImGui::PushID(int(s.key.kind));
          ImGui::PushID(int(s.key.id));
          if (ImGui::Selectable(s.name.c_str(),s.key==LevelKey{kind,rule->target})) {
            rule->scope=Buildings(s.key) ? CutScope::OneBuilding : CutScope::OneRock;
            rule->target=s.key.id;
          }
          ImGui::PopID();
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
      ImGui::SetItemTooltip("The only one it opens, wherever it is in the order.");
    }
    int inside=rule->inherit ? 0 : 1;
    const char* looks[]={"Like what it cuts","Own material"};
    if (ImGui::Combo(ui::Label("Inside"),&inside,looks,2)) rule->inherit=inside==0;
    ImGui::SetItemTooltip("How the walls of the hole look.");
    if (!rule->inherit && key.Carver()) MaterialPicker("Inside material",rule->material,app.scene.materials,true);
  }
  ImGui::EndDisabled();
  ImGui::Separator();
  ImGui::PopID();
}

void OldCutsSection(App& app,carver::Layout& layout)
{
  int old=0;
  const auto each=[&](auto f) {
    LevelItems{app.scene,layout}.Visit([&](LevelKey k,auto& x) {
      if constexpr (requires {LevelItems::IsCut(x);})
        if (LevelItems::IsCut(x) && x.cut.scope==OwnKind(k)) f(x);
    });
  };
  each([&](auto&) { ++old; });
  if (!old || !ImGui::CollapsingHeader("Cuts",ImGuiTreeNodeFlags_DefaultOpen)) return;
  ImGui::TextWrapped("%d cuts of this level open only rock or only buildings.",old);
  if (ImGui::Button("Let them cut everything")) each([](auto& x) { x.cut.scope=CutScope::Everything; });
  ImGui::SetItemTooltip("Ctrl+Z takes it back.");
}
}  // namespace cave
