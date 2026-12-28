#pragma once
// A text move: assets/moves/<name>.move.json. It names another move and what is different, so a tired walk is six lines
// and works on every body. Corrections are laid on one after the other.
//
//   { "base": "walk", "speed": 0.8, "seconds": 1.35,
//     "corrections": [ { "name": "head down", "by": "you", "add": { "head.bend": 20 } } ] }
//
// A value is named <part>.<way>. Angles are degrees from a person who stands upright, so they mean the same on every body.
//   hips    lean (forward), side, turn (left), up, over (left), ahead (the last three in metres)
//   spine   bend (forward), side (left), twist (left)
//   head    bend (down), side, turn
//   arms, l_arm, r_arm    forward, out, twist, elbow, hand (up), hand_side, hand_roll, shrug
//   legs, l_leg, r_leg    forward, out, toe_out, knee, foot (toes down)
// `add` puts something on top, `scale` makes the person's own movement larger or smaller around its average, `set` fixes a
// value. The feet stay where they are when the hips move or both knees bend ("legs.knee"): the legs reach for them.
// `bones` with add, scale or set as [x, y, z] turns single bones, in degrees about the axes of the person.
// `from` and `to` (parts of the move, 0 to 1) let a correction come and go within `fade`.
#include "MoveLibrary.h"
#include <optional>

namespace cave {

struct MoveFix {
  std::string name,by,at;                       // by: you or AI. at: when
  bool on=true;
  float from=0,to=1,fade=.1f;
  std::vector<std::string> bones;
  std::map<std::string,float> add,scale,set;    // "head.bend" -> degrees or metres
  std::optional<glm::vec3> addTurn,setTurn;     // for `bones`
  std::optional<float> scaleTurn;
  bool Always() const { return from<=0 && to>=1; }
};
struct MoveText {
  std::string base="walk";
  std::string group;                            // empty: that of the base
  std::optional<float> speed,seconds;           // metres per second, length of the move
  std::optional<bool> loop;
  bool mirror=false;
  std::vector<MoveMark> marks;                  // empty: those of the base
  std::vector<MoveFix> corrections;
};

bool ReadMoveText(const std::string& text,MoveText& out,std::string& error);
std::string WriteMoveText(const MoveText& move);
bool LoadMoveText(const std::string& name,MoveText& out,std::string& error);
std::string SaveMoveText(const std::string& name,const MoveText& move); // empty or what went wrong
// Lays the text over the move it starts from.
Skeleton StyleMove(const Skeleton& base,const MoveText& text,bool loop);
// Values a correction can name, for lists in the editor: part, way, lowest, highest, metres.
struct MoveWay { const char *part,*way,*label; float least,most; bool metres; };
const std::vector<MoveWay>& MoveWays();

} // namespace cave
