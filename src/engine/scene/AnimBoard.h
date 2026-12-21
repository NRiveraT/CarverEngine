#pragma once
#include "Model.h"
#include <engine/Paths.h>
#include <engine/core/Files.h>
#include <fstream>
#include <map>

namespace cave {
// State zero evaluates the base blend space. Edges are tested in authored order.
struct PoseState {
  std::string name,clip;
  float x=240,y=40;
};
BOOST_DESCRIBE_STRUCT(PoseState,(),(name,clip,x,y))
struct PoseEdge {
  int from=0,to=0,input=0;
  bool less=false;
  float threshold=.5f,seconds=.15f;

  // Existing boards encode "falling < 0.5" as less. Keep that polarity
  // on disk so old boards round-trip without adding another condition field.
  bool IsBoolean() const { return input==2; }
  bool Expected() const { return !less; }
  bool Matches(float speed,float signal,bool falling) const {
    if (IsBoolean()) return falling==Expected();
    const float value=input==0?speed:signal;
    return less ? value<threshold : value>=threshold;
  }
};
BOOST_DESCRIBE_STRUCT(PoseEdge,(),(from,to,input,less,threshold,seconds))
struct AnimBoard {
  std::vector<PoseState> states;
  std::vector<PoseEdge> edges;
  float baseX=15,baseY=40;
  void Step(JointPose& p,float dt,float signal,bool falling) const {
    if (p.state<0 || p.state>int(states.size())) p.state=0;
    if (p.fade<1) {
      p.fade=std::min(1.f,p.fade+dt/std::max(.001f,p.fadeSeconds));
      return;
    }
    for (const auto& e:edges) if (e.from==p.state && e.to>=0 && e.to<=int(states.size())) {
      if (e.Matches(p.travel,signal,falling)) {
        p.previousState=p.state;
        p.state=e.to;
        p.fade=e.seconds>0?0.f:1.f;
        p.fadeSeconds=e.seconds;
        p.previousCursor=p.cursor;
        p.cursor=0;
        return;
      }
    }
  }
  JointPose Sample(const JointPose& p) const {
    auto result=Evaluate(p.travel);
    auto dominant=result.blend>.5f && !result.blendClip.empty()?result.blendClip:result.clip;
    if (p.state>0 && p.state<=int(states.size())) {
      result.clip=states[p.state-1].clip;result.blendClip.clear();result.blend=0;
    }
    if (p.fade<1 && p.previousState>=0 && p.previousState<=int(states.size())) {
      result.blendClip=p.state==0?dominant:result.clip;
      result.clip=p.previousState?states[p.previousState-1].clip:dominant;
      result.blend=p.fade;
      result.previousCursor=p.previousCursor;
    }
    if (p.state || p.fade<1) result.stride=false;
    return result;
  }
  std::string name,modelId,modelName;
  JointPose output;
  std::string run,layerClip,layerBone,aimBone,ikTip,socket;
  float walkAt=2,runAt=5,transition=.15f,marker=.5f;
  bool locomotion=false,driveRoot=false;
  // One-dimensional blend space. Old two-clip assets retain their manual weight.
  JointPose Evaluate(float speed) const {
    auto p=output;
    p.stride=locomotion && p.loop;
    if (locomotion && walkAt>0 && runAt>walkAt) {
      if (speed<=walkAt) p.blend=glm::clamp(speed/walkAt,0.f,1.f);
      else {
        p.clip=output.blendClip;
        p.blendClip=run;
        p.blend=glm::clamp((speed-walkAt)/(runAt-walkAt),0.f,1.f);
      }
    }
    p.layerClip=layerClip;p.layerBone=layerBone;p.aimBone=aimBone;p.ikTip=ikTip;
    return p;
  }
  bool Matches(const ModelAsset& asset) const {
    return modelId.empty() ? asset.name==modelName : asset.assetId==modelId;
  }
  bool Valid(const Skeleton& rig) const {
    if (states.size()>16 || edges.size()>48) return false;
    for (auto& state:states) if (state.name.empty() || !rig.FindClip(state.clip)) return false;
    for (auto& e:edges) if (e.from<0 || e.to<0 || e.from==e.to || e.from>int(states.size()) ||
      e.to>int(states.size()) || e.input<0 || e.input>2 || e.seconds<0 || e.seconds>10) return false;
    auto bone=[&](const std::string& name) {
      return name.empty() || std::any_of(rig.nodes.begin(),rig.nodes.end(),[&](auto& n){return name==n.name;});
    };
    if (!bone(socket) || !bone(aimBone) || !bone(ikTip) || !bone(layerBone) || !bone(output.lockedRoot) ||
        (driveRoot && output.lockedRoot.empty())) return false;
    return (!locomotion || (walkAt>0 && runAt>walkAt && rig.FindClip(run) && rig.FindClip(output.blendClip))) &&
      (layerClip.empty() || (!layerBone.empty() && rig.FindClip(layerClip))) &&
      transition>=0 && transition<=5 && marker>=0 && marker<=1 &&
      !name.empty() && name.size()<=128 && output.board.empty() &&
      output.speed>=.05f && output.speed<=4 && output.blend>=0 && output.blend<=1 &&
      rig.FindClip(output.clip) && (output.blendClip.empty() || rig.FindClip(output.blendClip));
  }
};
BOOST_DESCRIBE_STRUCT(AnimBoard,(),(name,modelId,modelName,output,locomotion,run,walkAt,runAt,transition,marker,layerClip,layerBone,aimBone,ikTip,socket,driveRoot,states,edges,baseX,baseY))

// Main thread only. Never read files in the per-draw lookup.
struct AnimLibrary {
  std::map<std::string,AnimBoard> entries;
  std::filesystem::path dir=ProjectRoot()/"assets"/"animboards";
  static bool Safe(const std::string& id) {
    return !id.empty() && id.size()<=32 && id.find_first_not_of("0123456789abcdefABCDEF-")==std::string::npos;
  }
  AnimLibrary() {
    std::error_code ec;
    for (std::filesystem::directory_iterator it(dir,ec),end; !ec && it!=end && entries.size()<256;it.increment(ec)) {
      auto path=it->path();
      auto id=path.stem().string();
      if (path.extension()!=".animboard" || !Safe(id) || it->file_size(ec)>16384) continue;
      try {
        std::ifstream in(path);
        auto board=json::parse(in).get<AnimBoard>();
        if (!board.name.empty() && board.name.size()<=128) entries.emplace(id,std::move(board));
      } catch (const std::exception&) {}
    }
  }
  bool Save(const std::string& id,const AnimBoard& board) {
    if (!Safe(id) || (!entries.contains(id) && entries.size()>=256)) return false;
    std::error_code ec;
    std::filesystem::create_directories(dir,ec);
    auto text=json(board).dump(2);
    if (ec || text.size()>16384 || !WriteFileAtomic((dir/(id+".animboard")).string(),text)) return false;
    entries[id]=board;
    return true;
  }
};
inline AnimLibrary& Boards() { static AnimLibrary library;return library; }
inline const JointPose& ResolveBoard(const ModelAsset& asset,const JointPose& pose) {
  if (pose.board.empty()) return pose;
  const auto& entries=Boards().entries;
  auto it=entries.find(pose.board);
  if (it!=entries.end() && it->second.Matches(asset) && asset.Geometry() && asset.Geometry()->skin &&
      it->second.Valid(*asset.Geometry()->skin)) return it->second.output;
  return pose;
}
inline JointPose EvaluatePose(const ModelAsset& asset,const JointPose& input) {
  if (&ResolveBoard(asset,input)==&input) return input;
  auto result=Boards().entries.at(input.board).Sample(input);
  result.aim=input.aim;
  result.layerWeight=input.layerWeight;
  result.ikTarget=input.ikTarget;
  result.ikWeight=input.ikWeight;
  result.stream=input.stream;
  result.cursor=result.stride && input.cursor>=0?input.cycle:input.cursor;
  return result;
}
}
