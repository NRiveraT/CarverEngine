#pragma once
// Reflection glue. Structs and enums are described with Boost.Describe
// (BOOST_DESCRIBE_STRUCT / BOOST_DESCRIBE_ENUM next to their definition). This
// header turns that description into JSON save/load for every described type,
// with no per-type code. The ImGui inspector uses the same descriptions
// (src/live/Inspector.h).
//
// Loading is tolerant: a field missing from the file keeps its default, and
// unknown fields are ignored, so files survive struct changes.

#include <boost/describe.hpp>
#include <boost/mp11.hpp>
#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include <string_view>
#include <type_traits>
#include <vector>

namespace cave {

using json = nlohmann::json;

template <class T>
inline constexpr bool kDescribedStruct = boost::describe::has_describe_members<T>::value;
template <class T>
inline constexpr bool kDescribedEnum = boost::describe::has_describe_enumerators<T>::value;

// Every described struct: an object with one key per public member.
template <class T, std::enable_if_t<kDescribedStruct<T>, int> = 0>
void to_json(json& j, const T& v)
{
  j = json::object();
  using Members = boost::describe::describe_members<T, boost::describe::mod_public>;
  boost::mp11::mp_for_each<Members>([&](auto D) { j[D.name] = v.*D.pointer; });
}

template <class T, std::enable_if_t<kDescribedStruct<T>, int> = 0>
void from_json(const json& j, T& v)
{
  if (!j.is_object()) return;
  using Members = boost::describe::describe_members<T, boost::describe::mod_public>;
  boost::mp11::mp_for_each<Members>([&](auto D) {
    auto it = j.find(D.name);
    if (it != j.end()) it->get_to(v.*D.pointer);
  });
}

// Every described enum: its enumerator name as a string.
template <class E, std::enable_if_t<kDescribedEnum<E>, int> = 0>
void to_json(json& j, const E& e)
{
  const char* name = boost::describe::enum_to_string(e, nullptr);
  j = name ? json(name) : json(static_cast<int>(e));
}

template <class E, std::enable_if_t<kDescribedEnum<E>, int> = 0>
void from_json(const json& j, E& e)
{
  if (j.is_string()) boost::describe::enum_from_string(j.get<std::string>().c_str(), e);
  else if (j.is_number_integer()) e = static_cast<E>(j.get<int>());
}

namespace inspect {

template <class T>
inline constexpr bool kIsVector = false;
template <class T, class A>
inline constexpr bool kIsVector<std::vector<T, A>> = true;

// Equality for anything that is saved (described structs member by member).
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

}  // namespace inspect
}  // namespace cave

// glm vectors as JSON arrays.
namespace nlohmann {
template <glm::length_t N>
struct adl_serializer<glm::vec<N, float, glm::defaultp>> {
  static void to_json(json& j, const glm::vec<N, float, glm::defaultp>& v)
  {
    j = json::array();
    for (glm::length_t i = 0; i < N; ++i) j.push_back(v[i]);
  }
  static void from_json(const json& j, glm::vec<N, float, glm::defaultp>& v)
  {
    if (!j.is_array()) return;
    for (glm::length_t i = 0; i < N && i < (glm::length_t)j.size(); ++i) v[i] = j[i].get<float>();
  }
};
}  // namespace nlohmann
