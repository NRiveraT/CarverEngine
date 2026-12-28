#pragma once
// A person from another program: her bones get the names, the parents and the axes of Carver's skeleton, so that every
// move, state and tool works on her. A model without bones gets that skeleton and weights from a few points on its body.
#include <engine/reflect/Reflect.h>
#include <engine/scene/MeshData.h>

#include <glm/gtc/quaternion.hpp>

#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace cave {
struct Skeleton;

// Carver's skeleton at rest: metres, feet on the ground, looks along +Z, her left is +X. Parents come first.
struct BodyBone { const char* name; int parent; glm::vec3 at; glm::quat turn; };
std::span<const BodyBone> BodyBones();
int BodyBoneOf(std::string_view name);  // -1 when there is none of that name
// The axes of the bones when they begin at other places: turned with the arms, legs and fingers of that body.
std::vector<glm::quat> BodyTurns(const std::vector<glm::vec3>& at,const std::vector<bool>& have={});

// The block "rig" of a person file. Everything left out is found by Carver.
struct RigSettings {
  bool own=false;                            // the body comes from another program
  std::map<std::string,std::string> bones;   // our bone, its bone. Only what was put right by hand, "-" for none
  std::string stance;                        // "T" or "A" stands her straight like that, empty keeps her own stance
  std::map<std::string,glm::vec3> turns;     // degrees about the axes of the world, corrections of the stance
  float height=0;                            // centimetres, 0 as the file says
  float foot=0;                              // centimetres, up or down on the ground
  float front=0;                             // degrees, when she looks the wrong way
  bool fingers=true;
  std::map<std::string,glm::vec3> points;    // a model without bones: places in parts of her height, see BodyPoints
};
BOOST_DESCRIBE_STRUCT(RigSettings,(),(own,bones,stance,turns,height,foot,front,fingers,points))

// What was found in the file, for the tool Rig. Places in metres, as the finished person stands.
struct BodyReport {
  struct Bone { std::string name; int parent=-1; glm::vec3 at{0}; std::string ours; };
  std::vector<Bone> bones;            // the bones of the file
  std::vector<std::string> missing;   // bones of ours that had to be made up
  std::vector<std::string> lacks;     // arm and leg bones nobody found: she has bones made from points until they are named
  std::map<std::string,glm::vec3> points;
  std::vector<std::string> face;      // clips made from shape keys
  std::string stance;                 // how the model was made: "T", "A" or "own"
  float made=0;                       // centimetres, before a height was chosen
  float height=0;                     // centimetres, now
  bool skeleton=true;                 // false: the bones were made from points
  bool named=true;                    // false: the names said nothing, the shape decided
  glm::quat turned{1,0,0,0};          // from the axes of the file, not saved
};
BOOST_DESCRIBE_STRUCT(BodyReport::Bone,(),(name,parent,at,ours))
BOOST_DESCRIBE_STRUCT(BodyReport,(),(bones,missing,lacks,face,points,stance,made,height,skeleton,named))

// Names of the points a model without bones needs. The ones with _r mirror the ones with _l.
std::span<const char* const> BodyPoints();
// The middle of the body, front to back, behind this place on the picture from the front.
glm::vec3 InsideBody(const MeshData& mesh,glm::vec3 at,float tall);

struct SourceBones {
  std::vector<std::string> name;
  std::vector<int> parent;       // parents come first
  std::vector<glm::vec3> at;
  std::vector<bool> used;        // moves some of the skin
};
// For every bone of BodyBones the bone of the file, or -1. By name, and by the shape of the tree where names fail.
std::vector<int> FindBodyBones(const SourceBones& bones,bool& named);

// Shape keys of a face: how far every vertex goes when the eyes are closed and when the mouth is open, or nothing. Each
// becomes one bone under the head and a clip of one second, "face_blink" and "face_mouth", that moves it from 0 to 1.
struct FaceShapes { std::vector<glm::vec3> blink,mouth; };
// "eyeBlinkLeft", "Fcl_EYE_Close", "jawOpen" ... 1 blink, 2 mouth, 0 something else.
int FaceShapeOf(std::string name);

// `mesh` and `rig` as they were read. Throws std::runtime_error with a plain sentence when nothing can be made of it.
void FitBody(MeshData& mesh,std::shared_ptr<Skeleton>& rig,const RigSettings& settings,BodyReport& report,const FaceShapes* face=nullptr);
} // namespace cave
