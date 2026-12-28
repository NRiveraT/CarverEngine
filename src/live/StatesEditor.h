#pragma once
// The canvas of a state set (engine/scene/States.h): states as cards with a moving picture, arrows between them, and on
// the side what is selected. Everything can be tried on a person without starting the game; in Play it shows what the
// running person does. Two places draw it: its own window, opened from the assets, and the tool States of People.
//
// There is no Save button: what was changed is written when the mouse is up, and Ctrl+Z takes it back.
#include <engine/App.h>
#include <engine/scene/AnimBoard.h>
#include <engine/scene/Motion.h>
#include <live/History.h>

#include <map>
#include <memory>
#include <string>

namespace cave {

class StatesEditor {
public:
  // An existing set by its file name, or a new one that starts as `fresh`.
  void Open(App& app,const std::string& id,AnimBoard fresh={});
  void Draw(App& app);          // the own window, when it is open
  void DrawLive(App& app);      // in Play: the states of the running person in a corner, on and off with F3
  void State(std::map<std::string,std::string>& all) const;

  // --- the parts, for another window. Call Use first in every picture.
  void Use(App& app,const std::string& id,const ModelAsset* body);
  void Step(App& app,float dt);                  // the person in the picture goes on
  void Bar(App& app);                            // layers, new state, undo
  void Canvas(App& app,ImVec2 size);
  void Details(App& app);                        // of the selected state, arrow or layer
  void Values(App& app);                         // sliders and buttons to try it
  bool Pose(std::vector<glm::mat4>& palette);    // of the person in the picture
  bool Settle(App& app);                         // saves, one step for undo. True when something was written
  void Keys();                                   // Del and Undo, for the window it is drawn in
  void OwnAs(const std::string& id,const std::string& name) { own_=id;ownName_=name; }  // a changed ready set becomes this one
  void Playing(bool on) { playing_=on; }
  const std::string& Id() const { return id_; }

private:
  struct Card { StateRun run; JointPose pose; float clock=0; std::vector<glm::mat4> palette; };
  struct Bones { const Skeleton* rig=nullptr; struct Limb { int a,b; float wide; }; std::vector<Limb> limbs; glm::vec3 lo,hi; };
  void Set(App& app,const std::string& id,const AnimBoard& set);
  BodyLayer* Layer();
  const Skeleton* Rig() const;
  const StateRun* Live(App& app) const;          // of the player or another body in Play that uses this set
  std::vector<std::string> MoveNames() const;
  bool MoveCombo(const char* label,std::string& move);
  bool ValueCombo(const char* label,std::string& value,int kinds,const char* none);  // kinds: 1 numbers, 2 switches, 4 signals, 8 finished and time
  std::string FreeName(const BodyLayer& layer,std::string wanted) const;
  void AddState(const std::string& move,const StateSet* from=nullptr);
  void Select(int state,int arrow);
  void EraseSelected();
  void Undo(bool back);
  void Together(const std::string& name);
  void Figure(ImDrawList* dl,const std::vector<glm::mat4>& palette,ImVec2 min,ImVec2 max,float yaw,ImU32 color);
  void DrawCard(int index,const BodyState& state,ImVec2 min,ImVec2 max,float zoom,bool active,float dt);
  void StateDetails(App& app,BodyLayer& layer);
  void ArrowDetails(App& app,BodyLayer& layer);
  void LayerDetails(App& app,BodyLayer& layer);
  void MixMap(BodyState& state);
  void MarkStrip(BodyState& state);
  std::vector<std::string> Used() const;         // values this set asks for
  bool Picture(App& app,ImVec2 size);

  std::string id_,message_,own_,ownName_;
  AnimBoard set_;
  bool open_=false,focus_=false,keys_=false,live_=false;
  SnapshotHistory history_;
  int layer_=0,state_=-1,arrow_=-1;
  std::string linking_;                          // an arrow is drawn from this state
  ImVec2 pan_{0,0};
  float zoom_=1;
  bool fit_=true;
  std::string search_;
  // Trying it out.
  std::string who_;                              // person file, for the own window
  std::unique_ptr<ModelAsset> body_;
  const ModelAsset* shown_=nullptr;
  StateRun run_;
  JointPose pose_;
  BodyMotion motion_;
  std::map<std::string,float> try_;
  std::map<std::string,float> flash_;            // a signal that was just sent
  float turn_=28,playSpeed_=1;
  bool playing_=true;
  std::map<std::pair<int,int>,Card> cards_;
  Bones bones_;
  std::vector<std::string> passed_;              // marks of the last moments, for the picture
  float passedAt_=1e3f;
};
StatesEditor& BoardEditor();
} // namespace cave
