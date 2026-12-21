#pragma once
#include "MeshData.h"
#include <string>
#include <span>

namespace cave {
struct MotionSettings {
  std::string bone;
  int origin=0; // first frame, reference pose, zero
  bool overrideBoard=false,enable=false,force=false,rotation=false,vertical=false;
};
BOOST_DESCRIBE_STRUCT(MotionSettings,(),(bone,origin,overrideBoard,enable,force,rotation,vertical))
struct Skeleton {
  static constexpr size_t maxNodes=512, maxJoints=256, maxVertices=160000;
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
  struct Clip {
    std::string name;
    float duration=0;
    std::vector<Track> tracks;
    mutable MotionSettings motion; // editor metadata, outside immutable skin bytes
    mutable int automatic=-2;
  };
  static constexpr size_t maxClips=128,maxTracks=4096,maxKeys=131072;
  std::vector<Clip> clips;
  int MotionNode(const Clip& clip,const std::string& fallback) const;
  bool MotionFile(const std::string& id,bool save) const;
  const Clip* FindClip(const std::string& name) const;
  std::vector<Node> nodes;
  std::vector<Joint> joints;
  std::vector<Influence> influences;
  std::vector<Vertex> source;
  float scale=1;

  // Parent-first local matrices. Empty input selects the authored rest pose.
  bool Palette(std::span<const glm::mat4> locals,std::vector<glm::mat4>& out) const;
  bool Pose(const JointPose& pose,std::vector<glm::mat4>& out,float seconds=0,glm::mat4* socket=nullptr,std::string_view socketName={}) const;
  bool Deform(size_t index,std::span<const glm::mat4> palette,Vertex& result) const;
  bool Apply(std::span<const glm::mat4> palette,std::vector<Vertex>& vertices) const;
};
} // namespace cave
