#pragma once
// ImGui inspector generated from Boost.Describe: Inspect(label, value) draws a
// widget for any described struct or enum, recursing into nested structs.
// Leaf types have hand-picked widgets below, laid out as name | value rows
// (live/EditorUi.h). Returns true when edited.
//
// Reset to default: Inspect(label, v, def) and Members(v[, def]) add the reset
// arrow to each row (inside a ui::ResetColumn) when the value differs from its
// default; the default of a struct's member is that member in a
// default-constructed struct. For a hand-made widget, call Reset(v, def) right
// after it. Names, ids, lists and positions ("pos", "position") get no arrow.

#include <engine/reflect/Reflect.h>
#include <engine/scene/Types.h>
#include <live/EditorUi.h>

#include <imgui.h>
#include <imgui_stdlib.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <type_traits>
#include <string_view>
#include <vector>

namespace cave::inspect {

inline float DragSpeed(std::string_view name)
{
  if (name.find("Deg") != std::string_view::npos) return 0.5f;
  if (name.find("intensity") != std::string_view::npos || name.find("Intensity") != std::string_view::npos) return 0.1f;
  return 0.02f;
}

// A default-constructed T (the defaults written in its declaration).
template <class T>
const T& Defaults()
{
  static const T d{};
  return d;
}

template <class T>
inline constexpr bool kIsVector = false;
template <class T, class A>
inline constexpr bool kIsVector<std::vector<T, A>> = true;

// Equality for anything the inspector shows (described structs member by member).
template <class T>
bool Same(const T& a, const T& b)
{
  if constexpr (kDescribedStruct<T>) {
    bool same = true;
    boost::mp11::mp_for_each<boost::describe::describe_members<T, boost::describe::mod_public>>(
        [&](auto D) { same = same && Same(a.*D.pointer, b.*D.pointer); });
    return same;
  } else if constexpr (kIsVector<T>) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
      if (!Same(a[i], b[i])) return false;
    return true;
  } else {
    return a == b;
  }
}

// A value as text for the reset tooltip ("" when there's no short form).
template <class T>
std::string ValueText(const T& v)
{
  char b[96];
  if constexpr (std::is_same_v<T, float>) {
    std::snprintf(b, sizeof b, "%g", v);
  } else if constexpr (std::is_same_v<T, bool>) {
    return v ? "on" : "off";
  } else if constexpr (std::is_same_v<T, int>) {
    return std::to_string(v);
  } else if constexpr (kDescribedEnum<T>) {
    return boost::describe::enum_to_string(v, "?");
  } else if constexpr (std::is_same_v<T, glm::vec2>) {
    std::snprintf(b, sizeof b, "%g, %g", v.x, v.y);
  } else if constexpr (std::is_same_v<T, glm::vec3>) {
    std::snprintf(b, sizeof b, "%g, %g, %g", v.x, v.y, v.z);
  } else if constexpr (std::is_same_v<T, Color3>) {
    std::snprintf(b, sizeof b, "R %g  G %g  B %g", v.rgb.x, v.rgb.y, v.rgb.z);
  } else {
    return {};
  }
  return b;
}

// The reset arrow for the row just drawn: shown while v differs from def,
// clicking it sets v = def. True when it did.
template <class T>
bool Reset(T& v, const T& def)
{
  if (Same(v, def)) {
    ui::ResetButton(false, nullptr);
    return false;
  }
  std::string tip = "Reset to default";
  if (const std::string text = ValueText(def); !text.empty()) tip += ": " + text;
  ImGui::PushID(&v);
  const bool clicked = ui::ResetButton(true, tip.c_str());
  ImGui::PopID();
  if (clicked) v = def;
  return clicked;
}

// Shared checkboxes for placed objects, actor instances and mesh components.
template<class T>
void BakeVisibility(T& v)
{
  auto toggle=[](const char* name,bool& value,const char* help) {
    ImGui::PushID(name);
    ImGui::Checkbox(ui::Label(name),&value);
    ImGui::SetItemTooltip("%s",help);
    Reset(value,true);
    ImGui::PopID();
  };
  toggle("Affects GI",v.affectsGI,"Include this surface in baked lighting. It can emit, bounce and block light.");
  toggle("Visible in Reflection Probes",v.visibleInReflectionProbes,"Show this surface in baked reflections. Rebuild reflection probes after changing it.");
}

inline bool Resettable(std::string_view name) { return name != "pos" && name != "position"; }

// Leaf widgets (declared before the templates that call them).
inline bool Inspect(const char* label, float& v) { return ImGui::DragFloat(ui::Label(label), &v, DragSpeed(label), 0.0f, 0.0f, ui::Format(label)); }
inline bool Inspect(const char* label, int& v) { return ImGui::DragInt(ui::Label(label), &v); }
inline bool Inspect(const char* label, bool& v) { return ImGui::Checkbox(ui::Label(label), &v); }
inline bool Inspect(const char* label, std::string& v) { return ImGui::InputText(ui::Label(label), &v); }
inline bool Inspect(const char* label, uint32_t& v)
{
  ui::ValueRow(label, "%u", v);  // ids are read-only
  return false;
}
inline bool Inspect(const char* label, glm::vec2& v) { return ui::DragVec2(label, v, DragSpeed(label)); }
inline bool Inspect(const char* label, glm::vec3& v) { return ui::DragVec3(label, v, DragSpeed(label)); }
inline bool Inspect(const char* label, Color3& c)
{
  return ui::ColorRow(label, &c.rgb.x);
}

template <class T>
bool Inspect(const char* label, std::vector<T>& v)
{
  ui::ValueRow(label, "%zu items", v.size());
  return false;
}

// Described structs (defined below; declared here so Members can recurse).
template <class T, std::enable_if_t<kDescribedStruct<T>, int> = 0>
bool Inspect(const char* label, T& v);
template <class T, std::enable_if_t<kDescribedStruct<T>, int> = 0>
bool Members(T& v, const T& def);

// Described enums: a combo of the enumerator names.
template <class E, std::enable_if_t<kDescribedEnum<E>, int> = 0>
bool Inspect(const char* label, E& e)
{
  bool changed = false;
  const char* current = boost::describe::enum_to_string(e, "?");
  if (ImGui::BeginCombo(ui::Label(label), current)) {
    boost::mp11::mp_for_each<boost::describe::describe_enumerators<E>>([&](auto D) {
      if (ImGui::Selectable(D.name, e == D.value)) {
        e = D.value;
        changed = true;
      }
    });
    ImGui::EndCombo();
  }
  return changed;
}

// Any value with its default: the row plus its reset arrow (a struct: its
// members, each with theirs).
template <class T>
bool Inspect(const char* label, T& v, const T& def)
{
  if constexpr (kDescribedStruct<T> && !std::is_same_v<T, Color3>) {  // colours are one row (a swatch)
    bool changed = false;
    const std::string name = ui::DisplayName(label);
    if (ImGui::TreeNodeEx(label, ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_SpanAvailWidth, "%s",
                          name.c_str())) {
      changed = Members(v, def);
      ImGui::TreePop();
    }
    return changed;
  } else {
    const bool edited = Inspect(label, v);
    return Reset(v, def) || edited;
  }
}

// The members of a described struct, without a header, each with a reset
// arrow back to its member in `def`.
template <class T, std::enable_if_t<kDescribedStruct<T>, int>>
bool Members(T& v, const T& def)
{
  bool changed = false;
  boost::mp11::mp_for_each<boost::describe::describe_members<T, boost::describe::mod_public>>([&](auto D) {
    using M = std::remove_cv_t<std::remove_reference_t<decltype(v.*D.pointer)>>;
    ImGui::PushID(D.name);
    if constexpr (std::is_same_v<M, std::string> || std::is_same_v<M, uint32_t> || kIsVector<M>)
      changed |= Inspect(D.name, v.*D.pointer);
    else if (Resettable(D.name))
      changed |= Inspect(D.name, v.*D.pointer, def.*D.pointer);
    else
      changed |= Inspect(D.name, v.*D.pointer);
    ImGui::PopID();
  });
  return changed;
}
// The defaults are a default-constructed T.
template <class T, std::enable_if_t<kDescribedStruct<T>, int> = 0>
bool Members(T& v)
{
  return Members(v, Defaults<T>());
}

// Described structs: a collapsible section (a category bar, like the Details panel's).
template <class T, std::enable_if_t<kDescribedStruct<T>, int>>
bool Inspect(const char* label, T& v)
{
  return Inspect(label, v, Defaults<T>());
}

}  // namespace cave::inspect
