#include "ActorAsset.h"

#include <engine/core/Files.h>

#include <SDL3/SDL_log.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <unordered_set>
#include <filesystem>
#include <map>
#include <type_traits>

namespace cave {

namespace {

template <class T>
inline constexpr bool kIsVector = false;
template <class T, class A>
inline constexpr bool kIsVector<std::vector<T, A>> = true;

// Calls f(name) for every ActionRef inside v (described structs, recursively).
template <class T, class F>
void ForEachAction(const T& v, F&& f)
{
  if constexpr (std::is_same_v<T, ActionRef>) {
    if (!v.name.empty()) f(v.name);
  } else if constexpr (kDescribedStruct<T>) {
    boost::mp11::mp_for_each<boost::describe::describe_members<T, boost::describe::mod_public>>(
        [&](auto D) { ForEachAction(v.*D.pointer, f); });
  } else if constexpr (kIsVector<T>) {
    for (const auto& e : v) ForEachAction(e, f);
  }
}

struct DefaultBinding {
  const char* action;
  const char* key;
};
constexpr DefaultBinding kDefaultKeys[] = {
    {"MoveForward", "W"}, {"MoveBack", "S"}, {"MoveLeft", "A"}, {"MoveRight", "D"}, {"Jump", "Space"},
    {"Sprint", "Left Shift"}, {"Crouch", "Left Ctrl"}, {"ToggleLight", "F"}, {"Interact", "E"},
    {"Dash", "Left Alt"}, {"View", "V"}, {"Shoulder", "X"}, {"Aim", "Mouse Right"},
};

}  // namespace

void to_json(json& j, const ActionRef& a) { j = a.name; }
void from_json(const json& j, ActionRef& a) { a.name = j.is_string() ? j.get<std::string>() : std::string(); }

uint64_t NewComponentId()
{
  static std::atomic<uint64_t> next{uint64_t(std::chrono::system_clock::now().time_since_epoch().count())};
  return next.fetch_add(1,std::memory_order_relaxed);
}

uint64_t ComponentId(const Component& c)
{
  return std::visit([](const auto& v){ return v.componentId; },c);
}

const char* ComponentType(const Component& c)
{
  return std::visit([](const auto& v){ return v.kType; },c);
}

void to_json(json& j, const Component& c)
{
  std::visit(
      [&](const auto& v) {
        j = json(v);
        j["componentId"] = v.componentId;
        using Part=std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<Part,MeshPart> || std::is_same_v<Part,LightComponent> || std::is_same_v<Part,PlayerCamera>) j["parentId"]=v.parentId;
        j["type"] = std::decay_t<decltype(v)>::kType;
      },
      c);
}

bool ComponentFromJson(const json& j, Component& c)
{
  if (!j.is_object() || !j.contains("type") || !j["type"].is_string()) return false;
  const std::string type = j["type"].get<std::string>();
  bool found = false;
  boost::mp11::mp_for_each<boost::mp11::mp_iota_c<std::variant_size_v<Component>>>([&](auto I) {
    using T = std::variant_alternative_t<I, Component>;
    if (found || type != T::kType) return;
    T v;
    j.get_to(v);
    if (auto id = j.find("componentId"); id != j.end() && id->is_number_unsigned() && id->get<uint64_t>())
      v.componentId = id->get<uint64_t>();
    if constexpr (std::is_same_v<T,MeshPart> || std::is_same_v<T,LightComponent> || std::is_same_v<T,PlayerCamera>) v.parentId=j.value("parentId",uint64_t(0));
    c = std::move(v);
    found = true;
  });
  return found;
}

const char* ComponentLabel(const Component& c)
{
  return std::visit([](const auto& v) { return std::decay_t<decltype(v)>::kLabel; }, c);
}
const std::string& ComponentName(const Component& c)
{
  return std::visit([](const auto& v) -> const std::string& { return v.name; }, c);
}
bool ComponentRequired(const Component& c)
{
  return std::visit([](const auto& v) { return std::decay_t<decltype(v)>::kRequired; }, c);
}
bool ComponentUnique(const Component& c)
{
  return std::visit([](const auto& v) { return std::decay_t<decltype(v)>::kUnique; }, c);
}
void to_json(json& j, const ActorAsset& a)
{
  j = json::object();
  j["version"] = 1;
  j["name"] = a.name;
  j["kind"] = a.kind;
  j["input"] = a.input;
  json& list = j["components"] = json::array();
  // Code can insert two copies of the same component. Canonicalize these
  // just as the editor's Duplicate command does, keeping snapshots stable.
  std::unordered_set<uint64_t> ids;
  uint64_t spare = 1;
  for (const auto& c : a.components) {
    auto entry = json(c);
    if (!ids.insert(ComponentId(c)).second) {
      while (ids.contains(spare) || std::any_of(a.components.begin(),a.components.end(),
             [&](const Component& other){ return ComponentId(other) == spare; })) ++spare;
      ids.insert(spare);
      entry["componentId"] = spare++;
    }
    list.push_back(std::move(entry));
  }
  j["logic"] = a.logic;
  if (!a.tags.empty()) j["tags"] = a.tags;
  if (!a.category.empty()) j["category"] = a.category;
  for (auto& rule : j["logic"]["rules"]) for (auto& action : rule["actions"]) {
    if (action["componentId"] != 0 || action["target"] == "" ||
        (action["type"] != "SetPlayerLight" && action["type"] != "TogglePlayerLight")) continue;
    uint64_t match = 0;
    for (const auto& entry : list)
      if (entry["type"] == LightComponent::kType && entry["name"] == action["target"]) {
        if (match) { match = 0; break; }
        match = entry["componentId"].get<uint64_t>();
      }
    action["componentId"] = match;
  }
}

void from_json(const json& j, ActorAsset& a)
{
  if (!j.is_object()) return;
  if (auto it = j.find("name"); it != j.end() && it->is_string()) a.name = it->get<std::string>();
  if (auto it = j.find("kind"); it != j.end()) it->get_to(a.kind);  // absent: a player file from before object actors
  if (auto it = j.find("input"); it != j.end()) it->get_to(a.input);
  a.category = j.value("category", std::string());
  a.tags.clear();
  if (auto it = j.find("tags"); it != j.end() && it->is_array())
    for (const json& tag : *it) if (tag.is_string()) a.tags.push_back(tag.get<std::string>());
  a.logic = {};
  if (auto it = j.find("logic"); it != j.end()) {
    it->get_to(a.logic);
    // Phase 9 stored one input on each receiving card. Upgrade once.
    if (it->contains("behaviors")) {
      const auto& saved = it->at("behaviors");
      for (size_t b = 0; b < a.logic.behaviors.size(); ++b) {
        auto& graph = a.logic.behaviors[b];
        if (saved.at(b).contains("wires")) continue;
        graph.implicitTick = true;
        for (int i = 0; i < int(graph.nodes.size()); ++i) {
          const auto& card = saved.at(b).at("nodes").at(i);
          int from = card.value("source",-1);
          if (from >= 0) graph.wires.push_back({from,i,0,card.value("fields",511u)});
        }
      }
    }
  }
  a.components.clear();
  std::unordered_set<uint64_t> used;
  if (auto it = j.find("components"); it != j.end() && it->is_array())
    for (const json& cj : *it) {
      Component c;
      if (ComponentFromJson(cj, c)) {
        while (!used.insert(ComponentId(c)).second)
          std::visit([](auto& part){ part.componentId = NewComponentId(); },c);
        a.components.push_back(std::move(c));
      }
      else SDL_Log("Actor %s: skipped a component of unknown type %s", a.name.c_str(), cj.value("type", std::string("?")).c_str());
    }
  if (a.kind==ActorKind::Player) if (auto* cam=Find<PlayerCamera>(a)) cam->viewAnchor=true;
  // Upgrade a legacy target only when the name identifies exactly one light.
  auto resolve = [&](const std::string& name) -> uint64_t {
    uint64_t found = 0;
    for (const auto& c : a.components)
      if (const auto* l = std::get_if<LightComponent>(&c); l && l->name == name) {
        if (found) return 0;
        found = l->componentId;
      }
    return found;
  };
  for (auto& graph : a.logic.behaviors) for (auto& n : graph.nodes)
    if (n.op == Operation::Intensity) {
      n.op = Operation::WriteField;
      n.binding = "PlayerLight.intensity";
      if (!n.componentId) n.componentId = resolve(n.target);
    }
  for (auto& rule : a.logic.rules) for (auto& action : rule.actions)
    if (!action.componentId && !action.target.empty() &&
        (action.type == LogicActionType::SetPlayerLight || action.type == LogicActionType::TogglePlayerLight))
      action.componentId = resolve(action.target);
}

bool LogicEventAllowed(ActorKind kind, LogicEventType type)
{
  const bool nearPlayer = type == LogicEventType::PlayerEnter || type == LogicEventType::PlayerLeave;
  return kind == ActorKind::Object || !nearPlayer;
}

bool LogicActionAllowed(ActorKind kind, LogicActionType type)
{
  // Direct world-space writes would bypass the player physics controller: Teleport Player asks it.
  return kind != ActorKind::Player || (type != LogicActionType::Teleport && type != LogicActionType::Translate);
}

LogicActionType DefaultLogicAction(ActorKind kind)
{
  return kind == ActorKind::Player ? LogicActionType::TogglePlayerLight : LogicActionType::ToggleMoving;
}

const char* DefaultKey(const std::string& action)
{
  for (const DefaultBinding& d : kDefaultKeys)
    if (action == d.action) return d.key;
  return "";
}

ActorAsset MakeDefaultPlayer(const json& legacy)
{
  ActorAsset a;
  a.name = "Player";
  CharacterMovement move;
  PlayerCamera cam;
  cam.viewAnchor=true;
  if (legacy.is_object()) {  // the old PlayerSettings block
    move.capsule.radius = legacy.value("capsuleRadius", move.capsule.radius);
    move.capsule.height = legacy.value("capsuleHeight", move.capsule.height);
    move.capsule.stepHeight = legacy.value("stepHeight", move.capsule.stepHeight);
    move.capsule.maxSlopeDeg = legacy.value("maxSlopeDeg", move.capsule.maxSlopeDeg);
    move.walk.speed = legacy.value("walkSpeed", move.walk.speed);
    move.jump.height = legacy.value("jumpHeight", move.jump.height);
    cam.eyeHeight = legacy.value("eyeHeight", cam.eyeHeight);
    cam.mouseSensitivity = legacy.value("mouseSensitivity", cam.mouseSensitivity);
  }
  a.components.push_back(move);
  a.components.push_back(cam);
  AddMissingBindings(a);
  return a;
}

ActorAsset MakeObjectActor(const std::string& name)
{
  ActorAsset a;
  a.name = name;
  a.kind = ActorKind::Object;
  a.components.push_back(MeshPart{});
  return a;
}

ActorAsset MakeMovingTestActor(const std::string& name)
{
  ActorAsset a = MakeObjectActor(name);
  MeshPart& mesh = std::get<MeshPart>(a.components[0]);
  mesh.shape = PrimitiveShape::Sphere;
  mesh.scale = glm::vec3(0.6f);
  mesh.albedo.rgb = {0.9f, 0.9f, 0.9f};  // near white: shows the probe colour it picks up
  a.components.push_back(Mover{});
  LogicRule pause;
  pause.name = "Pause with Interact";
  pause.event.type = LogicEventType::ActionPressed;
  pause.event.action.name = "Interact";
  pause.actions.push_back({LogicActionType::ToggleMoving});
  a.logic.rules.push_back(pause);
  AddMissingBindings(a);
  return a;
}

std::string ActorFileStem(const std::string& name)
{
  std::string stem;
  for (const char c : name) {
    const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    const bool keep = letter || (c >= '0' && c <= '9') || c == '-' || c == '_';
    stem += !keep ? '_' : (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
  }
  const bool blank = stem.find_first_not_of('_') == std::string::npos;
  return blank ? "actor" : stem;
}

std::vector<std::string> UsedActions(const ActorAsset& a)
{
  std::vector<std::string> out;
  const auto add = [&](const std::string& name) {
    if (std::find(out.begin(), out.end(), name) == out.end()) out.push_back(name);
  };
  for (const auto& graph:a.logic.behaviors) for (const auto& n:graph.nodes)
    if (n.op==Operation::InputAction && !n.target.empty()) add(n.target);
  if (a.kind==ActorKind::Player) add("Interact"); // retain legacy volume bindings
  for (const Component& c : a.components)
    std::visit([&](const auto& v) { ForEachAction(v, add); }, c);
  for (const LogicRule& rule : a.logic.rules)
    if (rule.event.type == LogicEventType::ActionPressed && !rule.event.action.name.empty()) add(rule.event.action.name);
  return out;
}

std::vector<std::string> ActionNames(const ActorAsset& a)
{
  std::vector<std::string> out = UsedActions(a);
  for (const InputBinding& b : a.input.bindings)
    if (!b.action.empty() && std::find(out.begin(), out.end(), b.action) == out.end()) out.push_back(b.action);
  return out;
}

int AddMissingBindings(ActorAsset& a)
{
  int added = 0;
  for (const std::string& action : UsedActions(a)) {
    const bool bound = std::any_of(a.input.bindings.begin(), a.input.bindings.end(),
                                   [&](const InputBinding& b) { return b.action == action; });
    const char* key = DefaultKey(action);
    if (bound || !*key) continue;
    a.input.bindings.push_back({action, key});
    ++added;
  }
  return added;
}

std::vector<std::pair<std::string, std::vector<std::string>>> KeyConflicts(const InputMap& m)
{
  std::map<std::string, std::vector<std::string>> byKey;
  for (const InputBinding& b : m.bindings) {
    if (b.key.empty() || b.action.empty()) continue;
    std::vector<std::string>& actions = byKey[b.key];
    if (std::find(actions.begin(), actions.end(), b.action) == actions.end()) actions.push_back(b.action);
  }
  std::vector<std::pair<std::string, std::vector<std::string>>> out;
  for (auto& [key, actions] : byKey)
    if (actions.size() > 1) out.emplace_back(key, actions);
  return out;
}

PlayerDims PlayerDimsOf(const ActorAsset& a)
{
  PlayerDims d;
  if (const CharacterMovement* m = Find<CharacterMovement>(a)) {
    d.radius = m->capsule.radius;
    d.height = m->capsule.height;
    d.crouchHeight = m->crouch.enabled ? m->crouch.height : m->capsule.height;
    d.stepHeight = m->capsule.stepHeight;
    d.maxSlopeDeg = m->capsule.maxSlopeDeg;
    d.walkSpeed = m->walk.speed;
    d.jumpHeight = m->jump.enabled ? m->jump.height : 0.0f;
  }
  if (const PlayerCamera* c = Find<PlayerCamera>(a)) d.eyeHeight = c->eyeHeight;
  // Keep the capsule valid whatever was typed in.
  d.radius = std::max(d.radius, 0.05f);
  d.height = std::max(d.height, 2.0f * d.radius + 0.02f);
  d.crouchHeight = std::clamp(d.crouchHeight, 2.0f * d.radius + 0.02f, d.height);
  return d;
}

// Strict disk boundary. Editor snapshots continue to use the tolerant
// reflection reader. Refuse any input whose data would silently disappear.
static void CheckShape(const json& in,const json& out,const std::string& path)
{
  auto reject=[&]{throw std::runtime_error("Unsupported or invalid actor data at "+path);};
  if (in.is_object() && out.is_object()) {
    for (auto it=in.begin();it!=in.end();++it) {
      if (!out.contains(it.key())) {
        if ((it.key()=="source" || it.key()=="fields") && path.find(".nodes[")!=std::string::npos &&
            in.contains("op") && it->is_number_integer()) continue;
        throw std::runtime_error("Unknown actor field "+path+"."+it.key());
      }
      CheckShape(*it,out.at(it.key()),path+"."+it.key());
    }
  } else if (in.is_array() && out.is_array()) {
    if (in.size()!=out.size()) reject();
    for (size_t i=0;i<in.size();++i) CheckShape(in[i],out[i],path+"["+std::to_string(i)+"]");
  } else if (out.is_number_float()) {
    if (!in.is_number() || !std::isfinite(out.get<double>())) reject();
  } else if (out.is_number_integer()) {
    // Valid reflected enums always serialize to a symbolic name.
    for (const char* suffix:{".op",".kind",".type",".mode",".lightType",".shape"})
      if (path.ends_with(suffix)) reject();
    if (!in.is_number_integer() || in!=out) {
      if (!(path.ends_with(".componentId") && in==0)) reject();
    }
  } else if (out.is_string()) {
    if (in!=out && !(path.ends_with(".op") && in=="Intensity" && out=="WriteField") &&
        !(path.ends_with(".binding") && in=="" && out=="PlayerLight.intensity")) reject();
  } else if (in!=out) reject();
}

bool LoadActor(const std::string& path, ActorAsset& out, std::string* error)
{
  try {
    auto text=ReadTextFile(path);
    if (!text) throw std::runtime_error("Cannot read actor");
    const auto data=json::parse(*text);
    if (!data.is_object() || !data.contains("components") || !data.at("components").is_array())
      throw std::runtime_error("Expected an actor with a components array");
    if (data.contains("version") && data.at("version")!=1)
      throw std::runtime_error("Unsupported actor version");
    ActorAsset a=data.get<ActorAsset>();
    if (a.components.size()!=data.at("components").size())
      throw std::runtime_error("Unknown component type. Original file protected");
    const json canonical=a;
    CheckShape(data,canonical,"actor");
    a.needsMigration=data!=canonical;
    MigrateActorBindings(a);
    if (a.logic.slots.size()>256) throw std::runtime_error("More than 256 binding slots");
    std::unordered_set<uint64_t> ids;
    for (const auto& slot:a.logic.slots)
      if (!slot.id || !ids.insert(slot.id).second) throw std::runtime_error("Duplicate or missing slot ID");
    out=std::move(a);
    return true;
  } catch (const std::exception& e) {
    if (error) *error=path+": "+e.what();
    return false;
  }
}

bool SaveActor(const std::string& path,const ActorAsset& actor,std::string* error)
{
  try {
    std::error_code ec;
    if (std::filesystem::exists(path,ec)) {
      ActorAsset original;
      std::string issue;
      if (!LoadActor(path,original,&issue)) throw std::runtime_error("Protected original. "+issue);
      if (original.kind!=actor.kind) throw std::runtime_error("Actor kind differs from original");
      if (original.needsMigration) {
        // Keep a byte-for-byte recovery copy. Never replace an earlier backup.
        auto backup=path+".pre18.bak";
        if (!std::filesystem::exists(backup))
          std::filesystem::copy_file(path,backup);
      }
    }
    if (ec) throw std::runtime_error(ec.message());
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(),ec);
    ActorAsset saved=actor;
    MigrateActorBindings(saved);
    std::unordered_set<uint64_t> slots;
    for (const auto& s:saved.logic.slots)
      if (!s.id || !slots.insert(s.id).second || slots.size()>256)
        throw std::runtime_error("Invalid or excessive binding slots");
    const json encoded=saved;
    CheckShape(encoded,json(encoded.get<ActorAsset>()),"actor");
    if (!WriteFileAtomic(path,encoded.dump(2))) throw std::runtime_error("Cannot write "+path);
    return true;
  } catch (const std::exception& e) {
    if (error) *error=e.what();
    return false;
  }
}

}  // namespace cave
