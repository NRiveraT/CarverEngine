#pragma once
// One library of moves for everybody: the files of assets/moves.
//   <name>.glb        a captured move
//   <name>.move.json  a text move: another move with corrections laid over it (MoveText.h)
//   library.json      what the list shows of each: group, loop, speed, marks, source and licence
// A move is written for one body and put onto every other one when that body plays it for the first time. Clips of a
// mesh itself come first, Skeleton::FindClip asks here for all other names. Files that change on disk are read again.
#include "Skeleton.h"
#include <engine/reflect/Reflect.h>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace cave {

struct MoveMark {
  std::string name;
  float at=0;               // part of the move, 0 to 1
};
BOOST_DESCRIBE_STRUCT(MoveMark,(),(name,at))

// One line of library.json.
struct MoveInfo {
  std::string name;
  std::string group="Other";
  bool loop=true;
  float speed=0;            // metres per second, 0 stays in place
  std::vector<MoveMark> marks;
  std::string source,licence;
  bool own=false;           // made or brought in by you: may be renamed and deleted in the editor
  // Found out, not written there.
  bool text=false;          // a .move.json
  std::string base;         // the move a text move starts from
  std::string error;        // why it cannot be played
};
BOOST_DESCRIBE_STRUCT(MoveInfo,(),(name,group,loop,speed,marks,source,licence,own))

// A move as it was made: the clip and the body it was made for, one clip in rig->clips.
using MoveSource=std::shared_ptr<const Skeleton>;

// Where the library is: assets/moves of the project, or the folder that was set.
std::filesystem::path MoveFolder();
// Makes another folder the library, for a test or a tool that must leave the moves of the project alone. An empty path
// makes it the project's again. Gives what was set before, so that it can be put back. Nothing that was read from the
// folder before is kept. Main thread.
std::filesystem::path SetMoveFolder(const std::filesystem::path& folder);
const std::vector<MoveInfo>& Moves();           // sorted by group and name. Main thread
const MoveInfo* FindMove(const std::string& name);
bool HasMove(const std::string& name);
// A basic move that is missing (sprint, crouch_walk, ...) is played by the nearest one there is. Empty when there is none.
std::string NearestMove(const std::string& name);
// Fitted to this body and kept. Null when there is no such move or the body is built in another way.
const Skeleton::Clip* MoveFor(const Skeleton& rig,const std::string& name);
// Lets go of the moves that were fitted to a body nobody will show again: while a slider moves there is a new one every picture.
void ForgetBody(const Skeleton& rig);
// For lists: everything this body can play, its own clips first, then the library when the body is built like a person.
std::vector<std::string> MovesOf(const Skeleton& rig);
// What it shows when nothing was chosen. Empty: the rest pose.
std::string FirstMove(const Skeleton& rig);
// What the person with this asset plays for walk, run and so on, where it is another move than the one of that name.
void SetMoveUses(const std::string& owner,const std::map<std::string,std::string>& uses);
MoveSource MoveBefore(const std::string& name,std::string& error); // before it is fitted

// Once per frame on the main thread: looks for changed files, at most three times a second.
void WatchMoves();
void ReloadMoves();                             // at once, after the editor wrote a file
unsigned MovesChanged();                        // another number after every change

// What the editor does with files. Each gives an empty string or what went wrong.
std::string SaveMoveInfo(const MoveInfo& info); // its line in library.json
std::string ImportMove(const std::filesystem::path& glb,const std::string& name,const std::string& group,bool loop);
std::string RenameMove(const std::string& from,const std::string& to);
std::string DeleteMove(const std::string& name);
std::string FreeMoveName(const std::string& wanted);

// The check in words. `at` is the moment in seconds.
struct MoveFault {
  std::string text;
  float at=0;
};
std::vector<MoveFault> CheckMove(const Skeleton& rig,const std::string& name,bool loop);

// Made where the importer lives (MoveFile.inl).
bool ReadMove(const std::filesystem::path& path,Skeleton& out,const std::string& name,std::string& error);
Skeleton::Clip FitMove(const Skeleton& from,const Skeleton::Clip& clip,const Skeleton& to);
// Writes the first clip of `rig` as a GLB with the bones and nothing else.
bool WriteMove(const std::filesystem::path& path,const Skeleton& rig,std::string& error);

} // namespace cave
