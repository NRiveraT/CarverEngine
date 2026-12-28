#include "PeopleLook.h"

#include <engine/scene/MoveLibrary.h>
#include <engine/scene/Skeleton.h>
#include <game/LookParts.h>
#include <game/PersonWear.h>

#include <glm/gtc/packing.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <chrono>

namespace cave {
namespace {
float took=0;
// How far clothes and skin are drawn in where something lies over them. That takes most of the time and hardly changes
// while a slider moves: it is found once and goes along.
struct Under {
  std::string of;
  std::vector<glm::vec3> at,normal;
} under;
uint64_t passing=0; // the body of the last call. Its moves are not needed any more after the next one
}
float FollowTime() { return took; }

void FollowLook(App& app,PeopleEditor& people)
{
  const auto* model=people.Model(app);
  const auto* mesh=model?model->Geometry():nullptr;
  if (!mesh || !mesh->skin || !people.person.look.made) return;
  const auto began=std::chrono::steady_clock::now();
  auto look=people.person.look;
  Dress(look);
  LookBody body;
  std::vector<LookPart> parts;
  std::string error;
  if (!ShapeBody(look,body,error) || !LookParts(look,body,parts,error,true)) {people.Say(error);return;}
  const auto& old=*mesh->skin;
  size_t points=0;
  for (const auto& p:parts) points+=p.at.size();
  const auto bones=BodyBones();
  if (points!=old.source.size() || points!=old.influences.size() || parts.size()!=model->slots.size() || old.nodes.size()!=bones.size() ||
      old.joints.size()!=bones.size()) return;

  if (passing && old.bodyKey==passing) ForgetBody(old);
  if (const auto of=people.file+"/"+std::to_string(people.Version())+json(look.worn).dump();under.of!=of || under.at.size()!=points) {
    std::vector<LookPart> whole;
    if (!LookParts(look,body,whole,error)) {people.Say(error);return;}
    under={of,{},{}};
    for (size_t k=0;k<parts.size();++k) for (size_t i=0;i<parts[k].at.size();++i) {
      const bool there=k<whole.size() && whole[k].at.size()==parts[k].at.size();
      under.at.push_back(there?whole[k].at[i]-parts[k].at[i]:glm::vec3(0));
      under.normal.push_back(there?whole[k].normal[i]-parts[k].normal[i]:glm::vec3(0));
    }
  }
  auto rig=std::make_shared<Skeleton>(old);
  rig->bodyKey=0; // another body: the move on screen is fitted to it at once, so that her feet stay on the ground
  size_t n=0;
  for (const auto& p:parts) for (size_t i=0;i<p.at.size();++i,++n) {
    auto& v=rig->source[n];
    v.position=p.at[i]+under.at[n];
    const auto normal=p.normal[i]+under.normal[n];
    v.normal=glm::length(normal)>1e-4f?glm::normalize(normal):p.normal[i];
    v.texcoord=glm::packHalf2x16(p.uv[i]);
  }
  const auto turn=BodyTurns(body.joints);
  std::vector<glm::mat4> world(bones.size());
  for (size_t i=0;i<bones.size();++i) {
    world[i]=glm::mat4_cast(turn[i]);
    world[i][3]=glm::vec4(body.joints[i],1);
    auto& node=rig->nodes[i];
    node.local=bones[i].parent<0?world[i]:glm::inverse(world[bones[i].parent])*world[i];
    node.translation=glm::vec3(node.local[3]);
    const auto q=glm::normalize(glm::quat_cast(glm::mat3(node.local)));
    node.rotation={q.x,q.y,q.z,q.w};
    rig->joints[i].inverseBind=glm::inverse(world[i]);
    for (int c=0;c<4;++c) {node.local[c].w=c==3?1.f:0.f;rig->joints[i].inverseBind[c].w=c==3?1.f:0.f;}
  }
  rig->FindClip(people.move);
  passing=rig->bodyKey;
  auto next=std::make_shared<MeshData>();
  next->vertices=rig->source; // the resting pose is the way she was made
  next->indices=mesh->indices;
  next->skin=std::move(rig);
  model->mesh=std::move(next);
  // Skin, eyes and plain colours. Another skin picture comes with the finished person.
  auto& materials=app.showroom->scene.materials;
  for (size_t i=0;i<parts.size();++i)
    for (auto& m:materials.entries) if (m.name==model->slots[i].material) m.baseColor.rgb=parts[i].colour;
  app.RenewPoses(model->revision);
  took=std::chrono::duration<float,std::milli>(std::chrono::steady_clock::now()-began).count();
}
} // namespace cave
