#pragma once
#include "MeshData.h"
#include <map>
#include <memory>
#include <string>
#include <span>

namespace cave {
struct MotionSettings {
  std::string bone;
  int origin=0; // first frame, reference pose, zero
  bool overrideBoard=false,enable=false,force=false,rotation=false,vertical=false;
};
BOOST_DESCRIBE_STRUCT(MotionSettings,(),(bone,origin,overrideBoard,enable,force,rotation,vertical))
class BodyMotion;
struct Skeleton {
  // Only a broken file has more. Memory on the graphics card is the real limit, see Gpu::Bend.
  static constexpr size_t maxNodes=8192, maxJoints=4096, maxVertices=500000;
  struct Node {
    std::string name;
    int parent=-1;
    glm::mat4 local{1};
    glm::vec3 translation{},scale{1};
    glm::vec4 rotation{0,0,0,1};
  };
  struct Joint {
    uint32_t node;
    glm::mat4 inverseBind{1};
  };
  struct Influence {
    uint16_t joint[4]{};
    uint16_t weight[4]{}; // zero sum marks a rigid vertex in a mixed model
  };
  struct Track {
    enum Path : uint32_t { Translation, Rotation, Scale };
    enum Mode : uint32_t { Linear, Step, Cubic };
    uint32_t node=0,path=0,mode=0;

    std::vector<float> times;
    std::vector<glm::vec4> values;
    glm::vec4 Sample(float time) const;
    bool Valid(size_t nodeCount) const;
  };
  // What a clip does with the feet, read from the clip itself (GaitOf). `down` has one entry per 1/60 s:
  // bit 0 while the left foot stands on the ground, bit 1 for the right one.
  struct Gait {
    bool feet=false;  // the skeleton has two legs
    float speed=0;    // metres per second at which the feet do not slide, 0 for a clip that stays in place
    glm::vec3 way{};  // metres per second and where to, on the ground
    std::vector<uint8_t> down;
    // A clip of a skeleton without known feet counts as moving, as all clips did before the feet were looked at.
    bool Moves() const { return !feet || speed>.2f; }
  };
  struct Clip {
    std::string name;
    float duration=0;
    std::vector<Track> tracks;
    mutable MotionSettings motion; // editor metadata, outside immutable skin bytes
    mutable int automatic=-2;
    mutable std::shared_ptr<const Gait> gait; // made when first asked for
  };
  // Translation, rotation and scale of one node while a pose is put together.
  struct Bone {
    glm::vec4 v[3];
    bool changed=false;
  };
  struct Leg { int thigh=-1,calf=-1,foot=-1,ball=-1; };
  static constexpr size_t maxClips=4096,maxTracks=65536,maxKeys=4194304;
  std::vector<Clip> clips;
  int MotionNode(const Clip& clip,const std::string& fallback) const;
  bool MotionFile(const std::string& id,bool save) const;
  // The clip of this name in the mesh, or else the move of that name in the library, fitted to this body (MoveLibrary.h).
  // "=walk" is the move of exactly that name, whatever this person plays for walking.
  const Clip* FindClip(const std::string& name) const;
  mutable std::map<std::string,std::vector<float>> masks; // MaskOf, made when first asked for
  mutable std::string topBone;                            // above the hips, moves the whole body
  mutable bool topKnown=false;
  const Clip* OwnClip(const std::string& name) const;
  std::vector<Node> nodes;
  std::vector<Joint> joints;
  std::vector<Influence> influences;
  std::vector<Vertex> source;
  float scale=1;
  mutable std::string owner; // the asset this body belongs to: a person may play another move for "walk" than the others
  mutable uint64_t bodyKey=0; // which body this is for the move library, 0 until it was asked

  // Parent-first local matrices. Empty input selects the authored rest pose.
  bool Palette(std::span<const glm::mat4> locals,std::vector<glm::mat4>& out) const;
  // `body` carries one person from picture to picture: moves change without a jump and standing feet stay where they are.
  bool Pose(const JointPose& pose,std::vector<glm::mat4>& out,float seconds=0,glm::mat4* socket=nullptr,std::string_view socketName={},
            BodyMotion* body=nullptr) const;
  // The clips of a pose mixed at one moment, before anything is bent.
  void Sample(const JointPose& pose,float seconds,std::vector<Bone>& out) const;
  // 0 for a bone on the left, 1 on the right, -1 for all others.
  static int SideOf(std::string bone);
  // Left and right, found by the usual bone names. False without two complete legs.
  bool Legs(Leg out[2]) const;
  // The joint of the head, -1 without one.
  int HeadJoint() const;
  // Turns the hips by `degrees` to the right and the back up to the chest the other way, so the legs walk sideways
  // under a chest that looks ahead (orientation warping). Lowers the hips by `sink` metres.
  void Warp(float degrees,float sink,std::vector<glm::mat4>& local) const;
  const Gait& GaitOf(const Clip& clip) const;
  // Which feet the pose wants on the ground, bits as in Gait::down.
  int FeetDown(const JointPose& pose,float seconds) const;
  // The moment of a walk, 0..1, whose legs are most like the ones of a pose that is on screen: a landing goes on
  // with the foot that is in front already.
  float NearestStride(const JointPose& walk,const std::vector<glm::mat4>& shown,float otherwise) const;
  bool Deform(size_t index,std::span<const glm::mat4> palette,Vertex& result) const;
  bool Apply(std::span<const glm::mat4> palette,std::vector<Vertex>& vertices) const;
};
} // namespace cave
