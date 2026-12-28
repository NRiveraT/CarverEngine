#pragma once
// The states of a moving body: which move plays when, how moves mix and what is laid over them. After the animation graph
// of the older GameEngine: several conditions per arrow, "any", "finished", mixing by one value or by two, layers.
//
//   StateSet   what a person edits and saves (AnimBoard.h keeps the files)
//   StateRun   one body that plays it, from picture to picture
//
// A set names its moves and its values, never a mesh, so one set fits every person.
#include "MoveLibrary.h"
#include "Skeleton.h"
#include "Types.h"
#include <engine/reflect/Reflect.h>
#include <map>
#include <string>
#include <vector>

namespace cave {

// A move and the place in the mix where it plays alone.
struct StateMove {
  std::string clip;
  float x=0,y=0;
};
BOOST_DESCRIBE_STRUCT(StateMove,(),(clip,x,y))
struct BodyState {
  std::string name;
  std::vector<StateMove> moves;   // none: a layer shows nothing in this state
  std::string by,byY;             // values that mix the moves, empty with one move
  bool own=false;                 // each move stands at the speed it was made with, x and y only say which way
  bool steps=false;               // walks: feet decide how fast it plays, and all moves are at the same part of a step
  bool loop=true;
  float speed=1;
  std::string time;               // this value, 0 to 1, sets the moment of the move: doors, levers
  std::vector<MoveMark> marks;    // named moments, 0 to 1 of its way. Boards and code get each once whenever it is passed
  float x=0,y=0;                  // on the canvas
};
BOOST_DESCRIBE_STRUCT(BodyState,(),(name,moves,by,byY,own,steps,loop,speed,time,marks,x,y))
// One part of a sentence: "speed above 2". What `is` may be: above, atleast, below, atmost, equals for numbers, yes and no
// for switches, sent for signals. The values "finished" (seconds before the end of the move) and "time" (seconds in
// this state) belong to the state itself.
struct Condition {
  std::string value="speed",is="above";
  float number=0;
};
BOOST_DESCRIBE_STRUCT(Condition,(),(value,is,number))
struct StateArrow {
  std::string from,to;            // from "any": every state but `to` itself, that one only with `again`
  std::vector<Condition> when;    // nothing: at once
  bool any=false;                 // one condition is enough
  bool again=false;
  float seconds=.15f;             // how long the difference to the old pose needs to die away
};
BOOST_DESCRIBE_STRUCT(StateArrow,(),(from,to,when,any,again,seconds))
struct BodyLayer {
  std::string name="Body",mask="whole body";
  bool add=false;                 // laid on top: only how the move differs from its first moment
  float weight=1;
  std::string weightBy;           // a value, 0 to 1, that fades it
  std::vector<BodyState> states;  // starts in the first
  std::vector<StateArrow> arrows; // tested in this order
  float anyX=20,anyY=200;
};
BOOST_DESCRIBE_STRUCT(BodyLayer,(),(name,mask,add,weight,weightBy,states,arrows,anyX,anyY))
struct StateValue {
  std::string name,kind="number"; // number, switch, signal
  float start=0,least=0,most=1;
};
BOOST_DESCRIBE_STRUCT(StateValue,(),(name,kind,start,least,most))

struct StateSet {
  std::string name;
  std::string modelId,modelName;  // both empty: for every body
  std::vector<BodyLayer> layers;  // the first is the body, the others lie over it
  std::vector<StateValue> values; // own ones, besides BodyValues()
  float smooth=.15f;              // seconds until the measured speeds are followed
  std::string lockedRoot;         // "auto": the node above the hips
  bool driveRoot=false;
  float marker=-1;                // of boards from before the marks had names
  std::string aimBone,ikTip,socket;
};
BOOST_DESCRIBE_STRUCT(StateSet,(),(name,modelId,modelName,layers,values,smooth,lockedRoot,driveRoot,marker,aimBone,ikTip,socket))

// What every body knows without any wiring.
struct BodyValue { const char* name; const char* kind; float least,most; const char* help; };
const std::vector<BodyValue>& BodyValues();
// Name, kind and range of a value of this set, own or known by every body.
StateValue ValueOf(const StateSet& set,const std::string& name);
// The parts of a body a layer may be limited to. The name of a bone works too: it and everything below.
const std::vector<std::string>& MaskNames();
const std::vector<float>& MaskOf(const Skeleton& rig,const std::string& name);
// The move itself, or the most similar one this body has. `exact` says which.
const Skeleton::Clip* NearestMove(const Skeleton& rig,const std::string& name,bool* exact=nullptr);

// Whether any mix or arrow looks at this value.
bool Asks(const StateSet& set,const std::string& value);
// The node above the hips, which carries the whole body.
const std::string& AutoRoot(const Skeleton& rig);
int StateAt(const BodyLayer& layer,const std::string& name);  // -1: none
void RenameState(BodyLayer& layer,int state,const std::string& name);
void EraseState(BodyLayer& layer,int state);
std::string Sentence(const StateSet& set,const Condition& c);
std::string Sentence(const StateSet& set,const StateArrow& a);
// What does not work, in words. Empty: all is well. Without a rig only the names inside the set are looked at.
std::vector<std::string> Problems(const StateSet& set,const Skeleton* rig);

// How much each point of a mix counts at (x,y). One value: between neighbours. Two: in the triangle around it.
struct MixPoint { float x=0,y=0; };
std::vector<float> MixWeights(const std::vector<MixPoint>& points,bool two,float x,float y);

json SaveStates(const StateSet& set);           // without what is as usual
StateSet LoadStates(const json& file);          // also Animation Boards from before
// Ready to use: walker, crouch, fighter, worker, sitter.
struct ReadyStates { const char* file; const char* label; const char* help; };
const std::vector<ReadyStates>& ReadySets();
StateSet MakeReady(const std::string& file);
bool IsReady(const std::string& file);

struct FiredMark {
  std::string name,state;
  int layer=0;
  int foot=-1;                    // of a step: 0 left, 1 right
  int ticket=0;                   // of the move that was started by hand
};

struct StateRun {
  struct Layer {
    int state=0,previous=-1;
    float since=0,fade=0;      // seconds in this state, and how long the change into it takes
    float seconds=0,cycle=0;      // clocks: of the state, and the part of a step while `steps` is on
    float weight=1;
    bool wrapped=false,fresh=true;
    int arrow=-1;                 // taken last
    std::vector<MovePlay> plays;
    // A move that was started by hand lies over the states until it is over.
    struct Hand {
      std::string move;
      float speed=1,fade=.15f,seconds=0,time=-1; // time 0 to 1: held at this moment
      std::vector<MoveMark> marks;
      bool loop=false,on=false,fresh=false;
      int ticket=0;
    } hand;
    std::string mask;             // of a layer the set does not have
    bool own=false;
  };
  std::vector<Layer> layers;
  std::map<std::string,float,std::less<>> values;
  std::vector<std::string> signals;       // of this step, gone after it
  std::vector<FiredMark> marks;           // passed in this step
  std::vector<int> finished;              // tickets of started moves that ended in this step
  int landed=0;                           // feet put down since the last step, bits as in Gait::down
  bool restart=false;

  void Set(std::string_view name,float value);
  float Get(std::string_view name) const;
  void Send(const std::string& signal);
  // Starts a move on a layer of the set, or on a part of the body (MaskNames), at once. The number names this start.
  int Play(const std::string& move,const std::string& layer="",float fade=.15f,float speed=1,bool loop=false,std::vector<MoveMark> marks={});
  void Stop(const std::string& layer="",float fade=.2f);
  // Holds a move at one moment, 0 to 1.
  void Hold(const std::string& move,const std::string& layer,float time);

  struct Step {
    float dt=0;
    float rate=1;                 // of all clocks
    float size=1;                 // of the body in the level
    float speed=0;                // over the ground, metres per second
    bool backwards=false;         // walks run backwards
  };
  // One picture further. `set` may be missing: then the clip of the pose plays, and started moves over it.
  // Fills pose.mix and what belongs to it.
  void Advance(const Skeleton& rig,const StateSet* set,JointPose& pose,const Step& step);

private:
  struct Asked { std::string move,layer; float fade,speed,time; bool loop,stop; int ticket; std::vector<MoveMark> marks; };
  std::vector<Asked> asked_;
  int tickets_=0;
  Layer& Find(const StateSet* set,const std::string& name);
  bool Holds(const StateSet* set,const Condition& c,const Layer& run,float left) const;
};
// The pose a set gives for these values without a past, for editors and pictures.
JointPose StillPose(const Skeleton& rig,const StateSet& set,JointPose pose,float seconds);
} // namespace cave
