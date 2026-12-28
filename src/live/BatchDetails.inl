// Included inside namespace cave. Only the field whose widget fired is
// written, so unrelated values and references stay unique to each item.
namespace {
template<class T>
struct SharedFields {
  const std::vector<T*>& items;

  template<class F>
  bool All(F predicate) const {
    return std::all_of(items.begin(),items.end(),[&](const T* item){return std::invoke(predicate,*item);});
  }

  template<class F>
  void Row(const char* label,F get,const char* help=nullptr,float low=0,float high=0) const {
    auto value=std::invoke(get,*items.back());
    const auto& initial=std::invoke(get,inspect::Defaults<T>());
    const bool mixed=!All([&](const auto& it){return inspect::Same(value,std::invoke(get,it));});
    using V=decltype(value);
    ImGui::PushID(label);
    if (mixed) {
      ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(1.f,.78f,.38f,1.f));
      if constexpr (std::is_same_v<V,bool>) {
        ImGui::PushItemFlag(ImGuiItemFlags_MixedValue,true);
        value=true; // First click on a mixed checkbox switches all off.
      }
    }
    bool changed=inspect::Inspect(label,value);
    if (mixed) {
      if constexpr (std::is_same_v<V,bool>) ImGui::PopItemFlag();
      ImGui::PopStyleColor();
      ImGui::SetItemTooltip("%s",std::is_same_v<V,bool> ?
          "Mixed. Click to turn all off." : "Mixed. Edit to set all, or right-click to copy the last selected value.");
      if constexpr (!std::is_same_v<V,bool>) {
        if (ImGui::BeginPopupContextItem("CopyValue")) {
          changed |= ImGui::MenuItem("Use this value for all");
          ImGui::EndPopup();
        }
      }
    } else if (help) ImGui::SetItemTooltip("%s",help);
    if (mixed) {
      if (ui::ResetButton(true,"Reset all to default")) {value=initial;changed=true;}
    } else changed |= inspect::Reset(value,initial);
    if (changed) {
      if constexpr (std::is_same_v<V,float>) if (high>low) value=std::clamp(value,low,high);
      for (auto* item:items) std::invoke(get,*item)=value;
    }
    ImGui::PopID();
  }

  void Rendering() const {
    ImGui::SeparatorText("Rendering");
    Row("castShadows",&T::castShadows);
    Row("Affects GI",&T::affectsGI,"Include these surfaces in baked light emission, bounce and occlusion.");
    Row("Visible in Reflection Probes",&T::visibleInReflectionProbes,"Show these surfaces in baked reflections.");
  }

  void Shell() const {
    ImGui::SeparatorText("Rock shell");
    Row("mode",[](auto& t)->auto&{return t.shell.mode;});
    if (All([](const auto& t){return t.shell.Exposed();})) {
      Row("wall thickness",[](auto& t)->auto&{return t.shell.wall;},nullptr,.5f,30);
      Row("ceiling thickness",[](auto& t)->auto&{return t.shell.ceiling;},nullptr,.5f,30);
      Row("floor thickness",[](auto& t)->auto&{return t.shell.floor;},nullptr,.5f,30);
      Row("variation",[](auto& t)->auto&{return t.shell.variation;},nullptr,0,5);
      Row("rock blend",[](auto& t)->auto&{return t.shell.blend;},nullptr,0,5);
    }
  }
};

void BatchDetails(App& app,LevelCommands& edit,const LevelSelection& selection)
{
  using K=LevelKind;
  const auto primary=selection.Primary();
  auto show=[&](const char* noun,auto& collection,auto fields) {
    auto items=selection.Resolve(primary.kind,collection);
    if (items.empty()) { ImGui::TextDisabled("Selection changed. Select the items again."); return; }
    using T=typename std::decay_t<decltype(collection)>::value_type;
    ImGui::Text("%zu %s selected",items.size(),noun);
    ImGui::TextDisabled("Gold labels show mixed values.");
    ImGui::SeparatorText("Transform");
    ImGui::TextWrapped("Edits move the group relative to the last selection.");
    auto before=edit.Anchor(primary);
    auto target=before;
    inspect::Inspect("position",target.position);
    if constexpr (!std::is_same_v<T,carver::Passage>) inspect::Inspect("rotationDeg",target.rotationDeg);
    if constexpr (requires(T t){t.transform;}) {
      if (inspect::Inspect("scale",target.scale))
        target.scale=glm::max(target.scale,glm::vec3(.01f));
    }
    const bool rotate=before.rotationDeg!=target.rotationDeg;
    if (rotate || target.position!=before.position || target.scale!=before.scale) {
      const auto axes=RotationMatrix(before.rotationDeg);
      edit.TransformSet(selection,before.position,target.position-before.position,
          rotate ? RotationMatrix(target.rotationDeg)*glm::transpose(axes) : glm::mat3(1),
          target.scale/glm::max(before.scale,glm::vec3(.001f)),false,axes);
    }
    ImGui::SeparatorText("Shared properties");
    fields(SharedFields<T>{items});
  };
  switch (primary.kind) {
    case K::Light:
      show("lights",app.scene.lights,[](auto f) {
        f.Row("enabled",&Light::enabled);
        f.Row("type",&Light::type);
        inspect::LightRows([&](const char* label,auto member,const char* tip=nullptr){f.Row(label,member,tip);},
          [&](auto member){return f.All(member);},f.All([](const Light& l){return l.type==LightType::Spot;}));
      });
      break;
    case K::Object:
      show("objects",app.scene.objects,[&](auto f) {
        if (f.All([&](const Object& o){return o.brushType==BrushType::Standalone && !IsSkinned(app.scene,o.model);}))
          f.Row("mobility",&Object::mobility);
        f.Row("collides",&Object::collides);
        f.Rendering();
        ImGui::SeparatorText("Material");
        auto material=f.items.back()->material;
        const bool mixed=!f.All([&](const Object& o){return o.material==material;});
        if (mixed) material="(Mixed)";
        auto original=material;
        MaterialPicker("Surface",material,app.scene.materials,f.All([](const Object& o){return !o.model.empty();}));
        if (material!=original) for (auto* o:f.items) o->material=material;
        if (f.All([](const Object& o){return o.material.empty() && o.model.empty();})) f.Row("albedo",&Object::albedo);
      });
      break;
    case K::Actor:
      show("actors",app.scene.actors,[](auto f) {
        f.Row("enabled",&ActorInstance::enabled);
        f.Row("mobility",&ActorInstance::mobility);
        f.Rendering();
      });
      break;
    case K::Fog:
      show("fog volumes",app.scene.render.fogZones,[](auto f) {
        f.Row("enabled",&FogZone::enabled);
        f.Row("tint",&FogZone::tint);
        f.Row("density",&FogZone::density,nullptr,0,100);
        f.Row("edge fade",&FogZone::feather,nullptr,.001f,.5f);
        f.Row("followFloor",&FogZone::followFloor);
        f.Row("noise strength",&FogZone::noise,nullptr,0,1);
      });
      break;
    case K::Water:
      show("waters",app.scene.render.water.bodies,[](auto f) {
        f.Row("Visible",&WaterBody::enabled);
        f.Row("Wave height",&WaterBody::waveHeight,"From trough to crest.",0,12);
        f.Row("Sharp crests",&WaterBody::choppiness,nullptr,0,1.5f);
        f.Row("Foam",&WaterBody::foam,nullptr,0,3);
        f.Row("Clear for",&WaterBody::clarity,"Metres one can look into the water.",.05f,60);
        f.Row("Deep colour",&WaterBody::color);
      });
      break;
    case K::Reflection:
      show("reflection probes",app.scene.render.reflectionProbes,[](auto f){f.Row("enabled",&ReflectionProbe::enabled);});
      break;
    case K::Shape:
      show("shapes",edit.layout.shapes,[](auto f) {
        f.Row("enabled",[](auto& s)->auto&{return s.layer.enabled;});
        f.Row("strength",[](auto& s)->auto&{return s.layer.strength;},nullptr,0,1);
        const bool exact=f.All([](const auto& s){return s.exact;});
        f.Row("Exact edges",&carver::Shape::exact,"Off: rock from an older level keeps its averaged edges.");
        f.Row(exact && f.All([](const auto& s){return s.IsTerrain();}) ? "Edges" : "blend",&carver::Shape::blend,nullptr,0,50);
        if (f.All([](const auto& s){return s.mode==carver::ShapeMode::Carve;})) f.Row("floorCut",&carver::Shape::floorCut);
      });
      break;
    case K::Chamber:
      show("chambers",edit.layout.chambers,[](auto f) {
        f.Row("autoDomeStart",&carver::Chamber::autoDomeStart);
        f.Shell();
      });
      break;
    case K::Passage:
      show("passages",edit.layout.passages,[](auto f){f.Shell();});
      break;
    default:break;
  }
}
}  // namespace
