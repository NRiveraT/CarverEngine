#pragma once
#include <engine/reflect/Reflect.h>
#include <cstdint>
#include <compare>
namespace cave {
// Scene and Carver use independent counters. Never compare the integer alone.
// The kinds of Carver come last (App::EditorRockHidden). Files hold the names, not the numbers.
enum class LevelKind { None, Object, Light, Actor, Fog, Reflection, Water, Shape, Chamber, Passage };
BOOST_DESCRIBE_ENUM(LevelKind, None, Object, Light, Actor, Fog, Reflection, Water, Shape, Chamber, Passage)
struct LevelKey {
  LevelKind kind=LevelKind::None;
  uint32_t id=0;
  auto operator<=>(const LevelKey&) const = default;
  explicit operator bool() const {return kind!=LevelKind::None && id!=0;}
  bool Carver() const {return kind==LevelKind::Shape || kind==LevelKind::Chamber || kind==LevelKind::Passage;}
};
BOOST_DESCRIBE_STRUCT(LevelKey,(),(kind,id))

struct LevelLink {
  LevelKey key,parent;
  uint32_t group=0;
  std::string folder;
  LevelKey prototype{};  // editor-only link. Missing sources retain the last instance.
};
BOOST_DESCRIBE_STRUCT(LevelLink,(),(key,parent,group,folder,prototype))
}
