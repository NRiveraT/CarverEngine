#pragma once
// A person is a short text file, assets/people/<file>.person.json: which body, which moves, how fast. From it Carver makes
// everything a level needs: the skeletal mesh with its moves in the asset catalogue, the states that say which
// move plays when, and assets/<file>.actor.json, the player that walks with them. The same code runs for
// `CarverEngine --person <file>`, for the choice in World Settings and when a level is opened on a computer that has
// only the sources.
#include <engine/reflect/Reflect.h>
#include <engine/scene/BodyLife.h>
#include <engine/scene/BodyRig.h>
#include <game/ActorAsset.h>
#include <game/MoveSettings.h>
#include <game/PersonLook.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace cave {
struct Scene;

// Which move of the library is played for what: "walk" -> "walk_tired". What is not named here plays the move of its own name.
using PersonMoves=std::map<std::string,std::string>;

struct PersonFile {
  std::string name;
  bool templateCharacter=false;  // the figure a game begins with, see TemplatePerson. Such a person comes first in every list
  std::string body;          // GLB below assets/people. Empty: made from `look`
  PersonLook look;
  float scale=1;
  PersonMoves moves;
  // assets/animboards/<states>.animboard says which move plays when: a ready set of States.h or an own one.
  std::string states="walker_crouch";
  // Only read from files without the block `movement`. Metres per second and metres.
  float walkSpeed=1.6f;
  float runSpeed=3.7f;
  float jumpHeight=.9f;
  RigSettings rig;           // a body from another program
  CharacterMovement movement=PersonMovement();
  PlayerCamera camera=PersonCamera();
  LifeSettings life;         // feet, eyes, breathing
};
BOOST_DESCRIBE_STRUCT(PersonFile,(),(name,templateCharacter,body,look,scale,moves,states,walkSpeed,runSpeed,jumpHeight,rig,movement,camera,life))

// Names of all person files, without folder and ending. Template characters first, then by name.
std::vector<std::string> PersonFiles();
void SortPersons(std::vector<std::string>& files);  // into this order
// The template character: the first of them whose file and body are in order. He plays new levels, and projects without a player of
// their own. Empty: there is none. `name`: what he is called.
std::string TemplatePerson(std::string* name=nullptr);
bool LoadPerson(const std::string& file,PersonFile& out,std::string& error);
bool SavePerson(const std::string& file,const PersonFile& person,std::string& error);
// The move she plays for idle, walk, run and so on.
std::string MoveOf(const PersonFile& person,const std::string& use);
// After a move got another name: everybody who plays it goes on with it.
void MoveRenamed(const std::string& from,const std::string& to);
// Sets it in her file and makes her states again. The rest of the file stays as it is.
bool SetPersonMove(const std::string& file,const std::string& use,const std::string& move,std::string& error);
// The same on every computer, so a level finds the person again.
std::string PersonId(const std::string& file);
// Whose mesh this is, or who an actor is. Empty: nobody from assets/people.
std::string PersonOf(const std::string& modelId);
std::string PersonOf(const ActorAsset& actor);
// The values of the person with this mesh, as last read from her file or set by TryPerson. Null: no person. From any thread.
std::shared_ptr<const PersonFile> PersonWith(const std::string& modelId);
// Other values for the running game, without a file.
void TryPerson(const std::string& modelId,const PersonFile& person);
// A file name nobody has yet, made from a name: "Old Baker" becomes old_baker, then old_baker2.
std::string FreePersonFile(const std::string& name);
// Takes a person away without losing anything: her files go to assets/people/deleted and come back from there.
bool RetirePerson(const std::string& file,std::string& error);
bool ReturnPerson(const std::string& file,std::string& error);

// Body and moves into the asset catalogue. Does nothing when they are already there and no source changed.
bool ImportPerson(const std::string& file,std::string& error,bool* made=nullptr);
// What was found in the file of her body, after ImportPerson, also when that failed.
BodyReport PersonBody(const std::string& file);
// Writes movement and camera of a player into the file of the person of the same name. True when there is such a person.
bool KeepPersonSettings(const std::string& file,const ActorAsset& player,std::string& error);
// The whole person: ImportPerson, her board and her player file. What was set in the editor on that player stays,
// apart from the values of the person file.
bool MakePerson(const std::string& file,std::string& error);
// Somebody who stands in a level: assets/<file>_person.actor.json, an actor named like the file. Needs MakePerson before.
bool MakePersonActor(const std::string& file,ActorAsset& out,std::string& path,std::string& error);
// Before a level is shown: every person it uses is there, and the level has her present mesh.
void PreparePersons(Scene& scene,const ActorAsset& player,const std::vector<ActorAsset>& actors);

// The player file of a level, next to `usual`. Levels without a choice use the usual one, and where that is missing the template
// character. A person who has no player file yet gets it here, and so does one whose body file is another one since it was made.
std::string LevelPlayerPath(const std::string& usual,const Scene& scene);
// Who plays when there is no player file or it cannot be read: the template character, else a camera without a body.
ActorAsset StandInPlayer();
// Players there are to choose from: file names without ending, in the order of PersonFiles.
std::vector<std::string> PlayerFiles(const std::string& usual);
}
