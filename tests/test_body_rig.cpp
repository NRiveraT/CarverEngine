// Bodies from other programs: their bones are recognised by name or by shape, and a model without bones gets some.
#include <doctest/doctest.h>

#include <engine/scene/BodyRig.h>
#include <engine/scene/Skeleton.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>

using namespace cave;

namespace {
// Carver's own skeleton with the names of another program. A name that comes back empty leaves the bone out.
SourceBones Named(const std::function<std::string(std::string part,int side,int finger,int joint)>& name)
{
  SourceBones out;
  std::vector<int> now(BodyBones().size(),-1);
  const char* fingers[]={"thumb","index","middle","ring","pinky"};
  for (size_t i=0;i<BodyBones().size();++i) {
    const auto& b=BodyBones()[i];
    std::string part=b.name;
    int side=-1,finger=-1,joint=0;
    if (part.ends_with("_l") || part.ends_with("_r")) {side=part.back()=='r';part.resize(part.size()-2);}
    for (int f=0;f<5;++f) if (part.starts_with(fingers[f])) {finger=f;joint=part.back()-'0';}
    const auto theirs=name(part,side,finger,joint);
    int up=b.parent;
    while (up>=0 && now[up]<0) up=BodyBones()[up].parent;
    if (theirs.empty()) continue;
    now[i]=int(out.name.size());
    out.name.push_back(theirs);
    out.parent.push_back(up<0?-1:now[up]);
    out.at.push_back(b.at*100.f);
    out.used.push_back(b.parent>=0);
  }
  return out;
}
void Expect(const SourceBones& s,std::initializer_list<const char*> without={},bool byName=true)
{
  bool named=false;
  const auto found=FindBodyBones(s,named);
  CHECK(named==byName);
  for (size_t i=1;i<BodyBones().size();++i) {
    const auto& b=BodyBones()[i];
    if (std::any_of(without.begin(),without.end(),[&](auto* w){return std::string(b.name).starts_with(w);})) continue;
    INFO(b.name);
    REQUIRE(found[i]>=0);
    INFO(s.name[found[i]]);
    CHECK(glm::distance(s.at[found[i]],b.at*100.f)<.01f);
  }
}
std::string Pick(const std::string& part,std::initializer_list<std::pair<const char*,std::string>> list)
{
  for (const auto& [ours,theirs]:list) if (part==ours) return theirs;
  return {};
}

// A figure of boxes that overlap, with arms held out.
MeshData Figure()
{
  MeshData m;
  const auto box=[&](glm::vec3 lo,glm::vec3 hi) {
    const int n=6;
    for (int axis=0;axis<3;++axis) for (int end=0;end<2;++end) {
      const auto base=uint32_t(m.vertices.size());
      const int u=(axis+1)%3,v=(axis+2)%3;
      for (int i=0;i<=n;++i) for (int j=0;j<=n;++j) {
        glm::vec3 p;
        p[axis]=end?hi[axis]:lo[axis];
        p[u]=glm::mix(lo[u],hi[u],float(i)/n);
        p[v]=glm::mix(lo[v],hi[v],float(j)/n);
        glm::vec3 normal(0);
        normal[axis]=end?1.f:-1.f;
        m.vertices.push_back({p,normal});
      }
      for (uint32_t i=0;i<uint32_t(n);++i) for (uint32_t j=0;j<uint32_t(n);++j) {
        const uint32_t a=base+i*(n+1)+j,b=a+n+1;
        for (uint32_t k:{a,b,b+1,a,b+1,a+1}) m.indices.push_back(k);
      }
    }
  };
  box({-.17f,.86f,-.1f},{.17f,1.5f,.1f});
  box({-.1f,1.48f,-.1f},{.1f,1.78f,.1f});
  for (float s:{-1.f,1.f}) {
    box({std::min(s*.03f,s*.15f),.05f,-.07f},{std::max(s*.03f,s*.15f),.9f,.07f});
    box({std::min(s*.03f,s*.15f),0,-.08f},{std::max(s*.03f,s*.15f),.08f,.2f});
    box({std::min(s*.15f,s*.85f),1.36f,-.05f},{std::max(s*.15f,s*.85f),1.46f,.05f});
  }
  return m;
}
}

TEST_CASE("The bones of the usual programs are recognised by their names")
{
  const auto letter=[](int side){return std::string(side?"R":"L");};
  const auto word=[](int side){return std::string(side?"Right":"Left");};
  const char* F[]={"Thumb","Index","Middle","Ring","Pinky"};
  SUBCASE("Carver, Unreal") Expect(Named([](std::string p,int s,int,int){return s<0?p:p+(s?"_r":"_l");}));
  SUBCASE("Mixamo") Expect(Named([&](std::string p,int s,int f,int j)->std::string {
    if (f>=0) return "mixamorig:"+word(s)+"Hand"+F[f]+std::to_string(j);
    if (s<0) return "mixamorig:"+Pick(p,{{"Root","Armature"},{"pelvis","Hips"},{"spine_01","Spine"},{"spine_02","Spine1"},{"spine_03","Spine2"},{"neck_01","Neck"},{"head","Head"}});
    return "mixamorig:"+word(s)+Pick(p,{{"clavicle","Shoulder"},{"upperarm","Arm"},{"lowerarm","ForeArm"},{"hand","Hand"},{"thigh","UpLeg"},{"calf","Leg"},{"foot","Foot"},{"ball","ToeBase"}});
  }));
  SUBCASE("Rocketbox") Expect(Named([&](std::string p,int s,int f,int j)->std::string {
    if (f>=0) return "Bip01 "+letter(s)+" Finger"+std::to_string(f)+(j>1?std::to_string(j-1):"");
    if (s<0) return Pick(p,{{"Root","Bip01"},{"pelvis","Bip01 Pelvis"},{"spine_01","Bip01 Spine"},{"spine_02","Bip01 Spine1"},{"spine_03","Bip01 Spine2"},{"neck_01","Bip01 Neck"},{"head","Bip01 Head"}});
    return "Bip01 "+letter(s)+" "+Pick(p,{{"clavicle","Clavicle"},{"upperarm","UpperArm"},{"lowerarm","Forearm"},{"hand","Hand"},{"thigh","Thigh"},{"calf","Calf"},{"foot","Foot"},{"ball","Toe0"}});
  }));
  SUBCASE("VRM") Expect(Named([&](std::string p,int s,int f,int j)->std::string {
    if (f>=0) return "J_Bip_"+letter(s)+"_"+(f==4?"Little":F[f])+std::to_string(j);
    if (s<0) return Pick(p,{{"Root","Root"},{"pelvis","J_Bip_C_Hips"},{"spine_01","J_Bip_C_Spine"},{"spine_02","J_Bip_C_Chest"},{"spine_03","J_Bip_C_UpperChest"},{"neck_01","J_Bip_C_Neck"},{"head","J_Bip_C_Head"}});
    return "J_Bip_"+letter(s)+"_"+Pick(p,{{"clavicle","Shoulder"},{"upperarm","UpperArm"},{"lowerarm","LowerArm"},{"hand","Hand"},{"thigh","UpperLeg"},{"calf","LowerLeg"},{"foot","Foot"},{"ball","ToeBase"}});
  }));
  SUBCASE("Rigify") Expect(Named([&](std::string p,int s,int f,int j)->std::string {
    if (f>=0) return std::string("DEF-")+(f?"f_":"")+(f==0?"thumb":f==1?"index":f==2?"middle":f==3?"ring":"pinky")+".0"+std::to_string(j)+"."+letter(s);
    if (s<0) return Pick(p,{{"Root","root"},{"pelvis","DEF-spine"},{"spine_01","DEF-spine.001"},{"spine_02","DEF-spine.002"},{"spine_03","DEF-spine.003"},{"neck_01","DEF-spine.004"},{"head","DEF-spine.006"}});
    return "DEF-"+Pick(p,{{"clavicle","shoulder"},{"upperarm","upper_arm"},{"lowerarm","forearm"},{"hand","hand"},{"thigh","thigh"},{"calf","shin"},{"foot","foot"},{"ball","toe"}})+"."+letter(s);
  }));
  SUBCASE("MakeHuman") Expect(Named([&](std::string p,int s,int f,int j)->std::string {
    if (f>=0) return "finger"+std::to_string(f+1)+"-"+std::to_string(j)+"."+letter(s);
    if (s<0) return Pick(p,{{"pelvis","root"},{"spine_01","spine05"},{"spine_02","spine03"},{"spine_03","spine01"},{"neck_01","neck01"},{"head","head"}});
    return Pick(p,{{"clavicle","clavicle"},{"upperarm","upperarm01"},{"lowerarm","lowerarm01"},{"hand","wrist"},{"thigh","upperleg01"},{"calf","lowerleg01"},{"foot","foot"},{"ball","toe1-1"}})+"."+letter(s);
  }));
  SUBCASE("Quaternius, few bones") Expect(Named([&](std::string p,int s,int f,int)->std::string {
    if (f>=0) return {};
    if (s<0) return Pick(p,{{"Root","Body"},{"pelvis","Hips"},{"spine_01","Abdomen"},{"spine_03","Torso"},{"neck_01","Neck"},{"head","Head"}});
    return Pick(p,{{"clavicle","Shoulder"},{"upperarm","UpperArm"},{"lowerarm","LowerArm"},{"hand","Fist"},{"thigh","UpperLeg"},{"calf","LowerLeg"},{"foot","Foot"}})+"."+letter(s);
  }),{"spine_02","ball","thumb","index","middle","ring","pinky"});
}

TEST_CASE("Bones without a telling name are recognised by their places")
{
  int number=0;
  Expect(Named([&](std::string,int,int,int){return "Bone."+std::to_string(number++);}),{"neck","head","thumb","index","middle","ring","pinky"},false);
}

TEST_CASE("A model without bones gets a skeleton whose skin follows the near bones")
{
  auto mesh=Figure();
  const auto before=mesh.vertices;
  std::shared_ptr<Skeleton> rig;
  BodyReport report;
  FitBody(mesh,rig,{true},report);
  REQUIRE(rig);
  CHECK(!report.skeleton);
  CHECK(report.stance=="T");
  CHECK(report.height==doctest::Approx(178).epsilon(.01));
  Skeleton::Leg legs[2];
  CHECK(rig->Legs(legs));
  const auto share=[&](size_t v,std::initializer_list<const char*> names) {
    float sum=0;
    for (int k=0;k<4;++k) if (rig->influences[v].weight[k]) {
      const auto& bone=rig->nodes[rig->joints[rig->influences[v].joint[k]].node].name;
      if (std::any_of(names.begin(),names.end(),[&](auto* n){return bone.starts_with(n);})) sum+=rig->influences[v].weight[k]/65535.f;
    }
    return sum;
  };
  for (size_t i=0;i<before.size();++i) {
    int sum=0;
    for (auto w:rig->influences[i].weight) sum+=w;
    REQUIRE(std::abs(sum-65535)<4);
    const auto p=before[i].position;
    if (p.x>.8f) CHECK(share(i,{"hand_l","lowerarm_l"})>.95f);
    if (p.x>.05f && p.y<.4f) CHECK(share(i,{"thigh_r","calf_r","foot_r","ball_r"})<.12f); // not through the air to the other leg
    if (p.y>1.7f) CHECK(share(i,{"head"})>.8f);
  }
  // At rest nothing moves.
  rig->source=mesh.vertices;
  std::vector<glm::mat4> palette;
  std::vector<Vertex> shown;
  REQUIRE(rig->Palette({},palette));
  REQUIRE(rig->Apply(palette,shown));
  for (size_t i=0;i<shown.size();++i) CHECK(glm::distance(shown[i].position,mesh.vertices[i].position)<.001f);
}

TEST_CASE("A solid block takes no longer than a person")
{
  MeshData m;
  for (int i=0;i<8;++i) m.vertices.push_back({glm::vec3(i&1?.5f:-.5f,i&2?1.25f:0.f,i&4?.5f:-.5f),{0,1,0}});
  m.indices={0,2,1,1,2,3, 4,5,6,5,7,6, 0,1,4,1,5,4, 2,6,3,3,6,7, 0,4,2,2,4,6, 1,3,5,3,7,5};
  std::shared_ptr<Skeleton> rig;
  BodyReport report;
  const auto start=std::chrono::steady_clock::now();
  FitBody(m,rig,{true},report);
  CHECK(std::chrono::duration<float>(std::chrono::steady_clock::now()-start).count()<10);
  REQUIRE(rig);
  CHECK(rig->influences.size()==m.vertices.size());
}

TEST_CASE("Size, front and stance of a foreign body are set in its person file")
{
  auto mesh=Figure();
  for (auto& v:mesh.vertices) {v.position=glm::vec3(-v.position.x,v.position.y,-v.position.z)*100.f;v.normal=glm::vec3(-v.normal.x,v.normal.y,-v.normal.z);}
  std::shared_ptr<Skeleton> rig;
  BodyReport report;
  RigSettings settings{true};
  settings.height=190;
  settings.stance="A";
  FitBody(mesh,rig,settings,report);
  CHECK(report.made==doctest::Approx(178).epsilon(.01));
  float top=0,front=0;
  for (const auto& v:mesh.vertices) {top=std::max(top,v.position.y);if (v.position.y<.05f) front=std::max(front,v.position.z);}
  CHECK(top==doctest::Approx(1.9f).epsilon(.01));
  CHECK(front>.15f); // the toes point to +Z again
  std::vector<glm::mat4> world;
  for (const auto& n:rig->nodes) world.push_back(n.parent<0?n.local:world[n.parent]*n.local);
  const auto at=[&](const char* name){for (size_t i=0;i<world.size();++i) if (rig->nodes[i].name==name) return glm::vec3(world[i][3]);return glm::vec3(NAN);};
  CHECK(at("hand_l").x>0);
  CHECK(at("hand_l").y<at("upperarm_l").y-.3f); // the arms hang down like the ones of the reference
}

TEST_CASE("Shape keys of a face become clips that close the eyes and open the mouth")
{
  CHECK(FaceShapeOf("eyeBlinkLeft")==1);
  CHECK(FaceShapeOf("Fcl_EYE_Close")==1);
  CHECK(FaceShapeOf("jawOpen")==2);
  CHECK(FaceShapeOf("browInnerUp")==0);
  auto mesh=Figure();
  FaceShapes face;
  face.blink.resize(mesh.vertices.size());
  int moved=0;
  for (size_t i=0;i<mesh.vertices.size();++i) if (mesh.vertices[i].position.y>1.7f) {face.blink[i]={0,-.01f,0};++moved;}
  REQUIRE(moved>4);
  std::shared_ptr<Skeleton> rig;
  BodyReport report;
  FitBody(mesh,rig,{true},report,&face);
  REQUIRE(report.face==std::vector<std::string>{"face_blink"});
  rig->source=mesh.vertices;
  JointPose pose;
  pose.clip="face_blink";
  pose.loop=false;
  std::vector<glm::mat4> palette;
  std::vector<Vertex> shown;
  REQUIRE(rig->Pose(pose,palette,1.f));
  REQUIRE(rig->Apply(palette,shown));
  for (size_t i=0;i<shown.size();++i) CHECK(glm::distance(shown[i].position-mesh.vertices[i].position,face.blink[i])<.002f);
}

TEST_CASE("A skeleton that is no body still becomes a person, and says which bones to show")
{
  auto mesh=Figure();
  auto rig=std::make_shared<Skeleton>();
  rig->nodes.push_back({"thing",-1,glm::mat4(1)});
  rig->joints.push_back({0,glm::mat4(1)});
  rig->influences.resize(mesh.vertices.size());
  for (auto& i:rig->influences) i.weight[0]=65535;
  BodyReport report;
  FitBody(mesh,rig,{true},report);
  CHECK(report.skeleton);
  CHECK(!report.lacks.empty());
  Skeleton::Leg legs[2];
  CHECK(rig->Legs(legs));
}
