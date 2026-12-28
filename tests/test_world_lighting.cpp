#include <cstdio>
#include <engine/scene/AnimBoard.h>
#include <game/Gameplay.h>
#include <glm/gtc/packing.hpp>
#include <engine/gpu/ProbeDebug.h>
#include <engine/ViewOptions.h>
#include <carver/ProbeFilter.h>
#include <carver/ProbeUpdates.h>
#include <doctest/doctest.h>
#include <carver/WorldLighting.h>
#include <engine/Paths.h>
#include <engine/scene/Picking.h>
#include <engine/scene/ModelUse.h>
#include <engine/scene/FogFloor.h>
#include <engine/scene/ActorPick.h>
#include <chrono>
#include <filesystem>
#include <fstream>

using namespace cave;
using namespace cave::carver;
#include <engine/scene/Content.h>
#include <engine/scene/TextureDetail.h>

// The clip that counts most in what a body shows.
static std::string Loudest(const cave::JointPose& pose)
{
  std::string best;
  float most=0;
  if (!pose.mix.empty()) for (const auto& p:pose.mix[0].plays) if (p.weight>most) {most=p.weight;best=p.clip;}
  return best;
}

TEST_CASE("Detail mip chains fit the material budget and evict invisible pages") {
  TexturePages maps;
  for (int i=0;i<28;i++) maps.names.push_back(PageName(std::to_string(i),false));
  DetailPool pool(maps);
  TextureDemand d;
  for (int i=0;i<22;i++) {
    d.Add(i,false,1);
    auto [page,slot]=pool.Next(d);
    REQUIRE(page==2*i);
    pool.pages[slot]=page;
  }
  d.Add(27,true,1.05f);
  CHECK(pool.Next(d).first==-1);
  d.score[6]=0;
  auto [page,slot]=pool.Next(d);
  CHECK(page==55);
  CHECK(pool.pages[slot]==6);
  pool.failed[55]=true;
  CHECK(pool.Next(d).first==-1);
  auto chain=TextureDetail::Read("l:slate_normal.png",true);
  REQUIRE(chain.blocks.size()==TextureDetail::bytes);
  size_t offset=0;
  for (unsigned side=512;side>=4;side/=2) {
    REQUIRE(offset+side*side<=chain.blocks.size());
    CHECK(chain.blocks[offset]>=chain.blocks[offset+1]);
    offset+=side*side;
  }
  CHECK(offset==chain.blocks.size());
}

#include <carver/PaintAtlas.h>
TEST_CASE("Paint atlas tiles share gutters, survive eviction and separate sheets")
{
  PaintField paint;
  for (int i=0;i<6;i++) REQUIRE(paint.Add({{0,0,.5f},{0,1,0},.6f,.25f,"layer"+std::to_string(i)}));
  auto up=[](float x,float z){return PaintAtlas::Point{{x,0,z},{0,1,0}};};
  PaintAtlas atlas;
  PaintAtlas::Key left{1,0,-1,0},right{1,0,0,0};
  REQUIRE(atlas.Raster(left,paint,"base",up));
  REQUIRE(atlas.Raster(right,paint,"base",up));
  auto a=atlas.Find(left)->Sample(1,.5f);
  REQUIRE(a.size()==7);
  CHECK(a==atlas.Find(right)->Sample(0,.5f));
  float total=0;
  for (auto& [id,amount]:a) total+=amount;
  CHECK(total==doctest::Approx(1.f));
  PaintAtlas::Key back{1,1,0,0};
  REQUIRE(atlas.Raster(back,paint,"base",[](float x,float z){return PaintAtlas::Point{{x,-.01f,z},{0,-1,0}};}));
  CHECK(atlas.Find(back)->Sample(0,.5f).size()==1);
  for(int x=1;x<=256;x++) REQUIRE(atlas.Raster({1,0,x,0},paint,"base",up));
  CHECK(atlas.Size()==PaintAtlas::maxPages);
  CHECK(atlas.PlaneCount()<=PaintAtlas::maxPlanes);
  CHECK(atlas.Find(left)==nullptr);
  REQUIRE(atlas.Raster(left,paint,"base",up));
  CHECK(atlas.Find(left)->Sample(1,.5f)==a);
}


TEST_CASE("Carver paint survives retessellation and signed tile seams with six independent layers")
{
  MeshData sample;
  sample.vertices={{{0,0,0},{0,1,0}},{{.1f,0,0},{0,1,0}},{{0,0,.1f},{0,1,0}},{{5,0,0},{0,1,0}}};
  sample.indices={0,1,2,1,2,3};
  PaintField preview;
  REQUIRE(preview.Add({{0,0,0},{0,1,0},1,1,"wet",false}));
  auto runs=PaintRuns(sample,preview);
  REQUIRE(runs.size()==2);
  CHECK(runs.front().slot=="wet");
  CHECK(runs.back().first==3);
  CHECK(runs.back().slot.empty());
  PaintField field;
  glm::vec3 center(-1,0,1),up(0,1,0);
  for (int i=0;i<6;i++) REQUIRE(field.Add({center,up,.4f,.2f,std::to_string(i)}));
  const auto left=field.Sample(center-glm::vec3(.0001f,0,0),up,"rock");
  const auto right=field.Sample(center+glm::vec3(.0001f,0,0),up,"rock");
  REQUIRE(left.size()==7);
  float total=0;
  for (auto& [key,w]:left) {
    CHECK(w>0);
    CHECK(std::abs(right.at(key)-w)<.00001f);
    total+=w;
  }
  CHECK(std::abs(total-1)<.00001f);
  CHECK(field.Sample(center-up*.01f,-up,"rock").size()==1);
  PaintField rebuilt;
  for (auto& s:json(field.Stamps()).get<std::vector<PaintStamp>>()) REQUIRE(rebuilt.Add(s));
  CHECK(rebuilt.Sample(center,up,"rock")==field.Sample(center,up,"rock"));
  REQUIRE(rebuilt.Add({center,up,.4f,1.f,"4",true}));
  CHECK(rebuilt.Sample(center,up,"rock").count("4")==0);
  PaintField full;
  for (int i=0;i<89;i++) REQUIRE(full.Add({center,up,4.f,1.f,"wet"}));
  CHECK_FALSE(full.Add({center,up,4.f,1.f,"wet"}));
  CHECK(full.Stamps().size()==89);
}


TEST_CASE("Project conversion player mannequin board against a pinned level revision")
{
  auto root=ProjectRoot();
  if (!std::filesystem::exists(root/"phase32-fixture.txt")) return;
  ActorAsset player;
  std::string loadIssue;
  REQUIRE_MESSAGE(LoadActor((root/"assets/player.actor.json").string(),player,&loadIssue),loadIssue);
  Scene scene;
  auto models=json::parse(std::ifstream(root/"levels/main.scene.json")).at("models");
  for (auto& m:models) if (m.at("name")=="Mannequin") scene.models.push_back(m.get<ModelAsset>());
  REQUIRE(scene.models.size()==1);
  auto& model=scene.models.front();
  REQUIRE(model.Geometry());
  REQUIRE(model.Geometry()->skin);
  const auto& board=Boards().entries.at("320000000000000001");
  REQUIRE(Fits(board,model));
  REQUIRE(Problems(board,model.Geometry()->skin.get()).empty());
  const auto& rig=*model.Geometry()->skin;
  const auto* runClip=rig.FindClip("Run");
  REQUIRE(runClip);
  const auto original=runClip->motion;
  runClip->motion.overrideBoard=true;
  runClip->motion.force=true;
  runClip->motion.enable=false;
  REQUIRE(rig.MotionNode(*runClip,{})>=0);
  REQUIRE(rig.MotionFile("33001",true));
  runClip->motion={};
  REQUIRE(rig.MotionFile("33001",false));
  CHECK(runClip->motion.force);
  CHECK_FALSE(runClip->motion.enable);
  runClip->motion=original;
  auto* movement=Find<CharacterMovement>(player);
  REQUIRE(movement);
  int index=-1;
  for (int i=0;i<int(player.components.size());++i)
    if (auto* mesh=std::get_if<MeshPart>(&player.components[i]);mesh && mesh->model==model.name) {
      index=i;
      mesh->pose.board="320000000000000001";
      player.logic.behaviors.push_back(MovementBinding(movement->componentId,mesh->componentId));
      break;
    }
  REQUIRE(index>=0);
  REQUIRE(CheckBehavior(player.logic.behaviors.back(),player).empty());
  PlayerLogic logic;
  LogicContext context;
  context.scene=&scene;
  for (auto speed:{0.f,movement->walk.speed,movement->sprint.speed,0.f}) {
    context.groundSpeed=speed;
    bool notified=false;
    auto* expected=model.Geometry()->skin->FindClip(speed==0?"Idle":speed==movement->walk.speed?"Walk_F":"Run");
    REQUIRE(expected);
    INFO(speed);
    INFO(expected->duration);
    REQUIRE(expected->duration>0);
    REQUIRE(expected->duration<60);
    // Let the movement filter settle and observe at least one full authored cycle.
    for (int frame=0;frame<120+int(std::ceil(expected->duration*60));++frame) {
      logic.Step(player,1.f/60,context);
      notified|=std::get<MeshPart>(logic.State().asset.components[index]).markerReached;
    }
    auto sample=EvaluatePose(model,std::get<MeshPart>(logic.State().asset.components[index]).pose);
    CHECK(Loudest(sample)==(speed==0?"Idle":speed==movement->walk.speed?"Walk_F":"Run"));
    std::vector<glm::mat4> palette;
    REQUIRE(model.Geometry()->skin->Pose(sample,palette,sample.cursor));
    CHECK(notified);
  }
}

TEST_CASE("Project conversion external animation round trip on a supplied mannequin")
{
  auto folder=ProjectRoot()/"assets/models";
  if (!std::filesystem::exists(folder/"Mannequin.gltf") || !std::filesystem::exists(ProjectRoot()/"phase20-fixture.txt")) return;
  ImportProgress progress;
  auto base=ConvertContent(folder/"Mannequin.gltf","Mannequin",1,"",false,progress);
  INFO(base.error);
  REQUIRE(base.error.empty());
  auto id=base.asset.model.assetId;
  std::string error;
  REQUIRE(PublishContent(base.asset,error));
  for (const char* file:{"Idle.glb","Run.glb","Walk_F.glb"}) {
    auto update=AttachAnimation(folder/file,id,progress);
    INFO(update.error);
    REQUIRE(update.error.empty());
    REQUIRE(PublishContent(update.asset,error));
  }
  auto a=ReadContent(id);
  auto* mesh=a.model.Geometry();
  REQUIRE(mesh);
  REQUIRE(mesh->skin);
  auto& rig=*mesh->skin;
  REQUIRE(rig.clips.size()==3);
  AnimBoard board;
  board.name="Locomotion";
  board.modelId=id;
  board.smooth=0;
  auto& ground=board.layers.emplace_back().states.emplace_back();
  ground={"Ground",{{"Idle"},{"Walk_F",2},{"Run",5}},"speed"};
  ground.steps=true;
  REQUIRE(Problems(board,&rig).empty());
  REQUIRE(Boards().Save("123",board));
  AnimLibrary loaded;
  REQUIRE(inspect::Same(loaded.entries.at("123"),board));
  JointPose binding;
  binding.board="123";
  CHECK(BoardFor(a.model,binding));
  Scene level;
  level.models.push_back(a.model);
  auto player=MakeDefaultPlayer();
  MeshPart body;
  body.model=a.model.name;
  body.pose.board="123";
  body.mobility=Mobility::Movable;
  player.components.push_back(body);
  auto& graph=player.logic.behaviors.emplace_back(MovementBinding(Find<CharacterMovement>(player)->componentId,body.componentId));
  REQUIRE(CheckBehavior(graph,player).empty());
  PlayerLogic logic;
  LogicContext context;
  context.scene=&level;
  for (float speed:{0.f,2.f,5.f,0.f}) {
    context.groundSpeed=speed;
    logic.Step(player,.05f,context);
    auto sample=EvaluatePose(a.model,std::get<MeshPart>(logic.State().asset.components.back()).pose);
    CHECK(Loudest(sample)==(speed==0?"Idle":speed==2?"Walk_F":"Run"));
    std::vector<glm::mat4> bones;
    REQUIRE(rig.Pose(sample,bones,sample.cursor));
  }
  CHECK(logic.State().asset.components.size()==player.components.size());
  PlayerLogic paused;
  auto copy=player;
  std::get<MeshPart>(copy.components.back()).paused=true;
  paused.Step(copy,.1f,context);
  CHECK(std::get<MeshPart>(paused.State().asset.components.back()).pose.cursor==0);
  CHECK(std::get<MeshPart>(logic.State().asset.components.back()).pose.cursor>0);
  board.layers[0].states.push_back({"Air",{{"Run"}}});
  board.layers[0].arrows={{"Ground","Air",{{"falling","yes"}},false,false,.1f},{"Air","Ground",{{"falling","no"}},false,false,0}};
  REQUIRE(Problems(board,&rig).empty());
  REQUIRE(Boards().Save("123",board));
  context.falling=true;
  logic.Step(player,.05f,context);
  CHECK(std::get<MeshPart>(logic.State().asset.components.back()).pose.state==1);
  logic.Step(player,.1f,context);
  auto air=EvaluatePose(a.model,std::get<MeshPart>(logic.State().asset.components.back()).pose);
  CHECK(Loudest(air)=="Run");
  context.falling=false;
  logic.Step(player,.05f,context);
  CHECK(std::get<MeshPart>(logic.State().asset.components.back()).pose.state==0);
  board.layers[0].arrows[0].to="nowhere";
  CHECK_FALSE(Problems(board,&rig).empty());
  binding.board="missing";
  CHECK_FALSE(BoardFor(a.model,binding));
  auto reimport=ConvertContent(folder/"Mannequin.gltf","Mannequin",1,id,false,progress);
  INFO(reimport.error);
  REQUIRE(reimport.error.empty());
  REQUIRE(reimport.asset.model.Geometry()->skin->clips.size()==3);
  JointPose p;
  p.clip="Idle";
  p.blendClip="Run";
  std::vector<glm::mat4> palette;
  std::vector<Vertex> vertices;
  glm::vec3 previous{};
  for (float weight:{0.f,.5f,1.f}) {
    p.blend=weight;
    REQUIRE(rig.Pose(p,palette,.35f));
    REQUIRE(rig.Apply(palette,vertices));
    glm::vec3 lo(1e9f),hi(-1e9f);
    for (auto& v:vertices) {
      lo=glm::min(lo,v.position);
      hi=glm::max(hi,v.position);
    }
    CHECK(glm::length(hi-lo)<4.f);
    CHECK(glm::length(hi-lo)>1.f);
    if (weight>0) CHECK(glm::distance(previous,vertices.front().position)>.00001f);
    previous=vertices.front().position;
  }
}

TEST_CASE("Animation sampling supports STEP, shortest quaternion paths and cubic tangents")
{
  Skeleton::Track track;
  track.times={0,2};
  track.mode=Skeleton::Track::Step;
  track.values={{1,0,0,0},{3,0,0,0}};
  CHECK(track.Sample(1).x==1);
  CHECK(track.Sample(2).x==3);
  track.mode=Skeleton::Track::Cubic;
  track.values={{},{},{2,0,0,0},{},{2,0,0,0},{}};
  CHECK(track.Sample(1).x==doctest::Approx(1.5f));
  track.mode=Skeleton::Track::Linear;
  track.path=Skeleton::Track::Rotation;
  track.values={{0,0,0,1},{0,0,0,-1}};
  CHECK(std::abs(track.Sample(1).w)==doctest::Approx(1.f));
  track.times={0,0};
  CHECK_FALSE(track.Valid(1));
}

TEST_CASE("Project conversion skins matching glTF and GLB through cache and actor components")
{
  auto folder=std::filesystem::temp_directory_path()/("CarverRig-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  std::filesystem::create_directories(folder);
  auto doc=json::parse(R"({
    "asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,1]}],
    "nodes":[{"mesh":0,"skin":0,"translation":[99,0,0]},{"name":"Root","children":[2]},
             {"name":"Elbow","translation":[1,0,0]}],
    "skins":[{"joints":[1,2],"inverseBindMatrices":3}],
    "extensionsUsed":["KHR_materials_emissive_strength"],
    "extensionsRequired":["KHR_materials_emissive_strength"],
    "materials":[{"name":"Bronze","pbrMetallicRoughness":{"metallicFactor":0.7},
                  "emissiveFactor":[0.2,0.5,1],"extensions":{"KHR_materials_emissive_strength":{"emissiveStrength":6}}}],
    "meshes":[{"primitives":[{"attributes":{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":2},"material":0}]}],
    "animations":[{"name":"Slide","samplers":[{"input":4,"output":5}],"channels":[{"sampler":0,"target":{"node":1,"path":"translation"}}]}],
    "buffers":[{"byteLength":220,"uri":"Rig.bin"}],
    "bufferViews":[{"buffer":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":12},
      {"buffer":0,"byteOffset":48,"byteLength":12},{"buffer":0,"byteOffset":60,"byteLength":128},
      {"buffer":0,"byteOffset":188,"byteLength":8},{"buffer":0,"byteOffset":196,"byteLength":24}],
    "accessors":[{"bufferView":0,"componentType":5126,"type":"VEC3","count":3,"min":[0,0,0],"max":[2,1,0]},
      {"bufferView":1,"componentType":5121,"type":"VEC4","count":3},
      {"bufferView":2,"componentType":5121,"type":"VEC4","count":3,"normalized":true},
      {"bufferView":3,"componentType":5126,"type":"MAT4","count":2},
      {"bufferView":4,"componentType":5126,"type":"SCALAR","count":2,"min":[0],"max":[1]},
      {"bufferView":5,"componentType":5126,"type":"VEC3","count":2}]})");
  float positions[]={0,0,0,2,0,0,1,1,0};
  uint8_t joints[]={0,0,0,0,1,0,0,0,0,1,0,0};
  uint8_t weights[]={255,0,0,0,255,0,0,0,128,127,0,0};
  glm::mat4 bind[]={glm::mat4(1),glm::mat4(1)};
  bind[1][3].x=-1;
  auto write=[&](std::ostream& f) {
    f.write(reinterpret_cast<char*>(positions),sizeof(positions));
    f.write(reinterpret_cast<char*>(joints),sizeof(joints));
    f.write(reinterpret_cast<char*>(weights),sizeof(weights));
    f.write(reinterpret_cast<char*>(bind),sizeof(bind));
    float keys[]={0,1,0,0,0,0,2,0};
    f.write(reinterpret_cast<char*>(keys),sizeof(keys));
  };
  { std::ofstream f(folder/"Rig.bin",std::ios::binary); write(f); }
  std::ofstream(folder/"Rig.gltf")<<doc.dump();
  doc["buffers"][0].erase("uri");
  auto text=doc.dump();
  while(text.size()%4) text.push_back(' ');
  uint32_t size=uint32_t(text.size());
  uint32_t header[]={0x46546c67,2,28+size+220,size,0x4e4f534a},bin[]={220,0x004e4942};
  {
    std::ofstream f(folder/"Rig.glb",std::ios::binary);
    f.write(reinterpret_cast<char*>(header),sizeof(header));
    f.write(text.data(),size);
    f.write(reinterpret_cast<char*>(bin),sizeof(bin));
    write(f);
  }
  ImportProgress progress;
  std::string revision;
  for (auto filename:{"Rig.gltf","Rig.glb"}) {
    auto report=ConvertContent(folder/filename,"Rig",2,"",false,progress);
    INFO(report.error);
    REQUIRE(report.error.empty());
    auto& model=report.asset.model;
    if (revision.empty()) revision=model.revision;
    CHECK(model.revision==revision);
    REQUIRE(model.slots.size()==1);
    CHECK(model.slots.front().key=="Bronze");
    REQUIRE(report.asset.materials.size()==1);
    CHECK(report.asset.materials.front().surface.emissionStrength==6.f);
    model.mesh.reset();
    model.attempted=false;
    auto mesh=model.Geometry();
    REQUIRE(mesh);
    REQUIRE(mesh->skin);
    REQUIRE(mesh->vertices.size()==3);
    CHECK(mesh->vertices[1].position==glm::vec3(4,0,0));
    std::vector<glm::mat4> palette;
    JointPose slide;
    slide.clip="Slide";
    REQUIRE(mesh->skin->Pose(slide,palette,1.5f));
    Vertex vertex;
    REQUIRE(mesh->skin->Deform(0,palette,vertex));
    CHECK(vertex.position.y==doctest::Approx(2));
    slide.lockedRoot=mesh->skin->nodes[mesh->skin->FindClip("Slide")->tracks.front().node].name;
    REQUIRE(!slide.lockedRoot.empty());
    REQUIRE(mesh->skin->Pose(slide,palette,1.5f));
    REQUIRE(mesh->skin->Deform(0,palette,vertex));
    CHECK(vertex.position.y==doctest::Approx(0));
    glm::mat4 socket(1);
    REQUIRE(mesh->skin->Pose(slide,palette,.5f,&socket,"Elbow"));
    CHECK(socket[3].x==doctest::Approx(2));
    slide.aimBone="Root";slide.aim=30;
    slide.layerClip="Slide";slide.layerBone="Root";slide.layerWeight=.5f;
    slide.ikTip="Elbow";slide.ikTarget={0,2,0};slide.ikWeight=1;
    REQUIRE(mesh->skin->Pose(slide,palette,.5f,&socket,"Elbow"));
    CHECK(glm::distance(glm::vec3(socket[3]),slide.ikTarget)<.001f);
    slide.aimBone.clear();slide.layerWeight=0;slide.ikWeight=0;
    slide.lockedRoot.clear();
    auto* slideClip=mesh->skin->FindClip("Slide");
    slideClip->motion.overrideBoard=true;
    slideClip->motion.force=true;
    REQUIRE(mesh->skin->Pose(slide,palette,.5f));
    REQUIRE(mesh->skin->Deform(0,palette,vertex));
    CHECK(vertex.position.y==doctest::Approx(0));
    slideClip->motion.vertical=true;
    REQUIRE(mesh->skin->Pose(slide,palette,.5f));
    REQUIRE(mesh->skin->Deform(0,palette,vertex));
    CHECK(vertex.position.y==doctest::Approx(2));
    slideClip->motion={};
    slide.loop=false;
    REQUIRE(mesh->skin->Pose(slide,palette,2));
    REQUIRE(mesh->skin->Deform(0,palette,vertex));
    CHECK(vertex.position.y==doctest::Approx(4));
    slide.clip.clear();
    slide.blendClip="Slide";
    slide.blend=.25f;
    REQUIRE(mesh->skin->Pose(slide,palette,1));
    REQUIRE(mesh->skin->Deform(0,palette,vertex));
    CHECK(vertex.position.y==doctest::Approx(1));
    JointPose pose{"Elbow",{0,0,90}};
    REQUIRE(mesh->skin->Pose(pose,palette));
    std::vector<Vertex> output;
    REQUIRE(mesh->skin->Apply(palette,output));
    CHECK(glm::distance(output[1].position,glm::vec3(2,2,0))<.001f);
    CHECK(glm::distance(output[2].position,glm::vec3(1,1,0))<.01f);
    Scene scene;
    std::string error;
    REQUIRE(AttachContent(scene,report.asset,error));
    auto actor=MakeObjectActor("Robot");
    auto& part=std::get<MeshPart>(actor.components[0]);
    part.model=model.name;
    part.pose=pose;
    std::vector<ActorDraw> draws;
    AppendActorDraws(json(actor).get<ActorAsset>(),glm::mat4(1),1,draws);
    REQUIRE(draws.size()==1);
    CHECK(draws.front().pose==pose);
    CHECK(draws.front().mobility==Mobility::Movable);
    draws[0].mobility=Mobility::Static;
    CHECK(WorldLighting(scene,{},draws).TriangleCount()==0);
    auto& o=scene.objects.emplace_back();
    o.brushType=BrushType::Standalone;
    o.model=model.name;
    o.autoClip=false;
    o.playback.clip="Slide";
    o.playback.lockedRoot="Root";
    o.playback.speed=1.25f;
    o.playback.loop=false;
    auto saved=json(o);
    auto restored=saved.get<Object>();
    CHECK_FALSE(restored.autoClip);
    CHECK(restored.playback==o.playback);
    saved.erase("autoClip");
    saved.erase("playback");
    CHECK(saved.get<Object>().autoClip);
    CHECK(WorldLighting(scene,{}).TriangleCount()==0);
  }
  joints[0]=9;
  { std::ofstream f(folder/"Rig.bin",std::ios::binary); write(f); }
  CHECK_FALSE(ConvertContent(folder/"Rig.gltf","Rig",1,"",false,progress).error.empty());
  for (auto file:{"Rig.bin","Rig.gltf","Rig.glb"}) std::filesystem::remove(folder/file);
  std::filesystem::remove(folder);
}

TEST_CASE("Project conversion keeps cache identity, scene overrides and cancellation isolated")
{
  auto file=ProjectRoot()/"assets/models/Signal.glb";
  ImportProgress progress;
  auto first=ConvertContent(file,"Beacon",1,"12345",false,progress);
  INFO(first.error);
  REQUIRE(first.error.empty());
  auto& a=first.asset;
  REQUIRE(a.materials.size()==2);
  REQUIRE_FALSE(a.nodes.empty());
  int firstMesh=-1;
  for (int i=0;i<int(a.nodes.size());++i) if (a.nodes[i].mesh>=0 && a.nodes[i].active) {firstMesh=i;break;}
  REQUIRE(firstMesh>=0);
  auto part=ConvertContent(file,"Part",1,"",false,progress,firstMesh);
  REQUIRE(part.error.empty());
  CHECK(part.asset.selectedNode==firstMesh);
  CHECK_FALSE(ConvertContent(file,"Part",1,"",false,progress,99999).error.empty());
  Scene scene;
  std::string message;
  REQUIRE(AttachContent(scene,a,message));
  scene.models.front().slots[0].material="User slot";
  scene.materials.entries[0].roughness=.175f;
  auto updated=ConvertContent(file,"Beacon",2,a.model.assetId,false,progress);
  REQUIRE(updated.error.empty());
  CHECK(updated.asset.model.revision!=a.model.revision);
  REQUIRE(AttachContent(scene,updated.asset,message));
  CHECK(scene.models.size()==1);
  CHECK(scene.models.front().slots[0].material=="User slot");
  CHECK(scene.materials.entries[0].roughness==.175f);
  auto persisted=json(scene).get<Scene>();
  CHECK(persisted.models.front().assetId==a.model.assetId);
  CHECK(persisted.materials.entries.front().assetId==a.materials.front().surface.assetId);
  CHECK(persisted.materials.entries.front().shaderId=="builtin/standard");
  progress.cancel=true;
  CHECK_FALSE(ConvertContent(file,"Beacon",1,"12345",false,progress).error.empty());
  auto broken=updated.asset;
  broken.materials.clear();
  CHECK_FALSE(AttachContent(scene,broken,message));
  CHECK(scene.models.front().slots[0].material=="User slot");
}

TEST_CASE("Saved static atrium contributes to the probe and continuous surface bake") {
  auto path=std::getenv("CARVER_BAKE_SCENE");
  if (!path) return;
  Scene level;
  std::string error;
  INFO(error);
  REQUIRE(LoadScene(path,level,&error));
  auto& r=level.render;
  auto& s=r.sun;
  const auto el=glm::radians(s.elevationDeg),az=glm::radians(s.azimuthDeg);
  glm::vec3 sun(std::cos(el)*std::sin(az),std::sin(el),std::cos(el)*std::cos(az));
  SurfelLighting lights{sun,s.sunColor.rgb*s.sunIntensity,s.skyTop.rgb*r.ambient,s.skyHorizon.rgb*r.ambient,
                        level.lights,r.bounceSmoothing,r.adaptiveLighting};
  {
    WorldLighting world(level,{});
    REQUIRE(world.TriangleCount()>200000);
    SkyVisibilitySettings settings;
    settings.cell=.5f;settings.maxCells=500000;
    SkyVisibilityStats stats; SkyUpdate update;
    auto probes=world.Bake(sun,settings,nullptr,stats,update);
    REQUIRE(probes);
    CHECK(stats.traced>0);
    std::printf("Atrium probe cells %zu, triangles %zu\n",size_t(stats.cells),world.TriangleCount());
    std::fflush(stdout);
  }
  std::shared_ptr<const SurfelSet> result;
  // One coarse preview, a full pilot and at most one density replan
  // before the two accumulated passes on a fixed surfel distribution.
  for (int pass=-1; pass<=2; pass++) {
    WorldLighting world(level,{});
    const float preview=world.PreviewSpacing(r.surfelSpacing);
    REQUIRE(preview>r.surfelSpacing);
    result=world.SolveSurfels(pass<0?preview:r.surfelSpacing,lights,pass>0?result.get():nullptr,nullptr,SurfaceLayout::Continuous,pass>0);
    REQUIRE(result);
    REQUIRE(result->preview);
    CHECK(result->preview->pageCount>0);
    CHECK(ValidSurfaceVolume(*result->preview));
    if (pass<=0) CHECK(result->completedPasses==1);
    if (pass>0) CHECK(result->densityPlanned);
    size_t covered=0,lit=0;
    for (auto& batch:result->batches) for (auto& point:batch->samples) {
      SurfelLight read{};
      if (!ReadSurfacePage(*result->preview,point.position,point.normal,batch->owner.id,read)) continue;
      ++covered;
      if (glm::length(read.first+read.second)>0) ++lit;
    }
    std::printf("Atrium covered %zu, indirect light %zu\n",covered,lit);
    CHECK(covered>result->count/2);
    CHECK(lit>result->count/10);
    CHECK(result->count<=SurfelSet::limit);
    std::printf("Atrium pass %d: %zu surfels, %u pages, %u completed\n",pass,result->count,result->preview->pageCount,result->completedPasses);
    std::fflush(stdout);
    if (result->completedPasses==2) break;
  }
  CHECK(result->completedPasses==2);
}

TEST_CASE("Local Sponza GLB and linked glTF respect level residency")
{
  for (const char* key:{"CARVER_SPONZA","CARVER_SPONZA_LINKED"}) {
    const char* file=std::getenv(key);
    if (!file) continue;
    ImportProgress progress;
    auto report=ConvertContent(file,"Sponza",1,"",true,progress);
    INFO(report.error);
    REQUIRE(report.error.empty());
    REQUIRE(report.asset.indices==786801);
    REQUIRE(report.asset.images>=68);
    auto result=ConvertContent(file,"Sponza",1,report.asset.model.assetId,false,progress);
    INFO(result.error);
    REQUIRE(result.error.empty());
    auto& a=result.asset;
    REQUIRE(a.materials.size()==25);
    CHECK(a.masked>0);
    CHECK(a.textures.size()>12);
    CHECK(a.model.Geometry()->vertices.size()==report.asset.vertices);
    std::string message;
    Scene scene;
    {
      REQUIRE(std::filesystem::exists(ProjectRoot()/"phase15-fixture.txt"));
      REQUIRE(PublishContent(a,message));
      SurfaceMaterial wet;
      wet.name="Wet rock";
      wet.roughness=.08f;
      REQUIRE(SaveSurface(wet,message));
      auto id=wet.assetId;
      wet.name="Polished rock";
      REQUIRE(SaveSurface(wet,message));
      CHECK(ReadSurface(id).name==wet.name);
      MaterialLibrary paints;
      REQUIRE(UseSurface(paints,id,message));
      REQUIRE(UseSurface(paints,id,message));
      CHECK(paints.entries.size()==1);
      CHECK(paints.entries.front().roughness==.08f);
    paints.entries.front().name="Renamed";
    auto byId=paints.Resolve("asset://"+id,glm::vec3(1),Projection::Authored,0,glm::mat4(1),*paints.Pages());
    CHECK(byId.params.pbr.x==.08f);
      auto ids=ContentIndex();
      REQUIRE(std::find(ids.begin(),ids.end(),a.model.assetId)!=ids.end());
      auto saved=ReadContent(a.model.assetId);
      CHECK(saved.textures==a.textures);
      REQUIRE(saved.model.Geometry()!=nullptr);
      CHECK(saved.model.Geometry()->indices.size()==a.model.Geometry()->indices.size());
      a=std::move(saved);
    }
    INFO(message);
    REQUIRE(AttachContent(scene,a,message));
    auto pages=scene.materials.Pages();
    CHECK_FALSE(pages->overflow);
    CHECK(pages->names.size()>12);
    CHECK(pages->pixels.size()<=6*1024*1024);
    // Isolate each imported mask on a UV quad. Other atrium geometry
    // cannot accidentally hide a false hit or a false miss.
    unsigned tested=0;
    for (const auto& src:a.materials) if (src.alpha=="MASK") {
      auto m=scene.materials.Resolve(src.surface.name,glm::vec3(1),Projection::Authored,0,glm::mat4(1),*pages);
      REQUIRE(m.params.variation.w==doctest::Approx(1+src.cutoff));
      REQUIRE(m.params.layers.x>=0);
      Scene fixture;
      fixture.materials=scene.materials;
      auto quad=std::make_shared<MeshData>();
      for (int k=0;k<4;++k) {
        glm::vec2 uv(float(k%2),float(k/2));
        quad->vertices.push_back({{uv.x,0,uv.y},{0,1,0},glm::packHalf2x16(uv)});
      }
      quad->indices={0,2,1,1,2,3};
      ModelAsset model;
      model.name="Mask";
      model.slots.push_back({"test",src.surface.name,6});
      model.mesh=quad;
      fixture.models.push_back(model);
      Object panel;
      panel.brushType=BrushType::Standalone;
      panel.model=model.name;
      fixture.objects.push_back(panel);
      WorldLighting world(fixture,{});
      REQUIRE(world.TriangleCount()==2);
      auto set=world.GenerateSurfels(.06f);
      REQUIRE(set);
      REQUIRE(set->batches.size()==1);
      REQUIRE(set->count==set->batches.front()->samples.size());
      REQUIRE(set->count>0);
      for (const auto& sample:set->batches.front()->samples) {
        auto p=sample.position;
        CHECK(pages->SampleRGBA(m.params.layers.x,{p.x,p.z}).a*m.params.tint.a>=src.cutoff-.0001f);
      }
      SkyVisibilityStats stats;
      SkyUpdate update;
      REQUIRE(world.Bake({0,1,0},{},nullptr,stats,update));
      int hits=0,holes=0;
      for(int y=0;y<32;y++) for(int x=0;x<32;x++) {
        glm::vec2 uv((x+.31f)/32,(y+.47f)/32);
        float alpha=pages->SampleRGBA(m.params.layers.x,uv).a*m.params.tint.a;
        if (std::abs(alpha-src.cutoff)<.001f) continue;
        bool covered=alpha>=src.cutoff;
        float d=2;
        REQUIRE(world.Occluded({uv.x,1,uv.y},{0,-1,0},d)==covered);
        d=2;
        glm::vec3 n,c;
        REQUIRE(world.ClosestSurface({uv.x,1,uv.y},{0,-1,0},d,n,c)==covered);
        covered ? ++hits : ++holes;
      }
      std::printf("Mask %s: %d covered, %d open\n",src.surface.name.c_str(),hits,holes);
      CHECK(hits>0);
      CHECK(holes>0);
      ++tested;
    }
    REQUIRE(tested>0);
    int normals=0;
    for (auto& source:a.materials) {
      auto& m=source.surface;
      if (m.normalMap.empty()) continue;
      auto surface=scene.materials.Resolve(m.name,glm::vec3(1),Projection::Authored,0,glm::mat4(1),*pages);
      REQUIRE(surface.params.layers.y>=0);
      CHECK(surface.params.pbr.z>0);
      auto blocks=TextureDetail::Read("l:"+m.normalMap,true);
      REQUIRE(blocks.blocks.size()==TextureDetail::bytes);
      ++normals;
    }
    REQUIRE(normals>0);
    std::printf("Verified %d normal bindings\n",normals);
    scene.models.front().completeMaps=false;
    for (auto& m:scene.materials.entries) m.normalMap.clear();
    auto legacyPath=(ProjectRoot()/"levels/legacy.scene.json").string();
    REQUIRE(SaveScene(legacyPath,scene));
    Scene upgraded;
    REQUIRE(LoadScene(legacyPath,upgraded,&message));
    REQUIRE(upgraded.models.at(0).completeMaps);
    CHECK(std::count_if(upgraded.materials.entries.begin(),upgraded.materials.entries.end(),
      [](auto& m){return !m.normalMap.empty();})==normals);
    REQUIRE(AttachContent(scene,a,message));
    CHECK(std::count_if(scene.materials.entries.begin(),scene.materials.entries.end(),
      [](auto& m){return !m.normalMap.empty();})==normals);
    Object box;
    box.brushType=BrushType::Standalone;
    box.model="Sponza";
    const auto& first=scene.models.front().slots.front();
    box.AssignSlot(first.key,"Wet Rock");
    CHECK(box.SlotName(first.key,first.material)=="Wet Rock");
    CHECK(first.material!="Wet Rock");
    CHECK(json(box).get<Object>().SlotName(first.key,first.material)=="Wet Rock");
    REQUIRE(ModelPlacementsFit(scene,nullptr,&box));
    scene.objects.push_back(box);
    CHECK_FALSE(ModelPlacementsFit(scene,nullptr,&box));
    box.collides=false; // stops nobody, so there is nothing to expand
    CHECK(ModelPlacementsFit(scene,nullptr,&box));
    std::printf("Sponza %zu bytes, %zu vertices, %zu indices, %zu textures, %zu alpha slots, %zu resident pages\n",
        a.bytes,a.vertices,a.indices,a.textures.size(),a.masked,pages->names.size());
  }
}


namespace {
Object Box(uint32_t id, BrushType mode, glm::vec3 p, glm::vec3 size)
{
  Object box;
  box.id = id;
  box.brushType = mode;
  box.transform.position = p;
  box.transform.scale = size;
  box.collides = false;
  return box;
}

TEST_CASE("Mist follows Carver slopes, CSG cuts and static models within the box")
{
  Scene s;
  auto& r=s.render;
  r.volumetricFog=true;
  r.screenSpaceFog=true;
  r.fogSteps=12; r.fogHistoryWeight=.75f;
  r.normalizedFog=true; r.adaptiveFog=false;
  s.lights.emplace_back().fogScattering=.25f;
  s.lights.back().lightsFog=false;
  r.fogSunAnisotropy=.42f;
  r.fogLampAnisotropy=.15f;
  auto& z=r.fogZones.emplace_back();
  z.id=44;
  z.transform.scale={10,10,10};
  z.wind={1,0,-3};
  s.objects={Box(1,BrushType::Additive,{0,0,0},{12,1,12}),
             Box(2,BrushType::Subtractive,{0,0,0},{3,3,3}),
             Box(3,BrushType::Standalone,{3,2,0},{2,1,4})};
  ChunkMap chunks;
  auto& mesh=chunks[ChunkKey{}].mesh;
  mesh.vertices={{{-5,1,-4},{0,1,0}},{{-5,1,4},{0,1,0}},{{-1,3,0},{0,1,0}}};
  mesh.indices={0,1,2};
  FogFloorCache cache;
  cache.Update(1,s,chunks);
  auto height=[&](int x){return cache.entries[0].floor.rows[8*4+x/4][x%4];};
  CHECK(height(7)==0);
  CHECK(height(10)==doctest::Approx(.55f));
  CHECK(height(12)==doctest::Approx(.75f));
  CHECK(height(3)>height(1));
  s.objects[2].transform.position.y=3;
  cache.Update(2,s,chunks);
  CHECK(height(12)==doctest::Approx(.85f));
  z.transform.position.y=20;
  cache.Update(2,s,chunks);
  CHECK(height(12)==0);
  auto copy=json(s).get<Scene>();
  REQUIRE(copy.render.fogZones.size()==1);
  CHECK(copy.render.fogZones[0].wind==z.wind);
  CHECK(copy.render.volumetricFog);
  CHECK(copy.render.screenSpaceFog);
  CHECK(copy.render.fogSteps==12);
  CHECK(copy.render.fogHistoryWeight==.75f);
  CHECK(copy.render.normalizedFog);
  CHECK_FALSE(copy.render.adaptiveFog);
  REQUIRE(copy.lights.size()==s.lights.size());
  CHECK_FALSE(copy.lights.back().lightsFog);
  CHECK(copy.lights.back().fogScattering==.25f);
  CHECK(copy.render.fogSunAnisotropy==r.fogSunAnisotropy);
  CHECK(copy.render.fogLampAnisotropy==r.fogLampAnisotropy);
  CHECK_FALSE(Scene{}.render.volumetricFog);
}

constexpr glm::vec3 up(0, 1, 0);
struct Result {
  SkyUpdate update;
  SkyVisibilityStats stats;
  std::shared_ptr<SkyVolume> volume;

  Result(const Scene& scene, const ChunkMap& chunks = {}, const Result* old = nullptr,
         const std::string& path = {}, glm::vec3 sun = up)
  {
    if (old) update.previous = old->update.next;
    SkyVisibilitySettings settings;
    settings.rays = 8;
    settings.maxCells = 32000;
    volume = WorldLighting(scene, chunks).Bake(sun, settings, nullptr, stats, update, path);
  }

  int channel(glm::vec3 p, int c = 1) const
  {
    REQUIRE(volume);
    const auto& v = *volume;
    const auto i = glm::ivec3(glm::floor((p - v.origin) / v.cell));
    REQUIRE(glm::all(glm::greaterThanEqual(i, glm::ivec3(0))));
    REQUIRE(glm::all(glm::lessThan(i, v.dims)));
    return v.texels[4 * ((size_t(i.z) * v.dims.y + i.y) * v.dims.x + i.x) + c];
  }
};
}  // namespace

TEST_CASE("World bake uses the actual cut, transformed standalone panel and Carver chunks together")
{
  Layout layout;
  Chamber chamber;
  chamber.id = layout.NewId();
  chamber.pos = {-14, 0, 0};
  chamber.radius = 4;
  chamber.height = 5;
  layout.chambers.push_back(chamber);
  CaveMesher mesher;
  mesher.Update(layout);
  REQUIRE_FALSE(mesher.Chunks().empty());
  Scene scene;
  scene.objects = {Box(1, BrushType::Additive, {4, 4, 0}, {12, 1, 10}),
                   Box(2, BrushType::Subtractive, {4, 4, 0}, {4, 4, 4})};
  Result hole(scene, mesher.Chunks());
  CHECK(hole.channel({-14, 1, 0}) == 0);
  CHECK(hole.channel({-14, 1, 0}, 0) == 0);
  CHECK(hole.channel({1, 1, 0}) == 0);
  CHECK(hole.channel({4, 1, 0}) == 255);
  auto cover = Box(3, BrushType::Standalone, {4, 4, 0}, {4, 4, 1});
  cover.shape = PrimitiveShape::Plane;
  cover.transform.scale = {4, 1, 4};
  scene.objects.push_back(cover);
  Result closed(scene, mesher.Chunks(), &hole);
  CHECK(closed.channel({4, 1, 0}) == 0);
  CHECK(closed.channel({4, 3, 0}, 0) < hole.channel({4, 3, 0}, 0));
  CHECK(closed.stats.reused > 0);
  Result full(scene, mesher.Chunks());
  REQUIRE(full.volume);
  CHECK(closed.volume->texels == full.volume->texels);
  scene.objects.back().transform.rotationDeg.x = 90;
  Result rotated(scene, mesher.Chunks(), &closed);
  CHECK(rotated.channel({4, 1, 0}) == 255);
  scene.objects.pop_back();
  Result removed(scene, mesher.Chunks(), &rotated);
  REQUIRE(removed.volume);
  CHECK(removed.volume->texels == hole.volume->texels);
}

TEST_CASE("Standalone-only and CSG-only levels bake without a cave")
{
  Scene scene;
  CHECK_FALSE(Result(scene).volume);
  scene.objects.push_back(Box(1, BrushType::Standalone, {150, 4, -20}, {6, 1, 6}));
  Result box(scene);
  CHECK(box.channel({150, 2, -20}) == 0);
  CHECK(box.channel({150, 5, -20}) == 255);
  scene.objects.front().brushType = BrushType::Additive;
  Result solid(scene);
  CHECK(solid.channel({150, 2, -20}) == 0);
  scene.objects.push_back(Box(2, BrushType::Subtractive, {150, 4, -20}, {3, 3, 3}));
  Result opening(scene, {}, &solid);
  CHECK(opening.channel({150, 2, -20}) == 255);
  scene.MoveObject(2, 1, false);
  Result reordered(scene, {}, &opening);
  CHECK(reordered.channel({150, 2, -20}) == 0);
}

TEST_CASE("A moving door samples the same baked world without contributing triangles")
{
  Scene scene;
  scene.objects.push_back(Box(1,BrushType::Standalone,{0,0,0},{12,1,8}));
  scene.objects.push_back(Box(2,BrushType::Standalone,{-3,4,0},{4,1,6}));
  Result room(scene);
  auto door=Box(3,BrushType::Standalone,{-3,2,0},{1,3,1});
  door.mobility=Mobility::Movable;
  scene.objects.push_back(door);
  Result closed(scene,{},&room);
  CHECK(closed.stats.traced==0);
  CHECK(closed.channel(door.transform.position)==0);
  scene.objects.back().transform.position.x=3;
  Result open(scene,{},&closed);
  CHECK(open.stats.traced==0);
  CHECK(open.channel(scene.objects.back().transform.position)==255);
  CHECK(open.stats.triangles==room.stats.triangles);
  scene.objects.back().mobility=Mobility::Stationary;
  CHECK(WorldLighting(scene,{}).TriangleCount()>room.stats.triangles);
  scene.objects.back().castShadows=false;
  CHECK(WorldLighting(scene,{}).TriangleCount()>room.stats.triangles);
  scene.objects.back().affectsGI=false;
  CHECK(WorldLighting(scene,{}).TriangleCount()==room.stats.triangles);
}

TEST_CASE("World volume bounds, cancellation and cache validation")
{
  Scene scene;
  scene.objects.push_back(Box(1, BrushType::Standalone, {0, 0, 0}, {4, 1, 4}));
  WorldLighting world(scene, {});
  SkyVisibilityStats stats;
  SkyUpdate update;
  std::atomic<bool> cancelled{true};
  CHECK_FALSE(world.Bake(up, {}, &cancelled, stats, update));
  CHECK_FALSE(update.next);
  SkyVisibilitySettings small;
  small.maxCells = 512;
  auto grid = WorldGrid({{-500, -3, -8}, {500, 3, 8}}, small);
  REQUIRE(grid);
  CHECK(grid->dims.x * grid->dims.y * grid->dims.z <= small.maxCells);
  CHECK(grid->cell > 1);

  namespace fs = std::filesystem;
  auto dir = fs::temp_directory_path() / ("CarverLight-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  REQUIRE(fs::create_directory(dir));
  const auto path = (dir / "sample.lighting").string();
  Result first(scene, {}, nullptr, path);
  REQUIRE(first.volume);
  REQUIRE_FALSE(first.stats.writeFailed);
  Result cached(scene, {}, nullptr, path);
  REQUIRE(cached.volume);
  CHECK(cached.stats.diskHit);
  CHECK(first.volume->texels == cached.volume->texels);
  REQUIRE(ProbeDebug::Available(*cached.volume));
  REQUIRE(first.volume->probes.size() == cached.volume->probes.size());
  CHECK(std::equal(first.volume->probes.begin(), first.volume->probes.end(), cached.volume->probes.begin(),
                   [](auto a, auto b) { return a.state == b.state && a.Face() == b.Face(); }));
  std::ofstream(path, std::ios::binary | std::ios::trunc) << "incomplete";
  Result repaired(scene, {}, nullptr, path);
  CHECK_FALSE(repaired.stats.diskHit);
  scene.objects.front().transform.position.y += 0.1f;
  Result changed(scene, {}, nullptr, path);
  CHECK_FALSE(changed.stats.diskHit);
  Result turned(scene, {}, nullptr, path, {1, 1, 0});
  CHECK_FALSE(turned.stats.diskHit);
  fs::remove(path);
  fs::remove(dir);
}

TEST_CASE("Single sided Carver roof rejects rock probes regardless of triangle winding")
{
  ChunkMap chunks;
  auto& mesh = chunks[ChunkKey{}].mesh;
  const glm::vec3 air(0, -1, 0);
  mesh.vertices = {{{-8,0,-8},air}, {{8,0,-8},air}, {{8,0,8},air}, {{-8,0,8},air}};
  mesh.indices = {0,1,2, 0,2,3};
  Result roof(Scene{}, chunks);
  REQUIRE(roof.volume);
  CHECK(roof.channel({0,-0.5f,0}, 3) == 255);
  CHECK(roof.channel({0,-0.5f,0}, 1) == 0);
  CHECK(roof.channel({0,-0.5f,0}, 2) == 0);
  for (int channel = 0; channel < 4; ++channel)
    CHECK(roof.channel({0,0.5f,0}, channel) == 0);
  mesh.indices = {2,1,0, 3,2,0};
  Result flipped(Scene{}, chunks);
  REQUIRE(flipped.volume);
  CHECK(flipped.volume->texels == roof.volume->texels);
  // Changing only the normals must invalidate the solid-side classification.
  for (auto& vertex : mesh.vertices) vertex.normal = -air;
  Result floor(Scene{}, chunks, &flipped);
  CHECK(floor.channel({0,0.5f,0}, 3) == 255);
  CHECK(floor.channel({0,0.5f,0}, 1) == 255);
  CHECK(floor.channel({0,-0.5f,0}, 3) == 0);
}

TEST_CASE("A thin two-sided standalone roof blocks bounce without claiming surrounding air")
{
  Scene scene;
  auto plane = Box(1, BrushType::Standalone, {0,0,0}, {12,1,12});
  plane.shape = PrimitiveShape::Plane;
  scene.objects.push_back(plane);
  Result roof(scene);
  CHECK(roof.channel({0,-0.5f,0}, 3) == 255);
  CHECK(roof.channel({0,0.5f,0}, 1) == 255);
  CHECK(roof.channel({0,-0.5f,0}, 1) == 0);
  CHECK(roof.channel({0,-0.5f,0}, 2) == 0);
}

TEST_CASE("Buried chamber walls stay dark across the shader interpolation footprint")
{
  Layout layout;
  Chamber room;
  room.id = layout.NewId();
  room.shell.mode = RockMode::Buried;
  room.radius = 5;
  room.height = 6;
  layout.chambers.push_back(room);
  CaveMesher mesher;
  mesher.Update(layout);
  Result baked(Scene{}, mesher.Chunks());
  REQUIRE(baked.volume);
  const auto& v = *baked.volume;
  int samples = 0, leaked = 0, valid = 0;
  for (const auto& [key, chunk] : mesher.Chunks()) {
    for (const auto& vertex : chunk.mesh.vertices) {
      const auto p = vertex.position + vertex.normal * std::min(0.5f, 0.55f * v.cell);
      const auto base = glm::ivec3(glm::floor((p - v.origin) / v.cell - 0.5f));
      bool air = false, light = false;
      for (int corner = 0; corner < 8; ++corner) {
        const auto c = base + glm::ivec3(corner & 1, (corner >> 1) & 1, (corner >> 2) & 1);
        const auto offset = 4 * ((size_t(c.z) * v.dims.y + c.y) * v.dims.x + c.x);
        air |= v.texels.at(offset + 3) != 0;
        light |= v.texels.at(offset) || v.texels.at(offset + 1) || v.texels.at(offset + 2);
      }
      ++samples;
      if (air) ++valid;
      if (light) ++leaked;
    }
  }
  CHECK(samples > 0);
  CHECK(valid == samples);
  CHECK(leaked == 0);
}

TEST_CASE("Carver floor, CSG roof opening and standalone cover share indirect visibility")
{
  ChunkMap chunks;
  auto& mesh = chunks[ChunkKey{}].mesh;
  mesh.vertices = {{{-8,0,-8},up}, {{8,0,-8},up}, {{8,0,8},up}, {{-8,0,8},up}};
  mesh.indices = {0,1,2, 0,2,3};
  Result floor(Scene{}, chunks);
  const glm::vec3 low(0.5f, 0.5f, 0.5f);
  CHECK(floor.channel(low, 0) < floor.channel({0,2.5f,0}, 0));
  CHECK(floor.channel(low, 1) == 255);
  CHECK(floor.channel(low, 2) > floor.channel({0,2.5f,0}, 2));

  Scene scene;
  scene.objects = {Box(1, BrushType::Additive, {0,5,0}, {16,1,16}),
                   Box(2, BrushType::Subtractive, {0,5,0}, {6,3,6})};
  Result open(scene, chunks);
  CHECK(open.channel(low, 2) > 0);
  auto cover = Box(3, BrushType::Standalone, {0,5,0}, {8,1,8});
  cover.shape = PrimitiveShape::Plane;
  scene.objects.push_back(cover);
  Result covered(scene, chunks, &open);
  CHECK(covered.channel(low, 2) == 0);
  Result full(scene, chunks);
  REQUIRE(full.volume);
  CHECK(covered.volume->texels == full.volume->texels);
}

TEST_CASE("Standalone and CSG floors both reflect sunlight and occlude ambient sky")
{
  for (auto mode : {BrushType::Standalone, BrushType::Additive}) {
    Scene scene;
    scene.objects.push_back(Box(1, mode, {0,-0.5f,0}, {12,1,12}));
    Result floor(scene);
    CHECK(floor.channel({0,0.5f,0}, 0) < 255);
    CHECK(floor.channel({0,0.5f,0}, 2) > 0);
    CHECK(floor.channel({0,2.5f,0}, 2) < floor.channel({0,0.5f,0}, 2));
  }
}

TEST_CASE("Repainting CSG and standalone reflectors updates both indirect light paths")
{
  for (auto mode : {BrushType::Standalone, BrushType::Additive}) {
    Scene scene;
    scene.objects.push_back(Box(1, mode, {0,-0.5f,0}, {12,1,12}));
    scene.objects[0].albedo.rgb = {1,0,0};
    Result red(scene);
    REQUIRE(red.volume);
    const auto& v = *red.volume;
    const int stride = 4 * v.dims.x * v.dims.y * v.dims.z;
    REQUIRE(v.texels.size() == size_t(stride) * 4);
    scene.objects[0].albedo.rgb = {0,0,1};
    Result blue(scene, {}, &red);
    Result full(scene);
    REQUIRE(blue.volume);
    REQUIRE(full.volume);
    CHECK(blue.volume->texels == full.volume->texels);
    const glm::vec3 p(0.5f);
    for (int offset : {stride, 2*stride}) {
      CHECK(red.channel(p, offset) > 0);
      CHECK(red.channel(p, offset+2) == 0);
      CHECK(blue.channel(p, offset) == 0);
      CHECK(blue.channel(p, offset+2) > 0);
    }
    CHECK(red.channel(p, 1) == blue.channel(p, 1));
    CHECK(red.channel(p, stride+3) > 0);
    CHECK(red.channel(p, 2*stride+3) > 0);
    CHECK(red.channel(p, 3*stride+1) > red.channel(p, 3*stride));
  }
}

TEST_CASE("Closed faces block both directions but only the exterior reflects")
{
  for (auto mode : {BrushType::Standalone, BrushType::Additive}) {
    Scene scene;
    auto panel = Box(1, mode, {3,0,0}, {4,1,2});
    panel.transform.rotationDeg.z = 90;
    panel.albedo.rgb = {0.2f, 0.4f, 1};
    scene.objects.push_back(panel);
    WorldLighting world(scene, {});
    SkyUpdate update;
    SkyVisibilityStats stats;
    REQUIRE(world.Bake(up, {}, nullptr, stats, update));
    CHECK(stats.triangles == world.TriangleCount());
    glm::vec3 normal{}, color{};
    const glm::vec3 right(1,0,0);
    float distance = 10;
    REQUIRE(world.ClosestSurface({0,0,0}, right, distance, normal, color));
    CHECK(distance == doctest::Approx(2.5));
    CHECK(normal.x < -0.999f);
    CHECK(color == panel.albedo.rgb);
    distance = 10;
    REQUIRE(world.ClosestSurface({3,0,0}, right, distance, normal, color));
    CHECK(distance == doctest::Approx(0.5));
    CHECK(normal == glm::vec3(0));
    CHECK(color == glm::vec3(0));
  }
}

TEST_CASE("The interior wall of a CSG through-cut faces the opening and records the cutter color")
{
  Scene scene;
  scene.objects = {Box(1, BrushType::Additive, {}, {8,4,8}),
                   Box(2, BrushType::Subtractive, {}, {2,8,2})};
  scene.objects.back().albedo.rgb = {1,0,0};
  scene.objects.back().cut.inherit = false;
  WorldLighting world(scene, {});
  SkyUpdate update;
  SkyVisibilityStats stats;
  REQUIRE(world.Bake(up, {}, nullptr, stats, update));
  float distance = 10;
  CHECK_FALSE(world.Occluded({}, up, distance));
  Result cut(scene);
  CHECK(cut.channel({0.5f,0.5f,0.5f}, 3) == 255);
  CHECK(cut.channel({1.5f,0.5f,0.5f}, 3) == 0);
  glm::vec3 normal{}, color{};
  REQUIRE(world.ClosestSurface({}, {1,0,0}, distance, normal, color));
  CHECK(distance == doctest::Approx(1));
  CHECK(normal.x < -0.999f);
  CHECK(color == glm::vec3(1,0,0));
}

TEST_CASE("Standalone sheets reflect from either side and the grid records world spacing")
{
  Scene scene;
  auto sheet = Box(1, BrushType::Standalone, {-7,0,4}, {8,1,8});
  sheet.shape = PrimitiveShape::Plane;
  scene.objects.push_back(sheet);
  WorldLighting world(scene, {});
  SkyUpdate update;
  SkyVisibilityStats stats;
  SkyVisibilitySettings settings;
  settings.cell = 0.5f;
  auto grid = world.Bake(up, settings, nullptr, stats, update);
  REQUIRE(grid);
  CHECK(grid->cell == 0.5f);
  CHECK(grid->dims == update.next->dims);
  CHECK(grid->origin == update.next->origin);
  CHECK(stats.cells == grid->dims.x * grid->dims.y * grid->dims.z);
  CHECK(grid->texels.size() == size_t(stats.cells) * SkyVolume::worldStride);
  for (float side : {-1.f, 1.f}) {
    glm::vec3 normal{}, color{};
    float distance = 3;
    REQUIRE(world.ClosestSurface({-7,side,4}, -side * up, distance, normal, color));
    CHECK(distance == doctest::Approx(1));
    CHECK(normal.y * side > 0.999f);
  }
  settings.maxCells = 512;
  const auto bounds = world.Bounds();
  auto capped = WorldGrid(bounds, settings);
  REQUIRE(capped);
  CHECK(capped->cell > settings.cell);
  CHECK(capped->dims.x * capped->dims.y * capped->dims.z <= settings.maxCells);
  CHECK(glm::all(glm::lessThanEqual(capped->origin, bounds.min)));
  CHECK(glm::all(glm::greaterThanEqual(capped->origin + glm::vec3(capped->dims) * capped->cell, bounds.max)));
  settings.cell = 0;
  CHECK_FALSE(WorldGrid(bounds, settings));
}

TEST_CASE("Standalone solid interiors carry no interpolation weight")
{
  Scene scene;
  scene.objects.push_back(Box(1, BrushType::Standalone, {}, {4,4,4}));
  Result box(scene);
  CHECK(box.channel({1.5f,0.5f,0.5f}, 3) == 0);
  CHECK(box.channel({2.5f,0.5f,0.5f}, 3) == 255);
}

TEST_CASE("A ray along the split of a standalone face still finds the entry")
{
  Scene scene;
  scene.objects.push_back(Box(1, BrushType::Standalone, {}, {4,4,4}));
  WorldLighting world(scene, {});
  SkyUpdate update;
  SkyVisibilityStats stats;
  REQUIRE(world.Bake(up, {}, nullptr, stats, update));
  for (float x : {-0.00001f, 0.f, 0.00001f}) {
    glm::vec3 normal{}, color{};
    bool inside = false;
    float distance = 10;
    REQUIRE(world.ClosestSurface({x,3,0}, -up, distance, normal, color, &inside));
    CHECK_FALSE(inside);
    CHECK(distance == doctest::Approx(1));
    CHECK(normal.y > 0.999f);
  }
}

TEST_CASE("Probe inspector decodes exact centers, reflected color, face and relighting normal")
{
  Scene scene;
  scene.objects.push_back(Box(1, BrushType::Additive, {0,-1,0}, {10,2,10}));
  scene.objects[0].albedo.rgb = {0,1,0};
  Result floor(scene);
  REQUIRE(floor.volume);
  const auto& v = *floor.volume;
  REQUIRE(ProbeDebug::Available(v));
  const auto q = glm::ivec3(glm::floor((glm::vec3(0.5f) - v.origin) / v.cell));
  const auto p = ProbeDebug::Read(v, q);
  CHECK(p.position == glm::vec3(0.5f));
  CHECK(p.valid);
  CHECK(p.state == ProbeState::Air);
  CHECK(p.sun == 1);
  const auto index=(size_t(q.z)*v.dims.y+q.y)*v.dims.x+q.x;
  const auto low=v.texels[12*v.probes.size()+4*index+3];
  CHECK(p.sky == doctest::Approx((256*floor.channel(p.position,0)+low)/65535.f));
  CHECK(p.reflected.g > 0);
  CHECK(p.reflected.r == 0);
  CHECK(p.tint.g > 0);
  CHECK(p.face == up);
  CHECK(p.normal.y > 0.99f);
  CHECK(p.distance == doctest::Approx(0.5f).epsilon(0.08));
  const auto interior = ProbeDebug::Read(v, q - glm::ivec3(0,1,0));
  CHECK_FALSE(interior.valid);
  CHECK(interior.state == ProbeState::Solid);
  CHECK_FALSE(ProbeDebug::Read(v, v.dims).valid);
  SkyVolume truncated = v;
  truncated.probes.pop_back();
  CHECK_FALSE(ProbeDebug::Available(truncated));
}

TEST_CASE("Model import, cached geometry, slots, reimport, UV bake and picking")
{
  auto dir=ProjectRoot()/"assets"/"models";
  Scene s;
  std::string error;
  auto load=[&](const char* file,float scale) {
    bool ok=ImportModel(s,dir/file,"Signal",scale,error);
    INFO(error);
    REQUIRE(ok);
  };
  load("Signal.gltf",1);
  REQUIRE(s.models.size()==1);
  auto& model=s.models.front();
  REQUIRE(model.slots.size()==2);
  REQUIRE(model.Geometry());
  CHECK(model.Geometry()->indices.size()==72);
  CHECK(s.materials.Pages()->names.size()==1);
  auto key=model.revision;
  model.slots[1].material="Blue";
  auto& m=s.materials.entries.emplace_back();
  m.name="Blue";
  m.baseColor.rgb={0,0,1};
  load("Signal.glb",1);
  CHECK(s.models.front().revision==key);
  REQUIRE(s.models.front().slots[1].material=="Blue");
  CHECK_FALSE(ImportModel(s,dir/"Signal.bin","Signal",1,error));
  CHECK(s.models.front().revision==key);
  auto& o=s.objects.emplace_back(Box(7,BrushType::Standalone,{},glm::vec3(1)));
  o.model="Signal";
  o.collides=true;
  auto saved=json(s).get<Scene>();
  REQUIRE(saved.models[0].Geometry());
  auto source=MakeObjectActor("Prop");
  auto& part=std::get<MeshPart>(source.components.front());
  part.model="Signal";
  part.offset={1,0,0};
  part.scale=glm::vec3(1);
  auto& prop=saved.actors.emplace_back();
  prop.id=10;
  prop.asset="Prop";
  prop.transform.position={4,0,0};
  float bound=1.5f;
  uint32_t selected=0;
  CHECK_FALSE(PickActor(saved,{source},{5,3,0},-up,bound,selected));
  bound=4;
  REQUIRE(PickActor(saved,{source},{5,3,0},-up,bound,selected));
  CHECK(selected==10);
  CHECK(bound==doctest::Approx(1.75f));
  StaticMesh collision;
  REQUIRE(ModelCollision(saved,saved.objects[0],collision));
  REQUIRE(collision.indices.size()==72);
  Physics physics;
  REQUIRE(physics.Init());
  physics.SetStaticMeshes({collision});
  RayHit hit;
  REQUIRE(physics.Raycast({0,3,0},-up,10,hit));
  CHECK(hit.distance==doctest::Approx(1.75f));
  saved.objects[0].collides=false;
  CHECK_FALSE(ModelCollision(saved,saved.objects[0],collision));
  float distance=10;
  uint32_t id=0;
  REQUIRE(RaycastObjects(saved,{0,3,0},-up,distance,id));
  CHECK(id==7);
  CHECK(distance==doctest::Approx(1.75f));
  WorldLighting lighting(saved,{});
  auto donors=lighting.GenerateSurfels(.2f);
  REQUIRE(donors->batches.size()==2);
  CHECK(donors->batches[1]->samples[0].diffuse==glm::vec3(0,0,1));
  SkyVisibilityStats stats;
  SkyUpdate update;
  REQUIRE(lighting.Bake(up,{},nullptr,stats,update));
  glm::vec3 normal,color;
  distance=10;
  REQUIRE(lighting.ClosestSurface({0,3,0},-up,distance,normal,color));
  CHECK(color==glm::vec3(0,0,1));
  distance=10;
  REQUIRE(lighting.ClosestSurface({0,.5f,2},{0,0,-1},distance,normal,color));
  const auto pages=saved.materials.Pages();
  auto base=pages->Sample(0,{.5f,.5f});
  CHECK(glm::length(color-base*glm::vec3(.4f,.5f,.7f))<.001f);
  load("Signal.glb",2);
  CHECK(s.models[0].revision!=key);
  CHECK(s.objects[0].model=="Signal");
  REQUIRE(RaycastObjects(s,{0,3,0},-up,distance,id));
  CHECK(distance==doctest::Approx(.5f));
}

TEST_CASE("Shared material survives scene reload and shades cave, cuts and standalone donors")
{
  ChunkMap chunks;
  auto& mesh = chunks[ChunkKey{-1,0,3}].mesh;
  mesh.vertices = {{{-5,0,0},up},{{-3,0,0},up},{{-3,0,2},up}};
  mesh.indices = {0,1,2};
  Scene s;
  s.objects = {Box(1,BrushType::Additive,{}, {6,2,6}),Box(2,BrushType::Subtractive,{}, {2,4,2}),
               Box(3,BrushType::Standalone,{10,1,0},{2,1,2})};
  s.objects[1].cut.inherit=false;
  auto& m=s.materials.entries.emplace_back();
  m.baseColor.rgb={1,.5f,.25f};
  m.metallic=.5f;
  m.emission.rgb={0,1,0};
  s.materials.rock=m.name;
  for (auto& o:s.objects) o.material=m.name;
  auto loaded=json(s).get<Scene>();
  WorldLighting world(loaded,chunks);
  auto first=world.GenerateSurfels(.5f);
  REQUIRE(first->batches.size()==4);
  for (const auto& batch:first->batches) {
    REQUIRE_FALSE(batch->samples.empty());
    CHECK(batch->samples.front().diffuse==glm::vec3(.5f,.25f,.125f));
    CHECK(batch->samples.front().emission==glm::vec3(0,1,0));
  }
  SkyVisibilityStats stats;
  SkyUpdate update;
  SkyVisibilitySettings settings;
  settings.rays=8;
  REQUIRE(world.Bake(up,settings,nullptr,stats,update));
  glm::vec3 normal,color;
  float distance=10;
  REQUIRE(world.ClosestSurface({10,4,0},-up,distance,normal,color));
  CHECK(color==glm::vec3(.5f,.25f,.125f));
  loaded.materials.entries[0].metallic=1;
  auto edited=WorldLighting(loaded,chunks).GenerateSurfels(.5f,first.get());
  for (auto& batch:edited->batches) CHECK(batch->samples.front().diffuse==glm::vec3(0));
}

TEST_CASE("Local CSG face assignments follow rotation and invalidate the correct surface")
{
  Scene s;
  auto& box=s.objects.emplace_back(Box(1,BrushType::Additive,{0,0,0},{2,2,2}));
  box.transform.rotationDeg={0,0,90};
  box.albedo.rgb={0,1,0};
  auto& m=s.materials.entries.emplace_back();
  m.baseColor.rgb={1,0,0};
  box.faceMaterials.positiveX=m.name;
  auto geometry=s.Geometry();
  const auto& mesh=*geometry->surfaces.at(1);
  size_t sum=0;
  for (const auto count:mesh.faceCounts) sum+=count;
  CHECK(sum==mesh.indices.size());
  REQUIRE(mesh.faceCounts[0]>0);
  WorldLighting world(s,{});
  auto samples=world.GenerateSurfels(.25f);
  REQUIRE(samples->batches.size()==1);
  int top=0,other=0;
  for (const auto& sample:samples->batches[0]->samples) {
    if (sample.normal.y>.99f) {
      ++top;
      REQUIRE(sample.diffuse==glm::vec3(1,0,0));
    } else {
      ++other;
      REQUIRE(sample.diffuse==glm::vec3(0,1,0));
    }
  }
  CHECK(top>0);
  CHECK(other>0);
  box.faceMaterials.positiveX.clear();
  CHECK(s.Geometry()==geometry);
  auto reset=WorldLighting(s,{}).GenerateSurfels(.25f,samples.get());
  CHECK(reset->batches[0]!=samples->batches[0]);
}

TEST_CASE("Project Slate pages decode once and texture both probe and surfel samples")
{
  Scene scene;
  auto& m=scene.materials.entries.emplace_back();
  m.baseMap="slate_base.png";
  m.ormMap="slate_orm.png";
  m.normalMap="slate_normal.png";
  m.projection=Projection::XZ;
  scene.materials.entries.push_back(scene.materials.entries.front());
  scene.materials.entries.back().name="Other";
  auto pages=scene.materials.Pages();
  REQUIRE(pages->errors.empty());
  REQUIRE(pages->names.size()==3);
  CHECK(scene.materials.Pages()==pages);
  CHECK(pages->pixels.size()==3*TexturePages::side*TexturePages::side*4);
  auto& floor=scene.objects.emplace_back(Box(1,BrushType::Standalone,{}, {2,1,2}));
  floor.material="Stone";
  auto ref=scene.materials.Resolve(floor.material,{1,1,1},Projection::Primitive,0,glm::mat4(1),*pages);
  WorldLighting world(scene,{});
  auto samples=world.GenerateSurfels(.25f);
  REQUIRE(samples->batches.size()==1);
  const auto& donor=samples->batches.front()->samples.front();
  CHECK(donor.diffuse==ref.Evaluate(*pages,donor.position,donor.normal).diffuse);
  SkyVisibilityStats stats;
  SkyUpdate update;
  REQUIRE(world.Bake(up,{},nullptr,stats,update));
  glm::vec3 normal,color;
  float distance=10;
  REQUIRE(world.ClosestSurface({.25f,2,.5f},-up,distance,normal,color));
  CHECK(color==ref.Evaluate(*pages,{.25f,.5f,.5f},up).diffuse);
  CHECK(glm::length(color-ref.Evaluate(*pages,{.5f,.5f,.5f},up).diffuse)>.001f);
}

TEST_CASE("Texture pages wrap, respect UV offsets and bound missing assets")
{
  MaterialLibrary library;
  auto& m=library.entries.emplace_back();
  m.baseMap="stripe.png";
  m.projection=Projection::XZ;
  TexturePages pages;
  pages.names={"s:stripe.png"};
  const auto side=TexturePages::side;
  pages.pixels.resize(side*side*4);
  for (unsigned i=0;i<side*side;++i) pages.pixels[4*i+(i%side<side/2 ? 0 : 1)]=255;
  auto sample=[&] {
    return library.Resolve(m.name,glm::vec3(0),Projection::Dominant,0,glm::mat4(1),pages)
      .Evaluate(pages,{-.75f,0,.5f},up).diffuse;
  };
  CHECK(sample()==glm::vec3(1,0,0));
  m.offsetU=.5f;
  CHECK(sample()==glm::vec3(0,1,0));
  for(unsigned i=0;i<TexturePages::limit+1;++i)
    library.entries.emplace_back().baseMap="../missing"+std::to_string(i);
  auto failed=library.Pages();
  CHECK(failed->overflow);
  CHECK(failed->requested.size()==TexturePages::limit);
  CHECK_FALSE(failed->errors.empty());
}

TEST_CASE("Surfel density follows surface area and survives edits by owner")
{
  ChunkMap chunks;
  auto& mesh = chunks[ChunkKey{-1,0,3}].mesh;
  mesh.vertices = {{{-5,0,0},up}, {{-3,0,0},up}, {{-3,0,2},up}, {{-5,0,2},up}};
  mesh.indices = {0,1,2, 0,2,3};
  Scene scene;
  scene.objects = {Box(1, BrushType::Additive, {}, {6,2,6}),
                   Box(2, BrushType::Subtractive, {}, {2,4,2}),
                   Box(3, BrushType::Standalone, {10,1,0}, {2,1,2})};
  scene.objects.back().shape = PrimitiveShape::Plane;
  scene.objects[1].albedo.rgb = {1,0,0};
  scene.objects[1].cut.inherit = false;
  auto first = WorldLighting(scene,chunks).GenerateSurfels(0.25f);
  REQUIRE(first);
  REQUIRE(first->batches.size() == 4);
  CHECK_FALSE(first->limited);
  CHECK(first->area == doctest::Approx(4 + 64 + 48 + 16 + 8));
  CHECK(first->count == 140*16);
  const auto& caveBatch = *first->batches[0];
  CHECK(caveBatch.owner.x == -1);
  CHECK(caveBatch.owner.z == 3);
  CHECK(caveBatch.samples.size() == 64);
  CHECK(caveBatch.samples.front().normal == up);
  const auto& cut = *first->batches[2];
  CHECK(cut.owner.id == 2);
  CHECK(cut.albedo == glm::vec3(1,0,0));
  bool inward = true;
  for (auto& sample : cut.samples)
    inward &= glm::dot(sample.normal, sample.position) < -0.99f;
  CHECK(inward);
  const auto& sheet = *first->batches[3];
  REQUIRE(sheet.samples.size() == 128);
  CHECK(sheet.samples.front().position.y == doctest::Approx(1));
  CHECK(sheet.samples[0].normal == -sheet.samples[1].normal);
  CHECK(sheet.samples[0].position == sheet.samples[1].position);
  scene.objects.back().transform.position.y += 2;
  auto edited = WorldLighting(scene,chunks).GenerateSurfels(0.25f, first.get());
  REQUIRE(edited);
  CHECK(edited->reused == first->count - 128);
  CHECK(edited->batches[0] == first->batches[0]);
  CHECK(edited->batches[3]->samples.front().position.y == doctest::Approx(3));
  scene.objects.pop_back();
  auto removed = WorldLighting(scene,chunks).GenerateSurfels(0.25f, edited.get());
  CHECK(removed->batches.size() == 3);
  CHECK(removed->reused == removed->count);
}

TEST_CASE("Surfel generation respects cancellation, input bounds and density budget")
{
  Scene scene;
  scene.objects = {Box(5, BrushType::Standalone, {}, {100,1,100})};
  scene.objects[0].shape = PrimitiveShape::Plane;
  WorldLighting world(scene,{});
  std::atomic<bool> cancel{true};
  CHECK_FALSE(world.GenerateSurfels(0.1f,nullptr,&cancel));
  CHECK_THROWS(world.GenerateSurfels(0));
  auto bounded = world.GenerateSurfels(0.1f);
  REQUIRE(bounded);
  CHECK(bounded->limited);
  CHECK(bounded->count <= SurfelSet::limit);
  CHECK(bounded->count > 0);
  CHECK(bounded->batches[0]->samples[0].area * bounded->count == doctest::Approx(20000));
}
namespace {
void AddPanel(Scene& scene, ChunkMap& chunks, SurfelSource type, int id, float x, float y, float width, bool floor)
{
  if (type == SurfelSource::Carver) {
    auto& mesh = chunks[ChunkKey{id,0,0}].mesh;
    const auto n = floor ? up : -up;
    const float l = x-width/2, r = x+width/2;
    mesh.vertices = {{{l,y,-2},n},{{r,y,-2},n},{{r,y,2},n},{{l,y,2},n}};
    mesh.indices = {0,1,2,0,2,3};
  } else {
    const bool sheet = type == SurfelSource::Standalone;
    auto o = Box(id, sheet ? BrushType::Standalone : BrushType::Additive,
                 {x,y+(sheet ? 0.f : floor ? -0.25f : 0.25f),0},{width,0.5f,4});
    if (sheet) o.shape = PrimitiveShape::Plane;
    o.albedo.rgb = floor ? glm::vec3(1,0,0) : glm::vec3(1);
    scene.objects.push_back(o);
  }
}
}  // namespace

TEST_CASE("Each geometry type reflects into both others and receives a second bounce")
{
  using Source = SurfelSource;
  for (int donor = 0; donor < 3; ++donor) {
    CAPTURE(donor);
    Scene scene;
    ChunkMap chunks;
    AddPanel(scene,chunks,Source(donor),1,0,0,4,true);
    AddPanel(scene,chunks,Source((donor+1)%3),2,-1,2,2,false);
    AddPanel(scene,chunks,Source((donor+2)%3),3,1,2,2,false);
    SurfelLighting input;
    Light spot;
    spot.type = LightType::Spot;
    spot.position = {0,1,0};
    spot.rotationDeg = {-90,0,0};
    spot.spotAngleDeg = 110;
    spot.color.rgb = glm::vec3(1);
    input.lights.push_back(spot);
    auto set = WorldLighting(scene,chunks).SolveSurfels(0.25f,input);
    REQUIRE(set);
    REQUIRE(set->lighting.size() == 3);
    REQUIRE(set->preview);
    CHECK(ValidSurfaceVolume(*set->preview));
    glm::vec3 direct(0), first(0), second(0);
    for (size_t b = 0; b < set->batches.size(); ++b) {
      const auto& batch = *set->batches[b];
      REQUIRE(set->lighting[b].size() == batch.samples.size());
      glm::vec3 received(0), returned(0), source(0);
      for (size_t i = 0; i < batch.samples.size(); ++i) {
        const auto& s = batch.samples[i];
        const auto& v = set->lighting[b][i];
        direct += v.direct * batch.albedo * s.area;
        first += v.first * s.area;
        second += v.second * s.area;
        if (s.normal.y < -0.99f) {
          received += v.first;
          source += v.direct;
        }
        if (s.normal.y > 0.99f) returned += v.second;
      }
      if (batch.owner.source == Source(donor)) {
        CHECK(returned.r > 0);
      } else {
        CHECK(source == glm::vec3(0));
        CHECK(received.r > 0);
        if (Source(donor) == Source::Carver) CHECK(received.g > 0);
        else CHECK(received.g == 0);
      }
    }
    CHECK(glm::all(glm::lessThanEqual(first,direct + 0.001f)));
    CHECK(glm::all(glm::lessThanEqual(second,first + 0.001f)));

    // Reusing surface locations must never reuse irradiance after lights change.
    input.lights.front().enabled = false;
    auto dark = WorldLighting(scene,chunks).SolveSurfels(0.25f,input,set.get());
    REQUIRE(dark);
    CHECK(dark->reused == set->count);
    float energy = 0;
    for (auto& batch : dark->lighting)
      for (auto& v : batch) energy += glm::length(v.direct + v.first + v.second);
    CHECK(energy == 0);
  }
}

TEST_CASE("Transport invalidation matches a clean bake after insertion, relocation and removal")
{
  Scene scene;
  ChunkMap chunks;
  AddPanel(scene,chunks,SurfelSource::Carver,1,0,0,4,true);
  AddPanel(scene,chunks,SurfelSource::Standalone,3,0,2,4,false);
  SurfelLighting input;
  input.skyTop = glm::vec3(1);
  input.skyHorizon = glm::vec3(0.25f);
  Light lamp;
  lamp.position = {0,1,0};
  input.lights.push_back(lamp);
  auto solve = [&](const SurfelSet* prior) {
    return WorldLighting(scene,chunks).SolveSurfels(0.25f,input,prior,nullptr,SurfaceLayout::Continuous);
  };
  auto prior = solve(nullptr);
  REQUIRE(prior);
  auto compare = [&] {
    auto incremental = solve(prior.get());
    auto clean = solve(nullptr);
    REQUIRE(incremental);
    REQUIRE(clean);
    REQUIRE(incremental->preview);
    REQUIRE(clean->preview);
    CHECK(incremental->preview->texels == clean->preview->texels);
    REQUIRE(incremental->lighting.size() == clean->lighting.size());
    float worst = 0;
    for (size_t b = 0; b < clean->lighting.size(); ++b) {
      REQUIRE(incremental->lighting[b].size() == clean->lighting[b].size());
      for (size_t i = 0; i < clean->lighting[b].size(); ++i) {
        const auto& a = incremental->lighting[b][i];
        const auto& c = clean->lighting[b][i];
        worst = std::max(worst,glm::distance(a.direct,c.direct)+glm::distance(a.first,c.first)
                        +glm::distance(a.second,c.second)+std::abs(a.accessibility-c.accessibility));
      }
    }
    CHECK(worst < 1e-6f);
    prior = incremental;
  };
  input.lights[0].position.x = 1;
  input.skyTop = glm::vec3(0.4f);
  compare();
  CHECK(prior->reusedPaths == prior->count);
  AddPanel(scene,chunks,SurfelSource::CSG,2,0,3,2,false);
  compare();
  CHECK(prior->reusedPaths > 0);
  CHECK(prior->reusedPaths < prior->reused);
  scene.objects.back().transform.position.y = 1;
  compare();
  scene.objects.pop_back();
  compare();
}

TEST_CASE("Shared edges block both ray directions across all geometry sources")
{
  for (auto kind : {SurfelSource::Carver,SurfelSource::CSG,SurfelSource::Standalone}) {
    Scene scene;
    ChunkMap chunks;
    AddPanel(scene,chunks,kind,1,0,0,4,true);
    WorldLighting world(scene,chunks);
    REQUIRE(world.SolveSurfels(0.5f,SurfelLighting{}));
    for (float side : {-1.f,1.f}) {
      for (int i = -7; i <= 7; ++i) {
        const float x = i*0.25f;
        float distance = 4;
        CHECK(world.Occluded({x,side,x},-side*up,distance));
      }
      float distance = 4;
      CHECK_FALSE(world.Occluded({2.1f,side,0},-side*up,distance));
    }
  }
}

TEST_CASE("Progressive passes retain bounded preview paths and reset on changed geometry")
{
  Scene scene;
  ChunkMap chunks;
  AddPanel(scene,chunks,SurfelSource::Carver,1,0,0,4,true);
  AddPanel(scene,chunks,SurfelSource::Standalone,2,0,1,2,false);
  AddPanel(scene,chunks,SurfelSource::CSG,3,0,2,4,false);
  SurfelLighting env;
  env.skyTop = env.skyHorizon = glm::vec3(1);
  auto solve = [&](const SurfelSet* prior, bool refine) {
    return WorldLighting(scene,chunks).SolveSurfels(.5f,env,prior,nullptr,SurfaceLayout::Continuous,refine);
  };
  auto first = solve(nullptr,false);
  REQUIRE(first);
  auto next = first;
  for (unsigned pass = 2; pass <= 8; ++pass) {
    next = solve(next.get(),true);
    REQUIRE(next);
    CHECK(next->completedPasses == pass);
    REQUIRE(next->preview);
    CHECK(next->preview->pageCapacity == 4000);
    CHECK(next->preview->pageCount <= next->preview->pageCapacity);
    CHECK(next->preview->occupiedCells > 0);
    unsigned filled = 0;
    for (unsigned j=0; j<next->preview->pageCount; ++j)
      filled += next->preview->texels[32768*12+j];
    CHECK(filled == next->preview->occupiedCells);
    CHECK(next->transportBytes <= (8u<<20));
    CHECK(next->transport == first->transport);
    CHECK(next->reusedPaths == 0);
    CHECK(next->count == first->count);
  }
  bool changed = false;
  for (size_t b = 0; b < next->lighting.size(); ++b)
    for (size_t i = 0; i < next->lighting[b].size(); ++i)
      changed |= next->lighting[b][i].accessibility != first->lighting[b][i].accessibility;
  CHECK(changed);
  CHECK(first->completedPasses == 1);
  env.skyTop = env.skyHorizon = glm::vec3(0);
  auto dark = solve(next.get(),false);
  REQUIRE(dark);
  CHECK(dark->completedPasses == 1);
  CHECK(dark->reusedPaths == dark->count);
  for (const auto& batch : dark->lighting)
    for (const auto& sample : batch) CHECK(sample.first == glm::vec3(0));
  chunks.clear();
  auto edited = solve(dark.get(),true);
  REQUIRE(edited);
  CHECK(edited->completedPasses == 1);
}

TEST_CASE("Variance filtering reduces indirect outliers without changing direct or AO")
{
  Scene scene;
  ChunkMap chunks;
  AddPanel(scene,chunks,SurfelSource::Carver,1,0,0,4,true);
  AddPanel(scene,chunks,SurfelSource::Standalone,2,0,2,4,false);
  SurfelLighting env;
  Light lamp;
  lamp.position = {0,0.35f,0};
  env.lights.push_back(lamp);
  env.smoothing = 0;
  auto raw = WorldLighting(scene,chunks).SolveSurfels(0.25f,env);
  REQUIRE(raw);
  env.smoothing = 1;
  auto smooth = WorldLighting(scene,chunks).SolveSurfels(0.25f,env,raw.get());
  REQUIRE(smooth);
  double before = 0, after = 0;
  glm::vec3 energy(0);
  for (size_t b = 0; b < raw->lighting.size(); ++b) {
    for (size_t i = 0; i < raw->lighting[b].size(); ++i) {
      const auto& r = raw->lighting[b][i];
      const auto& s = smooth->lighting[b][i];
      REQUIRE(r.direct == s.direct);
      REQUIRE(r.accessibility == s.accessibility);
      CHECK(r.rawIndirect == r.first+r.second);
      CHECK(std::isfinite(s.variance));
      CHECK(s.variance >= 0);
      before += glm::dot(r.first,r.first);
      after += glm::dot(s.first,s.first);
      energy += (s.first-r.first)*raw->batches[b]->samples[i].area;
    }
  }
  CHECK(after < before);
  CHECK(glm::length(energy) < 0.0001f);
}

TEST_CASE("Opaque partition blocks point light and transport through both passes")
{
  Scene scene;
  ChunkMap chunks;
  AddPanel(scene,chunks,SurfelSource::Carver,1,0,0,4,true);
  AddPanel(scene,chunks,SurfelSource::CSG,2,0,2,4,false);
  AddPanel(scene,chunks,SurfelSource::Standalone,3,0,1,6,true);
  SurfelLighting input;
  Light light;
  light.position = {0,0.5f,0};
  input.lights.push_back(light);
  auto set = WorldLighting(scene,chunks).SolveSurfels(0.3f,input);
  REQUIRE(set);
  REQUIRE(set->lighting.size() == 3);
  CHECK(set->lighting[0][0].direct.r > 0);
  float leaked = 0;
  for (const auto& v : set->lighting[1]) leaked += glm::length(v.direct + v.first + v.second);
  CHECK(leaked == 0);
  std::atomic<bool> cancel{true};
  CHECK_FALSE(WorldLighting(scene,chunks).SolveSurfels(0.25f,input,nullptr,&cancel));
}

TEST_CASE("Open surface receives sunlight and sky without self reflection")
{
  Scene scene;
  ChunkMap chunks;
  AddPanel(scene,chunks,SurfelSource::Carver,1,0,0,2,true);
  SurfelLighting input;
  input.sunlight = {1,2,3};
  input.skyHorizon = input.skyTop = glm::vec3(0.25f);
  auto set = WorldLighting(scene,chunks).SolveSurfels(0.5f,input);
  REQUIRE(set);
  const auto& v = set->lighting.at(0).at(0);
  CHECK(v.direct == glm::vec3(1.25f,2.25f,3.25f));
  CHECK(v.accessibility == 1);
  CHECK(v.first == glm::vec3(0));
  CHECK(v.second == glm::vec3(0));
}
TEST_CASE("35W fine depth boundary keeps overlapping parallel Carver sheets strict")
{
  // At 50 cm spacing the sheets are just 0.1 cells apart. The distant box
  // aligns y=0 with a fine depth cut, and x=z=0 with a four-page corner.
  for(float overlap:{2.f,.44f}) {
    CAPTURE(overlap);
    Scene scene;
    scene.objects.push_back(Box(scene.NewId(),BrushType::Standalone,{4,-1.75f,0},{.2f,.2f,.2f}));
    ChunkMap chunks;
    auto& m=chunks[{0,0,0}].mesh;
    auto panel=[&](float lo,float hi,float y) {
      const auto i=unsigned(m.vertices.size());
      m.vertices.push_back({{lo,y,-2},up});
      m.vertices.push_back({{lo,y, 2},up});
      m.vertices.push_back({{hi,y, 2},up});
      m.vertices.push_back({{hi,y,-2},up});
      m.indices.insert(m.indices.end(),{i,i+1,i+2,i,i+2,i+3});
    };
    // Full overlap tests occupied depth pads. Staggered ends also put
    // incompatible depth copies next to real samples on each side.
    panel(-2,overlap,-.025f);
    panel(-overlap,2,.025f);
    SurfelLighting env;
    env.pathSamples=2;
    env.pathDepth=1;
    env.smoothing=0;
    env.tiles=std::make_shared<TileRequest>();
    auto set=WorldLighting(scene,chunks).BakeTiles(.5f,env);
    REQUIRE(set);
    REQUIRE(set->preview);
    const auto& field=*set->preview;
    REQUIRE(field.fineDepthBands);
    REQUIRE(field.origin==glm::vec3(-8));
    for(float x:{-.02f,.02f}) for(float z:{-.02f,.02f}) for(float sign:{-1.f,1.f}) {
      CAPTURE(x);
      CAPTURE(z);
      CAPTURE(sign);
      SurfelLight sample;
      TileReconstruction fit;
      REQUIRE(ReadSurfacePage(field,{x,sign*.025f,z},up,0,sample,false,&fit));
      CHECK(fit.coverage>.99f);
      // Still in the same band, but in empty space. A relaxed curve tap
      // would accept this point and blend across the separation.
      CHECK_FALSE(ReadSurfacePage(field,{x,sign*.005f,z},up,0,sample,false,&fit));
      CHECK(fit.rejected);
      CHECK(fit.support==0.f);
    }
  }
}

TEST_CASE("35W guided first bounce preserves energy through a small skylight and respects a sealed roof")
{
  // Square well, black walls, red floor, vertical sun. The only possible
  // first bounce on the roof underside is from the 50 cm sunlit square.
  auto measure=[](bool guided, unsigned paths, bool sealed, unsigned depth=1) {
    Scene scene;
    auto panel=[&](glm::vec3 center, glm::vec3 size, glm::vec3 rotation={}) {
      auto o=Box(scene.NewId(),BrushType::Standalone,center,size);
      o.shape=PrimitiveShape::Plane;
      o.transform.rotationDeg=rotation;
      o.albedo.rgb=glm::vec3(depth>1 ? .55f : 0.f);
      scene.objects.push_back(o);
      return o.id;
    };
    panel({0,0,0},{4,1,4});
    scene.objects.back().albedo.rgb={.6f,0,0};
    const auto left=panel({-1.125f,2,0},{1.75f,1,4});
    const auto right=panel({1.125f,2,0},{1.75f,1,4});
    for(float sign:{-1.f,1.f}) {
      panel({0,2,sign*1.125f},{.5f,1,1.75f});
      panel({0,1,sign*2},{4,1,2},{90,0,0});
      panel({sign*2,1,0},{2,1,4},{0,0,90});
    }
    if(sealed) panel({0,2,0},{.5f,1,.5f});
    SurfelLighting env;
    auto request=std::make_shared<TileRequest>();
    request->guideSun=guided;
    env.tiles=request;
    env.pathDepth=depth;
    env.pathSamples=paths;
    env.smoothing=0;
    env.sunlight=glm::vec3(1);
    env.sunDirection=up;
    auto set=WorldLighting(scene,{}).BakeTiles(.5f,env);
    REQUIRE(set);
    REQUIRE(set->preview);
    struct Result { double mean=0, reference=0, variance=0, later=0, laterSquared=0; unsigned covered=0,lit=0; };
    Result result;
    // Use texel centers. Compare against an independent quadrature of
    // cos(theta_floor)*cos(theta_roof)/(pi*distance^2) on the opening.
    for(float x:{-1.75f,-1.25f,-.75f,.75f,1.25f,1.75f}) {
      for(float z:{-1.25f,-.75f,-.25f,.25f,.75f,1.25f}) {
        SurfelLight sample;
        REQUIRE(ReadSurfacePage(*set->preview,{x,2,z},-up,x<0?left:right,sample));
        if(depth==1 || sealed) CHECK(sample.second==glm::vec3(0));
        CHECK(sample.second.y==0);
        CHECK(sample.second.z==0);
        result.later+=sample.second.x;
        result.laterSquared+=double(sample.second.x)*sample.second.x;
        CHECK(sample.first.y==0);
        CHECK(sample.first.z==0);
        double target=0;
        if(!sealed) for(int i=0;i<32;++i) for(int j=0;j<32;++j) {
          const double dx=(i+.5)/64-.25-x,dz=(j+.5)/64-.25-z;
          const double r2=4+dx*dx+dz*dz;
          target+=.6*4/(3.141592653589793*64*64*r2*r2);
        }
        const double error=sample.first.x-target;
        result.mean+=sample.first.x;
        result.reference+=target;
        result.variance+=error*error;
        result.lit+=sample.first.x>0;
        ++result.covered;
      }
    }
    result.later/=result.covered;
    result.laterSquared/=result.covered;
    result.mean/=result.covered;
    result.reference/=result.covered;
    const double bias=result.mean-result.reference;
    result.variance=result.variance/result.covered-bias*bias;
    std::printf("35W %s %s paths %u covered %u lit %u mean %.7f reference %.7f error variance %.9g\n",
                sealed?"sealed":"open",guided?"guided":"cosine",paths,result.covered,result.lit,
                result.mean,result.reference,result.variance);
    return result;
  };
  const auto low=measure(false,16,false),guided=measure(true,16,false);
  CHECK(guided.lit>low.lit);
  CHECK(guided.lit>=32);
  CHECK(guided.variance<.25*low.variance);
  CHECK(std::abs(guided.mean-guided.reference)<.20*guided.reference);
  const auto reference=measure(false,2048,false),high=measure(true,2048,false);
  CHECK(std::abs(reference.mean-reference.reference)<.12*reference.reference);
  CHECK(std::abs(high.mean-high.reference)<.05*high.reference);
  CHECK(std::abs(high.mean-reference.mean)<.12*reference.reference);
  for(bool guide:{false,true}) {
    const auto closed=measure(guide,16,true);
    CHECK(closed.covered==guided.covered);
    CHECK(closed.lit==0);
    CHECK(closed.mean==0);
  }

  // With neutral walls the red square can also light the roof via the
  // walls. Check the later band against an independent cosine trace.
  const auto indirect=measure(true,16,false,3);
  const auto control=measure(false,16,false,3);
  const auto converged=measure(false,2048,false,3);
  const auto guidedHigh=measure(true,2048,false,3);
  CAPTURE(indirect.later);
  CAPTURE(control.later);
  CAPTURE(converged.later);
  CAPTURE(guidedHigh.later);
  REQUIRE(converged.later>0);
  CHECK(std::abs(guidedHigh.later-converged.later)<.20*converged.later);
  CHECK(std::abs(indirect.later-converged.later)<.40*converged.later);
  CHECK(indirect.laterSquared-indirect.later*indirect.later <
        control.laterSquared-control.later*control.later);
  CHECK(measure(true,16,true,3).later==0);
}

TEST_CASE("Hybrid volume separates sheet sides, bounce layers and black coverage")
{
  SurfelSet set;
  set.targetSpacing = 0.25f;
  set.area = 0.125;
  set.count = 2;
  auto batch = std::make_shared<SurfelBatch>();
  const glm::vec3 p(-2.25f,1,3);
  batch->samples = {{p,up,0.0625f},{p,-up,0.0625f}};
  set.batches.push_back(batch);
  set.lighting.resize(1);
  set.lighting[0].resize(2);
  set.lighting[0][0].direct = {0,50,0};
  set.lighting[0][0].accessibility = 0.4f;
  set.lighting[0][0].first = {0.2f,0,0};
  set.lighting[0][0].second = {0,0,0.1f};
  const auto grid = ReconstructSurfels(set);
  REQUIRE(grid);
  REQUIRE(ValidSurfaceVolume(*grid));
  const auto dims = grid->dims / glm::ivec3(3,2,2);
  const auto q = glm::ivec3(glm::floor((p-grid->origin)/grid->cell));
  auto read = [&](int axis, int side, int c, int layer = 0) {
    const auto x = q.x + axis * dims.x, y = q.y + side * dims.y;
    return grid->texels.at(4*((size_t(q.z+layer*dims.z)*grid->dims.y+y)*grid->dims.x+x)+c);
  };
  auto decode = [](int code) { return (std::exp2(12.f*code/255.f)-1.f)/64.f; };
  CHECK(read(1,0,3) == 255);
  CHECK(decode(read(1,0,0)) == doctest::Approx(0.2).epsilon(0.03));
  CHECK(read(1,0,1) == 0);
  CHECK(read(1,0,2) == 0);
  CHECK(read(1,0,0,1) == 0);
  CHECK(decode(read(1,0,2,1)) == doctest::Approx(0.1).epsilon(0.03));
  CHECK(read(1,0,3,1) == 102);
  CHECK(read(1,1,2,1) == 0);
  CHECK(read(1,1,3) == 255);
  CHECK(read(1,1,0) == 0);
  CHECK(read(1,1,2) == 0);
  CHECK(read(0,0,3) == 0);
  CHECK(read(2,1,3) == 0);
  batch->samples[1].position = glm::vec3(100);
  const auto large = ReconstructSurfels(set);
  REQUIRE(large);
  CHECK(large->cell > set.targetSpacing);
  CHECK(large->texels.size() <= 8000000);
  CHECK(large->texels.size() == size_t(large->dims.x)*large->dims.y*large->dims.z*4);
  std::atomic<bool> cancel{true};
  CHECK_FALSE(ReconstructSurfels(set,&cancel));
  set.lighting.clear();
  CHECK_FALSE(ReconstructSurfels(set));
}
TEST_CASE("Surface upload rejects malformed and over-budget layouts before staging")
{
  SkyVolume v;
  v.dims = {3,2,2};
  v.texels.resize(48);
  CHECK(ValidSurfaceVolume(v));
  v.texels.pop_back();
  CHECK_FALSE(ValidSurfaceVolume(v));
  v.dims = {2,2,2};
  v.texels.resize(32);
  CHECK_FALSE(ValidSurfaceVolume(v));
  v.dims = {3,2,-2};
  CHECK_FALSE(ValidSurfaceVolume(v));
  v.dims = {300,200,32};
  v.texels.resize(4*12*kSurfaceCells);
  CHECK(ValidSurfaceVolume(v));
  v.dims.z += 2;
  v.texels.resize(4*300*200*34);
  CHECK_FALSE(ValidSurfaceVolume(v));
  v.dims = {300,200,32};
  v.texels.resize(4*12*kSurfaceCells);
  v.cell = 0;
  CHECK_FALSE(ValidSurfaceVolume(v));
}
TEST_CASE("Compare sparse bricks and projected surface pages on the same solved mixed scene")
{
  Scene scene;
  ChunkMap chunks;
  AddPanel(scene,chunks,SurfelSource::Carver,1,0,0,4,true);
  AddPanel(scene,chunks,SurfelSource::CSG,2,-1,2,2,false);
  AddPanel(scene,chunks,SurfelSource::Standalone,3,1,2,2,false);
  SurfelLighting env;
  Light lamp;
  lamp.position = {0,1,0};
  env.lights.push_back(lamp);
  auto set = WorldLighting(scene,chunks).SolveSurfels(0.2f,env);
  REQUIRE(set);
  for (auto layout : {SurfaceLayout::SparseBricks,SurfaceLayout::VirtualLightmaps,SurfaceLayout::Continuous}) {
    auto field = PackSurfacePages(*set,layout);
    REQUIRE(field);
    REQUIRE(ValidSurfaceVolume(*field));
    CHECK(field->texels.size() <= 7680000);
    size_t hits = 0;
    double error = 0, energy = 0;
    for (size_t b = 0; b < set->batches.size(); ++b) {
      auto& batch = *set->batches[b];
      for (size_t i = 0; i < batch.samples.size(); ++i) {
        auto& s = batch.samples[i];
        SurfelLight read{};
        if (ReadSurfacePage(*field,s.position,s.normal,batch.owner.id,read)) ++hits;
        const auto& l = set->lighting[b][i];
        const auto expected = l.first+l.second;
        const auto delta = expected-read.first-read.second;
        energy += glm::dot(expected,expected);
        error += glm::dot(delta,delta);
      }
    }
    REQUIRE(energy > 0);
    std::printf("%s: %u pages, %zu bytes, %.3f m, %zu/%zu hits, relative RMS %.4f\n",
        layout == SurfaceLayout::SparseBricks ? "Bricks" : (layout == SurfaceLayout::Continuous ? "Continuous" : "Lightmaps"),field->pageCount,
        field->texels.size(),field->cell,hits,set->count,std::sqrt(error/energy));
    CHECK(hits == set->count);
    CHECK(error < energy*0.25);
    std::atomic<bool> stop{true};
    CHECK_FALSE(PackSurfacePages(*set,layout,&stop));
  }
}

TEST_CASE("Paged lookup preserves opposite sides, empty pages and virtual owner separation")
{
  SurfelSet set;
  set.count = 4;
  set.area = 0.16;
  set.targetSpacing = 0.2f;
  for (uint32_t id : {1u,2u}) {
    auto b = std::make_shared<SurfelBatch>();
    b->owner = {SurfelSource::Standalone,id};
    const glm::vec3 p(-1,float(id)*0.02f,2);
    b->samples = {{p,up,0.04f},{p,-up,0.04f}};
    set.batches.push_back(b);
    set.lighting.emplace_back(2);
    set.lighting.back()[0].first = {float(id),0,0};
    set.lighting.back()[1].second = {0,0,1};
  }
  for (auto mode : {SurfaceLayout::SparseBricks, SurfaceLayout::VirtualLightmaps, SurfaceLayout::Continuous}) {
    auto v = PackSurfacePages(set,mode);
    REQUIRE(v);
    const auto p = set.batches[0]->samples[0].position;
    SurfelLight l;
    REQUIRE(ReadSurfacePage(*v,p,up,1,l));
    CHECK(l.second.b == 0);
    if (mode == SurfaceLayout::VirtualLightmaps) {
      CHECK(l.first.r == doctest::Approx(1).epsilon(0.03));
      CHECK_FALSE(ReadSurfacePage(*v,p,up,3,l));
    }
    REQUIRE(ReadSurfacePage(*v,p,-up,1,l));
    CHECK(l.first.r == 0);
    CHECK(l.second.b == doctest::Approx(1).epsilon(0.03));
    CHECK_FALSE(ReadSurfacePage(*v,glm::vec3(400),up,1,l));
    auto invalid = *v;
    invalid.pageCount = 999999;
    CHECK_FALSE(ValidSurfaceVolume(invalid));
  }
}


// Independent trilinear lookup in the unmodified Dense 4A atlas.
static SurfelLight DenseReference(const SkyVolume& v, glm::vec3 p, glm::vec3 n)
{
  const auto dims = v.dims / glm::ivec3(3,2,2);
  const auto q = (p-v.origin)/v.cell - 0.5f;
  const auto f = glm::fract(q);
  glm::vec4 layers[2]{glm::vec4(0),glm::vec4(0)};
  for (int axis = 0; axis < 3; ++axis) {
    for (int k = 0; k < 8; ++k) {
      const glm::ivec3 bit(k&1,(k>>1)&1,k>>2);
      const auto w = glm::mix(1.f-f,f,glm::vec3(bit));
      auto cell = glm::ivec3(glm::floor(q))+bit;
      REQUIRE(glm::all(glm::greaterThanEqual(cell,glm::ivec3(0))));
      REQUIRE(glm::all(glm::lessThan(cell,dims)));
      cell.x += axis*dims.x;
      if (n[axis]<0) cell.y += dims.y;
      for (int layer = 0; layer < 2; ++layer) {
        const auto index = ((cell.z+layer*dims.z)*v.dims.y+cell.y)*v.dims.x+cell.x;
        for (int c = 0; c < 4; ++c)
          layers[layer][c] += v.texels[4*index+c]*w.x*w.y*w.z*n[axis]*n[axis];
      }
    }
  }
  REQUIRE(layers[0].w > 2.55f);
  SurfelLight l;
  l.first = (glm::exp2(12.f*glm::vec3(layers[0])/layers[0].w)-1.f)/64.f;
  l.second = (glm::exp2(12.f*glm::vec3(layers[1])/layers[0].w)-1.f)/64.f;
  l.accessibility = layers[1].w/layers[0].w;
  return l;
}

TEST_CASE("Adaptive detail preserves base coverage and fades at brick boundaries")
{
  SurfelSet set;
  set.targetSpacing = .25f;
  auto batch = std::make_shared<SurfelBatch>();
  set.batches.push_back(batch);
  auto& lights = set.lighting.emplace_back();
  for (int x=0; x<25; ++x) for (int z=0; z<16; ++z) {
    batch->samples.push_back({{x*.125f,0,z*.125f},up,.015625f});
    auto& light = lights.emplace_back();
    light.first = glm::vec3(x < 8 ? .05f : 1.f);
    light.second = glm::vec3(.125f);
  }
  set.count = lights.size();
  set.area = set.count*.015625;
  auto base = PackSurfacePages(set,SurfaceLayout::Continuous);
  REQUIRE(base);
  CHECK(base->detailPages == 0);
  set.adaptive = true;
  auto fine = PackSurfacePages(set,SurfaceLayout::Continuous);
  REQUIRE(fine);
  REQUIRE(ValidSurfaceVolume(*fine));
  CHECK(fine->detailPages > 0);
  CHECK(fine->pageCount == base->pageCount+fine->detailPages);
  CHECK(fine->cell == base->cell);
  CHECK(fine->texels.size() <= 120u*120*128*4);
  auto read = [&](const SkyVolume& v, float x) {
    SurfelLight l;
    REQUIRE(ReadSurfacePage(v,{x,0,1},up,0,l));
    CHECK(std::abs(l.second.x-.125f) < .01f);
    return l.first.x;
  };
  CHECK(read(*fine,1.f) > read(*base,1.f));
  for (float x : {.5f,1.5f,2.5f}) {
    CHECK(std::abs(read(*fine,x-.00001f)-read(*fine,x+.00001f)) < .001f);
    CHECK(std::abs(read(*fine,x)-read(*base,x)) < .001f);
  }
  for (auto& l : lights) l.first = glm::vec3(.3f);
  auto flat = PackSurfacePages(set,SurfaceLayout::Continuous);
  REQUIRE(flat);
  CHECK(flat->detailPages == 0);
  std::atomic<bool> cancel{true};
  CHECK_FALSE(PackSurfacePages(set,SurfaceLayout::Continuous,&cancel));
}

TEST_CASE("Adaptive quotas favor contrast, fit the hard cap and freeze for refinement")
{
  Scene scene;
  ChunkMap chunks;
  AddPanel(scene,chunks,SurfelSource::Carver,1,0,0,4,true);
  AddPanel(scene,chunks,SurfelSource::Carver,2,6,0,4,true);
  WorldLighting world(scene,chunks);
  for (float spacing : {.25f,.01f}) {
    auto uniform = world.GenerateSurfels(spacing);
    REQUIRE(uniform);
    SurfelSet pilot = *uniform;
    for (const auto& b : pilot.batches) pilot.lighting.emplace_back(b->samples.size());
    for (size_t i=0; i<pilot.lighting[0].size()/2; ++i)
      pilot.lighting[0][i].first = glm::vec3(1);
    auto planned = world.GenerateSurfels(spacing,&pilot,nullptr,true);
    REQUIRE(planned);
    REQUIRE(planned->densityPlanned);
    CHECK(planned->count <= SurfelSet::limit);
    CHECK(planned->batches[0]->samples.size() > planned->batches[1]->samples.size());
    auto locked = *planned;
    for (const auto& b : locked.batches) locked.lighting.emplace_back(b->samples.size());
    auto frozen = world.GenerateSurfels(spacing,&locked,nullptr,true);
    CHECK(frozen->batches == planned->batches);
  }
}

TEST_CASE("Continuous sparse matches Dense between samples and across brick faces, edges and corners")
{
  SurfelSet set;
  set.targetSpacing = 0.25f;
  auto batch = std::make_shared<SurfelBatch>();
  set.batches.push_back(batch);
  set.lighting.emplace_back();
  // Offset centers from brick planes. Sweep through a dominant-axis change.
  for (int i = 0; i <= 9; ++i) {
    const float t = float(i);
    const auto n = glm::normalize(glm::vec3(1.f,0.5f+t/8,-0.7f));
    batch->samples.push_back({glm::vec3(-1.9375f+t*0.25f),n,0.0625f});
    SurfelLight l;
    l.first = {0.2f+t/10,0.4f,0.1f};
    l.second = {0.1f,0.3f,0.5f-t/25};
    l.accessibility = 0.2f+t/16;
    set.lighting[0].push_back(l);
  }
  set.count = batch->samples.size();
  set.area = set.count*0.0625;
  auto dense = ReconstructSurfels(set);
  auto sparse = PackSurfacePages(set,SurfaceLayout::Continuous);
  REQUIRE(dense);
  REQUIRE(sparse);
  REQUIRE(dense->cell == sparse->cell);
  REQUIRE(glm::all(glm::equal(dense->origin,sparse->origin)));
  auto sample = [&](glm::vec3 p) {
    const auto n = glm::normalize(glm::vec3(1,1+p.x+1,-0.7f));
    SurfelLight l;
    REQUIRE(ReadSurfacePage(*sparse,p,n,0,l));
    const auto ref = DenseReference(*dense,p,n);
    CHECK(glm::distance(l.first,ref.first)<0.0001f);
    CHECK(glm::distance(l.second,ref.second)<0.0001f);
    CHECK(std::abs(l.accessibility-ref.accessibility)<0.0001f);
    return l;
  };
  for (int i = 0; i < 72; ++i) sample(glm::vec3(-1.9375f+i/32.f));
  for (int plane : {4,8}) {
    const auto corner = sparse->origin+glm::vec3(plane*sparse->cell);
    for (int mask = 1; mask < 8; ++mask) {
      const glm::vec3 dir(mask&1,(mask>>1)&1,mask>>2);
      const auto p = corner+(1.f-dir)*0.04f;
      const auto a = sample(p-dir*0.00001f);
      const auto b = sample(p+dir*0.00001f);
      CHECK(glm::distance(a.first,b.first)<0.001f);
      CHECK(glm::distance(a.second,b.second)<0.001f);
      CHECK(std::abs(a.accessibility-b.accessibility)<0.001f);
    }
  }
}

TEST_CASE("Curved Carver chamber with a cut wall and prop retains surfel coverage in all paged layouts")
{
  Layout layout;
  Chamber chamber;
  chamber.id = layout.NewId();
  chamber.radius = 4;
  chamber.height = 5;
  chamber.shell.mode = RockMode::Buried;
  layout.chambers.push_back(chamber);
  CaveMesher mesher;
  mesher.Update(layout);
  REQUIRE_FALSE(mesher.Chunks().empty());
  Scene scene;
  scene.objects = {Box(1,BrushType::Additive,{0,2,0},{5,4,0.2f}),
                   Box(2,BrushType::Subtractive,{0,1,0},{2,3,1}),
                   Box(3,BrushType::Standalone,{-1,1,2},{1,1,1})};
  SurfelLighting env;
  Light lamp;
  lamp.position = {0,2,2};
  env.lights.push_back(lamp);
  auto set = WorldLighting(scene,mesher.Chunks()).SolveSurfels(0.2f,env);
  REQUIRE(set);
  env.adaptive = true;
  auto adaptiveSolve = [&](const SurfelSet* prior) {
    return WorldLighting(scene,mesher.Chunks()).SolveSurfels(.2f,env,prior,nullptr,SurfaceLayout::Continuous,prior != nullptr);
  };
  auto pilot = adaptiveSolve(nullptr);
  REQUIRE(pilot);
  auto planned = adaptiveSolve(pilot.get());
  REQUIRE(planned);
  REQUIRE(planned->densityPlanned);
  REQUIRE(planned->preview);
  CHECK(planned->preview->detailPages > 0);
  CHECK(planned->preview->pageCount <= 4000);
  CHECK(planned->count <= SurfelSet::limit);
  CHECK(planned->transportBytes <= (8u<<20));
  CHECK(planned->count <= pilot->count+pilot->count/2);
  auto refined = adaptiveSolve(planned.get());
  REQUIRE(refined);
  CHECK(refined->batches == planned->batches);
  CHECK(refined->completedPasses == planned->completedPasses+1);
  auto plain = *refined;
  plain.adaptive = false;
  auto reference = PackSurfacePages(plain,SurfaceLayout::Continuous);
  REQUIRE(reference);
  double coarseError = 0, fineError = 0;
  for (size_t b=0; b<refined->batches.size(); ++b) {
    const auto& batch = *refined->batches[b];
    for (size_t i=0; i<batch.samples.size(); ++i) {
      const auto& sample = batch.samples[i];
      SurfelLight base, fine;
      REQUIRE(ReadSurfacePage(*reference,sample.position,sample.normal,batch.owner.id,base));
      REQUIRE(ReadSurfacePage(*refined->preview,sample.position,sample.normal,batch.owner.id,fine));
      const auto& solved = refined->lighting[b][i];
      auto error = [&](const SurfelLight& l) {
        auto d = l.first+l.second-solved.first-solved.second;
        return glm::dot(d,d);
      };
      coarseError += error(base);
      fineError += error(fine);
    }
  }
  REQUIRE(coarseError > 0);
  std::printf("Detail versus same samples base RMS ratio %.4f\n",std::sqrt(fineError/coarseError));
  CHECK(fineError < coarseError);
  std::printf("Adaptive mixed scene: %zu surfels, %u detail / %u total pages, %.4f m base, %zu bytes\n",
      refined->count,refined->preview->detailPages,refined->preview->pageCount,refined->preview->cell,refined->preview->texels.size());
  for (int interior : {4,6,8}) {
    const auto fit = MeasureBricks(*set,interior);
    REQUIRE(fit.pages > 0);
    CHECK(fit.pages <= fit.capacity);
    CHECK(fit.cell >= set->targetSpacing);
    std::printf("Brick fit %d: %u/%u at %.4f m\n",interior,fit.pages,fit.capacity,fit.cell);
  }
  for (auto layoutMode : {SurfaceLayout::SparseBricks,SurfaceLayout::VirtualLightmaps,SurfaceLayout::Continuous}) {
    const auto v = PackSurfacePages(*set,layoutMode);
    REQUIRE(v);
    REQUIRE(ValidSurfaceVolume(*v));
    double error = 0, energy = 0;
    size_t hits = 0;
    for (size_t b = 0; b < set->batches.size(); ++b) {
      const auto& batch = *set->batches[b];
      for (size_t i = 0; i < batch.samples.size(); ++i) {
        const auto& s = batch.samples[i];
        SurfelLight read;
        if (ReadSurfacePage(*v,s.position,s.normal,batch.owner.id,read)) ++hits;
        const auto& l = set->lighting[b][i];
        const auto expected = l.first + l.second;
        const auto delta = expected - read.first - read.second;
        energy += glm::dot(expected,expected);
        error += glm::dot(delta,delta);
      }
    }
    REQUIRE(energy > 0);
    std::printf("Chamber %s: %u pages, %zu bytes, %.3f m, %zu/%zu hits, relative RMS %.4f\n",
        layoutMode == SurfaceLayout::SparseBricks ? "bricks" : (layoutMode == SurfaceLayout::Continuous ? "continuous" : "lightmaps"),v->pageCount,
        v->texels.size(),v->cell,hits,set->count,std::sqrt(error/energy));
    CHECK(hits == set->count);
    CHECK(error < energy*0.25);
  }
}
TEST_CASE("Emission strength scales mapped and plain light without changing projection or tint") {
  MaterialLibrary library;
  SurfaceMaterial parent;
  parent.name="Glow"; parent.assetId="11";
  parent.emission.rgb={.25f,.5f,1.f};
  parent.emissionStrength=4.f;
  auto old=json(parent);
  old.erase("emissionStrength");
  CHECK(old.get<SurfaceMaterial>().emissionStrength==1.f);

  auto child=parent;
  child.name="Lamp"; child.assetId="22"; child.parentId="11";
  child.emissionStrength=0.f;
  library.entries={parent,child};
  library=json(library).get<MaterialLibrary>();
  TexturePages pages;
  auto resolve=[&] { return library.Resolve("Lamp",{},Projection::XY,3,glm::mat4(1),pages); };
  CHECK(resolve().params.emission==glm::vec4(1,2,4,3));
  CHECK(resolve().Evaluate(pages,{},glm::vec3(0,1,0)).emission==glm::vec3(1,2,4));

  library.entries[1].SetOverride("emissionStrength",true);
  CHECK(resolve().params.emission==glm::vec4(0,0,0,3));
  pages.names={"s:glow.png"};
  pages.pixels.assign(4*TexturePages::side*TexturePages::side,128);
  library.entries[0].emissionMap="glow.png";
  library.entries[1].emissionStrength=8.f;
  auto mapped=resolve().Evaluate(pages,{},glm::vec3(0,1,0));
  CHECK(mapped.emission.z==doctest::Approx(8.f*.21586f)); // sRGB 128
  CHECK(library.entries[0].emission.rgb==parent.emission.rgb);
  library.entries[1].emissionStrength=-1.f;
  CHECK(resolve().params.emission==glm::vec4(0,0,0,3));
}

TEST_CASE("Material parent IDs survive rename and preserve independent field overrides") {
  MaterialLibrary library;
  SurfaceMaterial a;
  a.name="Stone"; a.assetId="11"; a.baseColor.rgb={.25f,.5f,.75f};
  auto b=a; b.assetId="22"; b.parentId="11"; b.name="Damp";
  b.roughness=.15f; b.SetOverride("roughness",true);
  auto c=b; c.assetId="33"; c.parentId="22"; c.name="Gloss";
  c.overrides.clear(); c.opacity=.4f; c.SetOverride("opacity",true);
  library.entries={c,b,a};
  library=json(library).get<MaterialLibrary>();
  library.entries[2].name="Limestone";
  library.entries[2].baseColor.rgb.x=.7f;
  auto pages=library.Pages();
  auto response=library.Resolve("asset://33",{},Projection::XY,0,glm::mat4(1),*pages);
  CHECK(response.params.pbr.x==.15f);
  CHECK(response.params.tint.w==.4f);
  CHECK(response.Evaluate(*pages,{},glm::vec3(0,1,0)).diffuse.x==doctest::Approx(.7f));
  library.entries[1].SetOverride("roughness",false);
  CHECK(library.Effective(library.entries[0]).roughness==a.roughness);
  CHECK(library.entries[2].opacity==1);
  std::string issue;
  library.entries[2].parentId="33";
  library.Effective(library.entries[0],&issue);
  CHECK_FALSE(issue.empty());
  library.entries[2].parentId="404";
  library.Effective(library.entries[0],&issue);
  CHECK_FALSE(issue.empty());
  library.entries[2].parentId.clear();
  library.entries[0].normalMap="absent.png";
  CHECK(library.Pages()->errors.empty());
  library.entries[0].SetOverride("normalMap",true);
  CHECK_FALSE(library.Pages()->errors.empty());
}

TEST_CASE("Project material instances load ancestors and reject cycles atomically") {
  // Isolated project only. Never write a test fixture into the user's catalog.
  if (!std::filesystem::exists(ProjectRoot()/"phase20-fixture.txt")) return;
  std::string message;
  SurfaceMaterial wet;
  wet.name="Polished rock";
  wet.roughness=.08f;
  REQUIRE(SaveSurface(wet,message));
  auto id=wet.assetId;
  SurfaceMaterial instance;
  instance.name="Glazed";
  instance.parentId=id;
  instance.metallic=.6f;
  instance.SetOverride("metallic",true);
  REQUIRE(SaveSurface(instance,message));
  MaterialLibrary fresh;
  REQUIRE(UseSurface(fresh,instance.assetId,message));
  REQUIRE(fresh.entries.size()==2);
  auto surface=fresh.Effective(fresh.entries.back());
  CHECK(surface.roughness==.08f);
  CHECK(surface.metallic==.6f);
  wet.parentId=instance.assetId;
  CHECK_FALSE(SaveSurface(wet,message));
  CHECK(ReadSurface(id).parentId.empty());

  REQUIRE(std::filesystem::remove(ProjectRoot()/"assets"/"catalog"/(id+".surface")));
  MaterialLibrary untouched;
  CHECK_FALSE(UseSurface(untouched,instance.assetId,message));
  CHECK(untouched.entries.empty());
}

TEST_CASE("Color grade and independent reflection probes survive scene serialization") {
  Scene s;
  s.render.grade.strength=.22f;
  s.render.grade.contrast=1.2f;
  s.render.specularAA={false,.3f,.45f};
  s.render.screenReflections=true;
  s.render.autoReflections=false;
  ReflectionProbe probe;
  probe.id=s.NewId();
  probe.transform.position={1,2,3};
  probe.transform.rotationDeg={0,40,0};
  s.render.reflectionProbes.push_back(probe);
  auto copy=json(s).get<Scene>();
  CHECK(copy.render.grade.strength==.22f);
  CHECK(copy.render.grade.contrast==1.2f);
  CHECK_FALSE(copy.render.specularAA.enabled);
  CHECK(copy.render.specularAA.variance==.3f);
  CHECK(copy.render.specularAA.threshold==.45f);
  CHECK(copy.render.screenReflections);
  CHECK_FALSE(copy.render.autoReflections);
  REQUIRE(copy.render.reflectionProbes.size()==1);
  CHECK(copy.render.reflectionProbes[0].transform.rotationDeg.y==40);
  CHECK(copy.render.reflectionProbes[0].id==probe.id);
  auto legacy=json(s);
  for(auto key:{"reflectionProbes","grade","specularAA","autoReflections","screenReflections"}) legacy["render"].erase(key);
  auto old=legacy.get<Scene>();
  CHECK(old.render.autoReflections);
  CHECK_FALSE(old.render.screenReflections);
  CHECK(old.render.grade.contrast==1.f);
  CHECK(old.render.specularAA.enabled);
  CHECK(old.render.specularAA.variance==.15f);
  CHECK(old.render.specularAA.threshold==.2f);
}

TEST_CASE("Baked reflection fields retain manual priority, geometry distances and HDR sky") {
  Scene scene;
  ChunkMap chunks;
  AddPanel(scene,chunks,SurfelSource::Carver,1,0,0,4,true);
  AddPanel(scene,chunks,SurfelSource::CSG,2,-1,2,2,false);
  AddPanel(scene,chunks,SurfelSource::Standalone,3,1,2,2,false);
  SurfelLighting env;
  env.skyTop=env.skyHorizon=glm::vec3(3);
  ReflectionProbe probe;
  probe.transform.position={0,1,0};
  env.captures.push_back(probe);
  auto independent=env;
  independent.standalone=true;
  auto solo=WorldLighting(scene,chunks).SolveSurfels(.35f,independent);
  REQUIRE(solo);
  REQUIRE(solo->reflections);
  CHECK(solo->reflections->Valid());
  CHECK(solo->reflections->count==1);
  CHECK(solo->reflections->carverHits[0]>0);
  CHECK_FALSE(solo->preview);
  CHECK_FALSE(solo->transport);
  auto data=WorldLighting(scene,chunks).SolveSurfels(.35f,env);
  REQUIRE(data);
  REQUIRE(data->reflections);
  const auto& field=*data->reflections;
  REQUIRE(field.Valid());
  REQUIRE(field.count==1);
  CHECK(field.carverHits[0]>0);
  CHECK(field.data[0]==glm::vec4(0,1,0,1));
  auto texel=[&](unsigned face,unsigned x,unsigned y) {
    return field.data[ReflectionField::header+face*ReflectionField::faceSize+y*32+x];
  };
  CHECK(texel(0,16,16).x==doctest::Approx(3.f));
  CHECK(texel(3,16,16).w==doctest::Approx(1.f).epsilon(.01));
  CHECK(texel(2,16,8).w<1.3f);
  CHECK(texel(2,16,24).w<1.3f);
  CHECK(field.data.back().w>0);
  const auto* cube=field.data.data()+ReflectionField::header;
  CHECK(cube[REFLECTION_MEAN_INDEX].w==doctest::Approx(cave::carver::probe::MeanLuminance(cube)));
  env.capturesOnly=true;
  env.captures[0].transform.rotationDeg.y=45;
  probe.transform.position.x=1;
  env.captures.push_back(probe);
  auto moved=WorldLighting(scene,chunks).SolveSurfels(.35f,env,data.get());
  REQUIRE(moved);
  REQUIRE(moved->reflections);
  CHECK(moved->reflections->count==2);
  CHECK(moved->preview==data->preview);
  CHECK(moved->transport==data->transport);
  env.forceCaptures=true;
  auto all=WorldLighting(scene,chunks).SolveSurfels(.35f,env,moved.get());
  REQUIRE(all);
  REQUIRE(all->reflections);
  CHECK(all->reflections->count==2);
  CHECK(all->reflections->reused==0);
  CHECK(all->preview==moved->preview);
  CHECK(all->transport==moved->transport);
  env.forceCaptures=false;
  CHECK(moved->reflections->data[1]!=field.data[1]);
  CHECK(std::equal(field.data.begin()+ReflectionField::header,field.data.end(),
                   moved->reflections->data.begin()+ReflectionField::header));
  env.captures.resize(1);
  env.capturesOnly=false;
  env.automatic=true;
  env.captures[0].enabled=false;
  auto automatic=WorldLighting(scene,chunks).SolveSurfels(.35f,env);
  REQUIRE(automatic->reflections);
  CHECK(automatic->reflections->Valid());
  CHECK(automatic->reflections->data[0].w<=0);
  CHECK(automatic->reflections->count<=ReflectionField::limit);
  std::atomic<bool> cancel=true;
  CHECK_FALSE(WorldLighting(scene,chunks).SolveSurfels(.35f,env,nullptr,&cancel));
}

TEST_CASE("Static GI reflection captures include the final bounce exactly once") {
  Scene scene;
  ChunkMap chunks;
  auto& m=scene.materials.entries.emplace_back();
  m.baseColor.rgb=glm::vec3(.5f);
  m.emission.rgb={0,.125f,0};
  scene.objects={Box(1,BrushType::Standalone,{0,-1.1f,0},{6,.2f,6}),
                 Box(2,BrushType::Standalone,{-2,1,0},{.2f,4,6})};
  for(auto& o:scene.objects) o.material=m.name;
  SurfelLighting env;
  env.sunlight={1,0,0};
  env.skyTop=env.skyHorizon={.25f,0,0};
  env.captures.emplace_back().transform.position={0,0,0};
  WorldLighting world(scene,chunks);
  auto center=[](const SurfelSet& set,unsigned face) {
    constexpr auto side=ReflectionField::side;
    return set.reflections->data[ReflectionField::header+face*ReflectionField::faceSize+side/2*(side+1)];
  };
  auto fresh=world.SolveStaticLighting(env);
  REQUIRE(fresh);
  REQUIRE(fresh->preview);
  REQUIRE(fresh->reflections);
  REQUIRE(fresh->reflections->Valid());
  // The emissive side wall bounces green onto the floor in the first bake.
  CHECK(center(*fresh,3).g>.125f);
  CHECK(center(*fresh,3).w==doctest::Approx(1.f).epsilon(.01));

  // Change only the +Y GI lobe seen by the floor. Use one accepted probe
  // at half a cell above the receiver. A rejected one may never leak.
  env.capturesOnly=true;
  for(bool compact:{false,true}) {
    CAPTURE(compact);
    auto grid=std::make_shared<SkyVolume>();
    grid->layout=SurfaceLayout::StaticProbes;
    grid->cell=1;
    grid->origin={0,-.5f,0};
    grid->occupiedCells=1;
    grid->dims=compact?glm::ivec3(256,256,1):glm::ivec3(8,8,2);
    grid->texels.resize(4*grid->dims.x*grid->dims.y*grid->dims.z);
    if(compact) {
      grid->probeGrid=glm::ivec3(2);
      grid->texels[0]=1;
      grid->texels[2]=255;
    }
    auto pixel=[&](int i) {return grid->texels.data()+4*(compact?8+i:i%4+8*(i/4));};
    for(int i=0;i<6;++i) pixel(i)[3]=255;
    for(int i=6;i<(compact?22:15);++i) std::fill_n(pixel(i),4,255);
    if(!compact) pixel(14)[3]=0;
    REQUIRE(ValidSurfaceVolume(*grid));
    auto refresh=[&](float gain) {
      SurfelSet input=*fresh;
      input.preview=grid;
      env.reflectionGIIntensity=gain;
      auto result=world.SolveStaticLighting(env,&input);
      REQUIRE(result);
      REQUIRE(result->preview==grid);
      REQUIRE(result->reflections);
      REQUIRE(result->reflections->Valid());
      CHECK(center(*result,2)==glm::vec4(.25f,0,0,60000));
      auto hit=center(*result,3);
      CHECK(hit.r==doctest::Approx(.625f));
      return hit;
    };
    const float bounce=(std::exp2(16.f*128/255)-1)/256;
    pixel(2)[1]=128;
    const auto green=refresh(1);
    CHECK(green.g==doctest::Approx(.125f+.5f*bounce));
    CHECK(green.b==0);
    pixel(2)[1]=0;
    pixel(2)[2]=128;
    const auto blue=refresh(2);
    CHECK(blue.g==doctest::Approx(.125f));
    CHECK(blue.b==doctest::Approx(bounce));
    CHECK(refresh(0).b==0);
    // -Y clearance is now shorter than the distance to the receiver.
    pixel(2)[3]=pixel(3)[3]=1;
    CHECK(refresh(1).b==0);
  }
}

TEST_CASE("Reflection refresh follows static GI gain and ignores unrelated preview changes") {
  ProbeUpdates updates;
  RenderSettings settings;
  REQUIRE(updates.Observe(settings,1,true));
  updates.Begin();
  settings.indirectIntensity=2;
  REQUIRE(updates.Observe(settings,2,true));
  CHECK_FALSE(updates.Publish());
  updates.Begin();
  CHECK(updates.Publish());
  CHECK_FALSE(updates.Observe(settings,3,true));
  updates.Observe(settings,4,false);
  settings.indirectIntensity=3;
  CHECK_FALSE(updates.Observe(settings,5,false));
}

TEST_CASE("35W sparse Carver chunks get repeatable spherical captures beyond twelve") {
  Scene scene;
  ChunkMap chunks;
  for(int i=0;i<14;++i) AddPanel(scene,chunks,SurfelSource::Carver,1+i,12.f*i,0,4,true);
  AddPanel(scene,chunks,SurfelSource::Carver,15,0,22,4,false);
  SurfelLighting env;
  env.automatic=true;
  env.standalone=true;
  WorldLighting world(scene,chunks);
  auto set=world.SolveSurfels(.5f,env);
  REQUIRE(set);
  REQUIRE(set->reflections);
  const auto& f=*set->reflections;
  REQUIRE(f.Valid());
  CHECK(f.rockChunks==15);
  CHECK(f.coveredChunks==f.rockChunks);
  CHECK(f.gridPlaced>12);
  REQUIRE(f.count>12);
  CHECK(f.UploadBytes()<=16*1024*1024);
  ReflectionGrid grid;
  REQUIRE(grid.Build(f));
  for(unsigned i=0;i<f.count;++i) {
    const auto origin=f.data[4*i];
    CHECK(origin.w<0);
    const float radius=1.f/glm::length(glm::vec3(f.data[4*i+1]));
    for(auto direction:{glm::vec3(0),up,-up,glm::vec3(1,0,0),glm::vec3(-1,0,0)}) {
      const unsigned cell=grid.Cell(glm::vec3(origin)+direction*(radius*.99f));
      REQUIRE(cell<grid.masks.size());
      CHECK((grid.masks[cell][i/32]&(1u<<(i%32)))!=0);
    }
  }
  env.capturesOnly=true;
  auto again=world.SolveSurfels(.5f,env,set.get());
  REQUIRE(again);
  REQUIRE(again->reflections);
  REQUIRE(again->reflections->count==f.count);
  for(unsigned i=0;i<f.count;++i) CHECK(again->reflections->data[4*i]==f.data[4*i]);
}

TEST_CASE("35S probes separate disconnected floors and fit supported air") {
  Scene scene;
  ChunkMap chunks;
  AddPanel(scene,chunks,SurfelSource::Carver,1,-3,0,5,true);
  AddPanel(scene,chunks,SurfelSource::Carver,2,3,0,5,true);
  scene.objects.push_back(Box(3,BrushType::Standalone,{0,2,0},{.2f,12.f,20.f}));
  SurfelLighting input;
  input.automatic=true;
  input.standalone=true;
  auto set=WorldLighting(scene,chunks).SolveSurfels(.3f,input);
  REQUIRE(set);
  REQUIRE(set->reflections);
  const auto& f=*set->reflections;
  REQUIRE(f.Valid());
  CHECK(f.demand<=192);
  CHECK(f.demand==f.candidates+f.rejected);
  CHECK(f.regions>=2);
  unsigned left=0,right=0,covered=0;
  for(unsigned i=0;i<f.count;++i) {
    const auto* rows=f.data.data()+4*i;
    const glm::vec3 p(rows[0]),center(rows[1].w,rows[2].w,rows[3].w);
    const auto& info=f.placement[i];
    CHECK(info.added>0);
    CHECK(info.glossy<=info.added);
    CHECK(info.type!=ReflectionField::Space::Placed);
    covered+=info.added;
    for(int j=1;j<=3;++j)
      CHECK(std::abs(glm::dot(p-center,glm::vec3(rows[j])))<1.f);
    if(p.x<0) left=info.region;
    if(p.x>0) right=info.region;
  }
  CHECK(left);
  CHECK(right);
  CHECK(left!=right);
  CHECK(covered==f.covered);
  CHECK(covered<=f.demand);
}

TEST_CASE("Passage captures follow curved air, respect manual coverage and reject blocked routes") {
  Layout layout;
  Passage tunnel;
  tunnel.id=layout.NewId();
  tunnel.points={{{-9,0,-8},4,3},{{0,0,1},4,3},{{9,0,-5},4,3}};
  layout.passages.push_back(tunnel);
  CaveMesher mesher;
  mesher.Update(layout);
  REQUIRE(mesher.Error().empty());
  REQUIRE(mesher.LastSdf());
  const auto sites=mesher.LastSdf()->PassageSites();
  REQUIRE(sites.size()>2);
  CHECK(sites.size()<=CaveSdf::PassageSite::limit);
  Scene scene;
  WorldLighting world(scene,mesher.Chunks());
  world.CapturePassages(mesher.LastSdf().get());
  SurfelLighting input;
  input.automatic=true;
  input.standalone=true;
  auto first=world.SolveSurfels(.75f,input);
  REQUIRE(first);
  REQUIRE(first->reflections);
  const auto& f=*first->reflections;
  REQUIRE(f.Valid());
  CHECK(f.demand<=192);
  CHECK(f.demand==f.candidates+f.rejected);
  CHECK(f.passageAttempted==sites.size());
  CHECK(f.passageCovered>0);
  CHECK(f.passageCovered<=f.passageValid);
  CHECK(f.passageValid<=f.passageAttempted);
  CHECK(f.placement[0].type==ReflectionField::Space::Passage);
  CHECK(f.carverHits[0]>0);
  const glm::vec3 p(f.data[0]);
  bool aligned=false;
  for(const auto& site:sites) if(site.p==p) {
    const auto forward=RotationMatrix({0,site.yaw,0})[2];
    aligned=glm::dot(forward,glm::normalize(glm::vec3(f.data[3])))>.999f;
  }
  CHECK(aligned);
  input.capturesOnly=true;
  auto same=world.SolveSurfels(.75f,input,first.get());
  REQUIRE(same);
  REQUIRE(same->reflections);
  CHECK(same->reflections->data==f.data);
  CHECK(same->reflections->reused==f.count);
  auto& manual=input.captures.emplace_back();
  manual.id=7;
  manual.transform.position=p;
  manual.transform.scale=glm::vec3(80);
  auto changed=world.SolveSurfels(.75f,input,same.get());
  REQUIRE(changed);
  REQUIRE(changed->reflections);
  CHECK(changed->reflections->probeId[0]==manual.id);
  for(unsigned k=1;k<changed->reflections->count;++k)
    CHECK(glm::distance(p,glm::vec3(changed->reflections->data[4*k]))>=2.f);

  // Hints never force a capture through a solid. If all sites fail,
  // the ordinary surface distribution and its budget must be identical.
  Scene blocked;
  ChunkMap chunks;
  AddPanel(blocked,chunks,SurfelSource::Carver,1,24,0,5,true);
  blocked.objects.push_back(Box(2,BrushType::Standalone,{0,1,0},{25,5,22}));
  input.captures.clear();
  input.capturesOnly=false;
  WorldLighting full(blocked,chunks);
  const auto original=full.SolveSurfels(.75f,input);
  REQUIRE(original);
  REQUIRE(original->reflections);
  full.CapturePassages(mesher.LastSdf().get());
  const auto result=full.SolveSurfels(.75f,input);
  REQUIRE(result);
  REQUIRE(result->reflections);
  CHECK(original->reflections->passageAttempted==0);
  CHECK(result->reflections->passageAttempted==sites.size());
  CHECK(result->reflections->passageValid==0);
  CHECK(result->reflections->passageCovered==0);
  CHECK(result->reflections->demand==original->reflections->demand);
  CHECK(result->reflections->data==original->reflections->data);
}

TEST_CASE("Passage priority leaves free probes for high demand surfaces") {
  Layout layout;
  Scene scene;
  ChunkMap chunks;
  // Four independent routes with equal length and support, far enough
  // apart that a single box cannot cover two. The broad floor has by far
  // the greatest surface demand but no authored route.
  for(int i=0;i<4;++i) {
    const float x=10.f+22.f*i;
    Passage route;
    route.id=layout.NewId();
    route.points={{{x-2,0,0},3,3},{{x+2,0,0},3,3}};
    layout.passages.push_back(route);
    AddPanel(scene,chunks,SurfelSource::Carver,10+i,x,0,2,true);
  }
  AddPanel(scene,chunks,SurfelSource::Carver,1,-20,0,16,true);
  CaveSdf sdf(layout);
  WorldLighting world(scene,chunks);
  world.CapturePassages(&sdf);
  SurfelLighting input;
  input.automatic=true;
  input.standalone=true;
  constexpr unsigned manual=ReflectionField::limit-3;
  for(unsigned i=0;i<manual;++i) {
    auto& probe=input.captures.emplace_back();
    probe.id=i+1;
    probe.transform.position={float(i),5,30};
    probe.transform.scale=glm::vec3(1);
  }
  const auto result=world.SolveSurfels(.6f,input);
  REQUIRE(result);
  REQUIRE(result->reflections);
  const auto& f=*result->reflections;
  REQUIRE(f.count==ReflectionField::limit);
  CHECK(f.passageAttempted==4);
  CHECK(f.passageValid==4);
  CHECK(f.passageCovered==2);
  CHECK(f.placement[manual].type==ReflectionField::Space::Passage);
  CHECK(f.placement[manual+1].type==ReflectionField::Space::Passage);
  CHECK(f.data[4*(manual+2)].x<0);
}

TEST_CASE("Baked reflection moves an enclosed origin without moving its influence box") {
  Scene scene;
  ChunkMap chunks;
  auto sphere=Box(1,BrushType::Standalone,{0,0,0},{1,1,1});
  sphere.shape=PrimitiveShape::Sphere;
  scene.objects.push_back(sphere);
  SurfelLighting env;
  ReflectionProbe probe;
  probe.transform.position={.16f,-.14f,-.31f};
  env.captures.push_back(probe);
  auto data=WorldLighting(scene,chunks).SolveSurfels(.2f,env);
  REQUIRE(data);
  REQUIRE(data->reflections);
  auto& field=*data->reflections;
  CHECK(field.relocated==1);
  REQUIRE(field.excludedOwner[0]==1);
  for(unsigned face=0;face<6;++face)
    CHECK(field.data[ReflectionField::header+face*ReflectionField::faceSize].w==60000.f);
  CHECK(glm::length(glm::vec3(field.data[0]))>.5f);
  for(int k=0;k<3;++k) CHECK(field.data[1+k].w==probe.transform.position[k]);
}

TEST_CASE("Viewport diagnostics persist a single selection and Lit clears it") {
  CHECK(DiagnosticFor(ViewMode::Lit)==nullptr);
  CHECK(DiagnosticFor(ViewMode::ReflectionEnvironment)->reflection==4);
  CHECK(DiagnosticFor(ViewMode::CapturedFaces)->reflection==5);
  REQUIRE(DiagnosticFor(ViewMode::ReflectionPlacement));
  CHECK(std::string_view(DiagnosticFor(ViewMode::ReflectionPlacement)->category)=="Reflections");
  CHECK(DiagnosticFor(ViewMode::FogDepth)->fog==6);
  CHECK(DiagnosticFor(ViewMode::LightSamples)->light==4);
  CHECK(DiagnosticFor(ViewMode::HeightFieldShadows)->light==10);
  CHECK(DiagnosticFor(ViewMode::ClusterLod)->geometry);
  const auto* adaptive=DiagnosticFor(ViewMode::AdaptiveDisplacement);
  REQUIRE(adaptive);
  CHECK(adaptive->geometry);
  CHECK(std::string_view(adaptive->category)=="Geometry");
  CHECK(adaptive->mode!=ViewMode::ClusterLod);
  CHECK(DiagnosticFor(ViewMode::BakeReconstruction)->bake);
  CHECK(DiagnosticFor(ViewMode::BakePrecision)->bake);
  CHECK(DiagnosticFor(ViewMode::BakeLoss)->bake);
  CHECK(std::string_view(DiagnosticFor(ViewMode::BakeReconstruction)->category)=="Indirect Lighting");
  for(const auto& d:diagnosticViews) {
    ViewportSettings settings;
    settings.mode=d.mode;
    auto saved=json(settings).dump();
    auto loaded=json::parse(saved).get<ViewportSettings>();
    REQUIRE(loaded.mode==d.mode);
    CHECK(DiagnosticFor(loaded.mode)==&d);
    CHECK((int(d.reflection!=0)+int(d.light!=0)+int(d.fog!=0)+int(d.geometry)+int(d.bake))==1);
  }
}

// Approach each of the twelve edges from both faces. The endpoints
// also approach each of the eight corners from all three directions.
static float CheckCubeEdges(const glm::vec4* cube,float roughness)
{
  float worst=0;
  for(int axis=0;axis<3;++axis) for(int a:{-1,1}) for(int b:{-1,1})
    for(int i=-32;i<=32;++i) {
      glm::vec3 d(0);
      d[axis]=float(a);
      d[(axis+1)%3]=float(b);
      d[(axis+2)%3]=i/32.f;
      auto x=d,y=d;
      x[axis]*=1.000001f;
      y[(axis+1)%3]*=1.000001f;
      auto left=probe::Sample(cube,x,roughness*5);
      auto right=probe::Sample(cube,y,roughness*5);
      float error=glm::length(left-right)/std::max(1.f,std::max(glm::length(left),glm::length(right)));
      REQUIRE(std::isfinite(error));
      worst=std::max(error,worst);
    }
  CHECK(worst<.00025f);
  return worst;
}

TEST_CASE("Automatic probes respect solid receivers and the local indirect field in a dark bend") {
  using namespace cave::probe_weight;
  CHECK(ProbeFacing(-1.f)==0);
  CHECK(ProbeFacing(0.f)==0);
  CHECK(ProbeFacing(.325f)==doctest::Approx(.5));
  CHECK(ProbeFacing(1.f)==1);
  CHECK(ProbeSupport(.25f)==0);
  CHECK(ProbeSupport(.7f)==doctest::Approx(.5));
  CHECK(ProbeSupport(1.f)==1);
  // A distant room is much brighter than the passage. Keep its directional
  // response on rough surfaces but match the local light at either LOD.
  for(float room:{.1f,.3f,1.f}) {
    constexpr float bend=.001f;
    CHECK(room*ProbeEnergy(room,bend,.75f,1.f)==doctest::Approx(bend).epsilon(.0001));
    CHECK(ProbeEnergy(room,0,.75f,1.f)==0);
    CHECK(ProbeEnergy(room,bend,0,1.f)==1);
    CHECK(ProbeEnergy(room,bend,.75f,0)==1);
    CHECK(ProbeEnergy(bend,room,.75f,1.f)==1);
  }
  CHECK(ProbeEnergy(0,0,.75f,1.f)==1);
}

TEST_CASE("Reflection mean integrates solid angle and ignores the depth and filtered mips") {
  std::vector<glm::vec4> cube(ReflectionField::stride,glm::vec4(0,0,0,60000));
  cube[REFLECTION_MEAN_INDEX]=glm::vec4(100);
  CHECK(probe::MeanLuminance(cube.data())==0);
  cube[0]=glm::vec4(1);
  const float corner=probe::MeanLuminance(cube.data());
  cube[0]=glm::vec4(0);
  cube[16*32+16]=glm::vec4(1);
  CHECK(corner>0);
  CHECK(probe::MeanLuminance(cube.data())>4*corner);
  std::fill_n(cube.begin(),1024,glm::vec4(6));
  CHECK(probe::MeanLuminance(cube.data())==doctest::Approx(1));
}

TEST_CASE("GGX preserves uniform HDR and depth and filters across cube faces") {
  std::vector<glm::vec4> cube(ReflectionField::stride,glm::vec4(4,2,1,17));
  auto original=cube;
  CHECK_FALSE(probe::Prefilter(cube.data(),[]{return true;}));
  CHECK(cube==original);
  REQUIRE(probe::Prefilter(cube.data(),[]{return false;}));
  for(const auto& c:cube) {
    CHECK(glm::length(glm::vec3(c)-glm::vec3(4,2,1))<.0001f);
    CHECK(c.w==17);
  }
  for(unsigned i=0;i<cube.size();++i)
    cube[i]=glm::vec4(i<ReflectionField::faceSize?1.f:0.f);
  REQUIRE(probe::Prefilter(cube.data(),[]{return false;}));
  CHECK(probe::Sample(cube.data(),{1,1,0},0).x==doctest::Approx(.5f));
  CHECK(probe::Sample(cube.data(),{1,1,1},0).x==doctest::Approx(1.f/3));
  CHECK(probe::Sample(cube.data(),{1,0,0},0).x==1.f);
  CHECK(probe::Sample(cube.data(),{0,1,0},5).x>0);
  for(int i=0;i<=10;++i) CheckCubeEdges(cube.data(),.1f*i);
}

TEST_CASE("Local reflection receiver scene") {
  const auto path=std::getenv("CARVER_REFLECTION_SCENE");
  if(!path) return;
  Scene scene;
  std::string error;
  REQUIRE_MESSAGE(LoadScene(path,scene,&error),error);
  WorldLighting world(scene,{});
  REQUIRE(world.TriangleCount()>0);
  SurfelLighting env;
  env.automatic=scene.render.autoReflections;
  env.captures=scene.render.reflectionProbes;
  const auto& render=scene.render;
  const auto& sun=render.sun;
  float el=glm::radians(sun.elevationDeg), az=glm::radians(sun.azimuthDeg);
  env.sunDirection={std::cos(el)*std::sin(az),std::sin(el),std::cos(el)*std::cos(az)};
  env.sunlight=sun.sunColor.rgb*sun.sunIntensity;
  env.skyTop=sun.skyTop.rgb*render.ambient;
  env.skyHorizon=sun.skyHorizon.rgb*render.ambient;
  env.ground=sun.ground.rgb*render.ambient;
  env.lights=scene.lights;
  env.capturePass=2;
  auto data=world.SolveSurfels(world.PreviewSpacing(render.surfelSpacing),env,nullptr,nullptr,SurfaceLayout::Continuous);
  REQUIRE(data);
  REQUIRE(data->reflections);
  const auto& field=*data->reflections;
  REQUIRE(field.Valid());
  for(unsigned i=0;i<field.count;++i) {
    auto p=field.data[4*i];
    const auto* cube=field.data.data()+ReflectionField::header+ReflectionField::stride*i;
    std::printf("Seam errors, roughness 0.0 to 1.0:");
    for(int r=0;r<=10;++r) std::printf(" %.2g",CheckCubeEdges(cube,r*.1f));
    std::printf("\n");
    int blocked=0,black=0,back=0;
    for(int face=0;face<6;++face) for(int y=0;y<32;++y) for(int x=0;x<32;++x) {
      auto c=field.data[ReflectionField::header+ReflectionField::stride*i+face*ReflectionField::faceSize+y*32+x];
      REQUIRE(std::isfinite(c.x+c.y+c.z+c.w));
      if(c.w>=60000) continue;
      ++blocked;
      if(c.x+c.y+c.z<.00001f) ++black;
      glm::vec3 d(0),n,color;
      d[face/2]=face%2?-1.f:1.f;
      d[(face/2+1)%3]=(2.f*x+1)/32-1;
      d[(face/2+2)%3]=(2.f*y+1)/32-1;
      float t=60000;
      bool inside=false;
      if(world.ClosestSurface(glm::vec3(p),glm::normalize(d),t,n,color,&inside) && inside) ++back;
    }
    std::printf("Capture %u at %.3f %.3f %.3f: %d/6144 hits, %d inside, %d black\n",i,p.x,p.y,p.z,blocked,back,black);
  }
}

TEST_CASE("Reflection preview survives intermediate GI passes and refreshes on completion") {
  Scene scene;
  ChunkMap chunks;
  AddPanel(scene,chunks,SurfelSource::Carver,1,0,0,4,true);
  SurfelLighting env;
  env.capturePass=4;
  env.automatic=true;
  std::shared_ptr<const SurfelSet> previous;
  for(unsigned pass=1;pass<=4;++pass) {
    auto next=WorldLighting(scene,chunks).SolveSurfels(.3f,env,previous.get(),nullptr,
                                                        SurfaceLayout::Continuous,pass>1);
    REQUIRE(next);
    REQUIRE(next->reflections);
    REQUIRE(next->completedPasses==pass);
    if(previous) CHECK((next->reflections==previous->reflections)==(pass<4));
    previous=next;
  }
}

TEST_CASE("Probe edits coalesce and stale completion cannot consume a new request") {
  ProbeUpdates updates;
  RenderSettings settings;
  REQUIRE(updates.Observe(settings,1));
  updates.Begin();
  settings.reflectionProbes.emplace_back().id=91;
  REQUIRE(updates.Observe(settings,10));
  CHECK_FALSE(updates.Publish());
  updates.Begin();
  settings.reflectionProbes.front().transform.position.z+=2;
  REQUIRE(updates.Observe(settings,20));
  CHECK_FALSE(updates.Publish());
  CHECK_FALSE(updates.Ready(139));
  CHECK(updates.Ready(140));
  updates.Begin();
  CHECK(updates.Publish());
  settings.reflectionProbes.front().name="Atrium";
  CHECK_FALSE(updates.Observe(settings,150));
  settings.reflectionProbes.front().enabled=false;
  CHECK(updates.Observe(settings,160));
  settings.reflectionProbes.clear();
  CHECK(updates.Observe(settings,170));
  settings.autoReflections=false;
  CHECK(updates.Observe(settings,180));
  updates.Begin();
  updates.RequestAll();
  CHECK(updates.Ready(180));
  CHECK_FALSE(updates.Publish());
  CHECK(updates.force);
  updates.Begin();
  CHECK(updates.Publish());
  CHECK_FALSE(updates.force);
  CHECK_FALSE(updates.Pending());
}

TEST_CASE("Local Sponza probe add and move reuse the preview without a world rebake") {
  const auto path=std::getenv("CARVER_PROBE_EDIT_SCENE");
  if(!path) return;
  Scene scene;
  std::string error;
  REQUIRE_MESSAGE(LoadScene(path,scene,&error),error);
  auto& r=scene.render;
  REQUIRE(r.reflectionProbes.size()>=2);
  ProbeUpdates queue;
  SurfelLighting env;
  env.skyTop=r.sun.skyTop.rgb*r.ambient;
  env.skyHorizon=r.sun.skyHorizon.rgb*r.ambient;
  env.ground=r.sun.ground.rgb*r.ambient;
  env.sunlight=r.sun.sunColor.rgb*r.sun.sunIntensity;
  env.capturePass=2;
  env.adaptive=true;
  std::shared_ptr<const SurfelSet> prior;
  auto update=[&](uint64_t now) {
    REQUIRE(queue.Observe(r,now));
    REQUIRE(queue.Ready(now+120));
    queue.Begin();
    env.automatic=queue.automatic;
    env.captures=queue.probes;
    env.capturesOnly=bool(prior);
    WorldLighting snapshot(scene,{});
    REQUIRE(snapshot.TriangleCount()>200000);
    auto next=snapshot.SolveSurfels(snapshot.PreviewSpacing(r.surfelSpacing),env,prior.get(),nullptr,SurfaceLayout::Continuous);
    REQUIRE(next);
    REQUIRE(next->reflections);
    REQUIRE(next->reflections->Valid());
    CHECK(next->completedPasses==1);
    REQUIRE(queue.Publish());
    CHECK_FALSE(queue.Pending());
    const auto& field=*next->reflections;
    std::printf("Sponza probes %u, reused %u\n",field.count,field.reused);
    if(prior) {
      CHECK(next->transport==prior->transport);
      CHECK(next->preview==prior->preview);
      CHECK(next->batches==prior->batches);
      CHECK(field.reused>=2);
      const auto& changed=r.reflectionProbes.back();
      REQUIRE(field.probeId[2]==changed.id);
      CHECK(glm::vec3(field.data[8])==changed.transform.position);
      if(prior->reflections->probeId[2]==changed.id) {
        auto first=field.data.begin()+ReflectionField::header+2*ReflectionField::stride;
        CHECK_FALSE(std::equal(first,first+ReflectionField::stride,prior->reflections->data.begin()+ReflectionField::header+2*ReflectionField::stride));
      }
    }
    prior=next;
  };
  r.reflectionProbes.resize(2);
  update(0);
  ReflectionProbe added;
  added.id=scene.NewId();
  added.transform.position={-7,2,-3};
  r.reflectionProbes.push_back(added);
  update(200);
  r.reflectionProbes.back().transform.position.x+=1;
  update(400);
}

TEST_CASE("Carver chamber captures contain rock and nonzero reflected light") {
  Layout layout;
  Scene scene;
  if(auto path=std::getenv("CARVER_REFLECTION_LAYOUT")) {
    REQUIRE(LoadLayout(path,layout));
    if(auto level=std::getenv("CARVER_REFLECTION_LEVEL")) REQUIRE(LoadScene(level,scene));
  } else {
    Chamber chamber;
    chamber.id=layout.NewId();
    layout.chambers.push_back(chamber);
    Light lamp;
    lamp.position=chamber.pos+glm::vec3(0,1,0);
    lamp.intensity=30;
    lamp.range=15;
    scene.lights.push_back(lamp);
  }
  CaveMesher mesher;
  mesher.Update(layout);
  REQUIRE(!mesher.Chunks().empty());
  WorldLighting world(scene,mesher.Chunks());
  const auto& r=scene.render;
  auto& sun=r.sun;
  const float el=glm::radians(sun.elevationDeg),az=glm::radians(sun.azimuthDeg);
  SurfelLighting env;
  env.sunDirection={std::cos(el)*std::sin(az),std::sin(el),std::cos(el)*std::cos(az)};
  env.sunlight=sun.sunColor.rgb*sun.sunIntensity;
  env.skyTop=sun.skyTop.rgb*r.ambient;
  env.skyHorizon=sun.skyHorizon.rgb*r.ambient;
  env.ground=sun.ground.rgb*r.ambient;
  env.lights=scene.lights;
  env.automatic=true;
  env.captures=r.reflectionProbes;
  world.CapturePassages(mesher.LastSdf().get());
  auto data=world.SolveSurfels(world.PreviewSpacing(r.surfelSpacing),env,nullptr,nullptr,SurfaceLayout::Continuous);
  REQUIRE(data);
  REQUIRE(data->reflections);
  auto& field=*data->reflections;
  unsigned rock=0,lit=0;
  for(unsigned k=0;k<field.count;++k) {
    const auto* cube=field.data.data()+ReflectionField::header+ReflectionField::stride*k;
    unsigned bright=0;
    for(unsigned face=0;face<6;++face) for(unsigned i=0;i<1024;++i) {
      auto texel=cube[ReflectionField::faceSize*face+i];
      if(texel.w<60000 && texel.x+texel.y+texel.z>.00001f) ++bright;
    }
    std::printf("Probe %u: Carver hits %u, lit geometry %u\n",k,field.carverHits[k],bright);
    if(field.data[k*4].w<=0) {
      rock+=field.carverHits[k];
      lit+=bright;
    }
  }
  CHECK(rock>0);
  CHECK(lit>0);
}
