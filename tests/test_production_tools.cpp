#include <doctest/doctest.h>
#include <carver/WorldCheck.h>
#include <carver/Sdf.h>
#include <filesystem>
#include <carver/SculptKernel.h>
#include <engine/scene/Scatter.h>
#include <live/History.h>
#include <live/LinkedMembers.h>
#include <live/ArrangeLevel.h>
#include <algorithm>
#include <stdexcept>

using namespace cave;

TEST_CASE("37A align moves parent and child together and mirror preserves the selected features")
{
  Scene scene;
  auto layout=carver::NewWorld();
  std::vector<ActorAsset> assets;
  scene.objects.resize(3);
  LevelSelection picked;
  for (auto& o:scene.objects) {
    o.id=scene.NewId();
    o.transform.position.x=2.f*o.id;
    picked.Pick({LevelKind::Object,o.id},true);
  }
  LevelHierarchy{scene}.Edit(picked.keys[1]).parent=picked.keys[0];
  auto& brush=scene.objects.front();
  brush.faceMaterials.positiveX="trim";
  brush.bevels.width[4]=.07f;
  brush.bevels.segments[4]=4;
  ArrangeLevel edit{{scene,layout},assets};
  REQUIRE(edit.Align(picked,0,0,false));
  CHECK(brush.transform.position.x==6.f);
  CHECK(scene.objects[1].transform.position.x==8.f);
  REQUIRE(edit.Mirror(picked,0,{}));
  CHECK(brush.transform.position.x==-6.f);
  CHECK(brush.faceMaterials.negativeX=="trim");
  CHECK(brush.bevels.segments[5]==4);
  CHECK(brush.bevels.width[5]==.07f);
  CHECK(brush.bevels.width[4]==0);
  auto before=LevelSnapshot(scene,layout);
  CHECK_FALSE(edit.Repeat(picked,65,{},0,{},1));
  CHECK(LevelSnapshot(scene,layout)==before);
}

TEST_CASE("37B whole cut groups duplicate independently and isolated cutters retain their scope")
{
  Scene scene;
  carver::Layout layout;
  LevelCommands edit{scene,layout};
  LevelSelection picked;
  for (auto op:{BrushType::Additive,BrushType::Subtractive}) {
    auto& o=scene.objects.emplace_back();
    o.id=scene.NewId();
    o.brushType=op;
    o.booleanScope=42;
    picked.Pick({LevelKind::Object,o.id},true);
  }
  REQUIRE(edit.Duplicate(picked));
  const auto scope=scene.objects[2].booleanScope;
  CHECK(scope!=42);
  CHECK(scope!=0);
  CHECK(scene.objects[3].booleanScope==scope);
  picked.Pick({LevelKind::Object,scene.objects[3].id});
  REQUIRE(edit.Duplicate(picked));
  CHECK(scene.objects.back().booleanScope==scope);
}

TEST_CASE("37C local smoothing preserves flat ground and will not jump an open gap")
{
  struct Surface {
    float curvature;
    float Eval(glm::vec3 p) const { return curvature*(p.x*p.x+p.z*p.z)-p.y; }
  };
  const auto offset=[](float c) {
    carver::Primitive stamp;
    if (!carver::MakeSmoothPatch(Surface{c},glm::vec3(0),glm::mat3(1),1.f,1.f,.2f,4,0.f,0,stamp)) return 0.f;
    return glm::unpackSnorm2x16(stamp.relax[carver::relax::count/2]).y;
  };
  CHECK(offset(0)==0);
  CHECK(offset( .25f)>.04f);
  CHECK(offset(-.25f)<-.04f);
  CHECK(offset(8.f)==0);
}

TEST_CASE("37D mountain erosion is deterministic and rejects excess samples before allocation")
{
  carver::MountainRelief params;
  params.enabled=true;
  carver::MountainField a,b;
  size_t used=0;
  a.Build(params,{-20,-20},{20,20},used);
  b.Build(params,{-20,-20},{20,20},used);
  REQUIRE_FALSE(a.heights.empty());
  CHECK(a.heights==b.heights);
  CHECK(used==a.heights.size()*2);
  CHECK(a.Sample({0,0})>0);
  for (float h:a.heights) REQUIRE((h>=0 && h<=params.height));
  used=carver::MountainField::sampleBudget;
  carver::MountainField c;
  CHECK_THROWS_AS(c.Build(params,{-2,-2},{2,2},used),std::length_error);
  CHECK(c.heights.empty());
  CHECK(used==carver::MountainField::sampleBudget);
}

TEST_CASE("37D stream power solves from the outlet and uses upstream area")
{
  carver::MountainField reach;
  reach.width=3; reach.height=1;
  reach.heights={3.f,2.f,0.f};
  reach.Incise({1.f,1.f},1.f);
  const float middle=2.f/(1.f+std::sqrt(2.f));
  CHECK(reach.heights[2]==0.f);
  CHECK(reach.heights[1]==doctest::Approx(middle));
  CHECK(reach.heights[0]==doctest::Approx((3.f+middle)*.5f));
}

TEST_CASE("37D thermal transport cannot build a needle in a closed basin")
{
  carver::MountainField bowl;
  bowl.width=bowl.height=9;
  for (int y=-4;y<=4;++y) for (int x=-4;x<=4;++x)
    bowl.heights.push_back(float(std::max(std::abs(x),std::abs(y))));
  const auto total=std::accumulate(bowl.heights.begin(),bowl.heights.end(),0.);
  bowl.Settle({.5f,.5f},1.f,.78f);
  CHECK(bowl.heights[40]>0.f);
  CHECK(bowl.heights[40]<=.126f);
  CHECK(*std::max_element(bowl.heights.begin(),bowl.heights.end())<=4.f);
  CHECK(std::abs(std::accumulate(bowl.heights.begin(),bowl.heights.end(),0.)-total)<.001);
}

TEST_CASE("37D AlpineStudy summit has a broad crest and bounded drainage")
{
  carver::MountainRelief r;
  r.enabled=true; r.height=32; r.scale=11; r.azimuth=8; r.ridge=.78f;
  r.fracture=.5f; r.erosion=0; r.strata=1.45f; r.seed=27;
  carver::MountainField dry,wet;
  size_t used=0;
  dry.Build(r,{-30,-62},{28,-12},used);
  r.erosion=.47f;
  wet.Build(r,{-30,-62},{28,-12},used);
  REQUIRE(wet.heights.size()==dry.heights.size());
  CHECK(wet.Sample({-1,-37})>24.f);
  float rise=0.f,spike=0.f;
  for (int y=1;y+1<wet.height;++y) for (int x=1;x+1<wet.width;++x) {
    const int i=y*wet.width+x;
    const auto& h=wet.heights;
    rise=std::max(rise,h[i]-dry.heights[i]);
    spike=std::max(spike,h[i]-std::max({h[i-1],h[i+1],h[i-wet.width],h[i+wet.width]}));
  }
  CHECK(rise<=.177f); // three thermal steps, 0.5 m pitch and 47% strength
  CHECK(spike<1.5f);
}

TEST_CASE("37H scatter masks persist and malformed or oversized rules are rejected")
{
  ScatterData data;
  auto& rule=data.rules.emplace_back();
  rule.stamps.push_back({{1,2,3},2.f,false});
  rule.stamps.push_back({{1,2,3},.75f,true});
  const auto encoded=json(data);
  CHECK(encoded.get<ScatterData>()==data);
  auto invalid=encoded;
  invalid[0]["spacing"]=0;
  CHECK_THROWS_AS(invalid.get<ScatterData>(),std::invalid_argument);
  rule.stamps.resize(ScatterData::maxStamps+1);
  CHECK_THROWS_AS(json(data).get<ScatterData>(),std::invalid_argument);
}

TEST_CASE("37I linked copies keep IDs and local material edits after a round trip")
{
  Scene scene;
  carver::Layout layout;
  auto& o=scene.objects.emplace_back();
  o.id=scene.NewId();
  o.material="granite";
  LevelSelection picked;
  picked.Pick({LevelKind::Object,o.id});
  REQUIRE(LinkedMembers::Place({scene,layout},picked,{4,0,0}));
  const auto id=picked.Primary().id;
  scene.objects.back().material="marble";
  scene=json(scene).get<Scene>();
  const auto prior=scene;
  auto& master=scene.objects.front();
  master.material="ice";
  master.transform.scale.y=8;
  master.transform.position.x=2;
  CHECK(LinkedMembers::Refresh(prior,layout,scene,layout)==0);
  const auto& instance=scene.objects.back();
  CHECK(instance.id==id);
  CHECK(instance.transform.position.x==4);
  CHECK(instance.transform.scale.y==8);
  CHECK(instance.material=="marble");
}

TEST_CASE("37I nested copies charge each terrain path growth and retain its controls")
{
  Scene scene;
  auto layout=carver::NewWorld();
  constexpr auto most=carver::TerrainField::maxPoints;
  for (size_t i=0;i<carver::TerrainField::maxTotalPoints/most;++i) {
    auto& shape=layout.shapes.emplace_back();
    shape.id=layout.NewId();
    shape.terrain.kind=carver::TerrainKind::SurfacePath;
    shape.pathPoints.resize(i<3?most-2:most);
    if (i>0 && i<3)
      LevelHierarchy{scene}.Edit({LevelKind::Shape,shape.id}).prototype={LevelKind::Shape,shape.id-1};
  }
  auto& extra=layout.shapes.emplace_back();
  extra.id=layout.NewId();
  extra.terrain.kind=carver::TerrainKind::SurfacePath;
  extra.pathPoints.resize(4);
  const auto initial=layout;
  layout.shapes[0].pathPoints.emplace_back(1,0,2);
  layout.shapes[0].terrain.overrides.resize(127);
  layout.shapes[0].terrain.overrides.back().bezier=true;
  // One below the limit after the direct edit. Leave space for exactly one child.
  CHECK(LinkedMembers::Refresh(scene,initial,scene,layout)>0);
  CHECK(layout.shapes[1].pathPoints.size()==127);
  CHECK(layout.shapes[2].pathPoints.size()==126);
  layout=initial;
  layout.shapes[0].pathPoints.emplace_back(1,0,2);
  layout.shapes[0].terrain.overrides.resize(127);
  layout.shapes[0].terrain.overrides.back().bezier=true;
  layout.shapes.back().terrain.kind=carver::TerrainKind::None;
  CHECK(LinkedMembers::Refresh(scene,initial,scene,layout)==0);
  CHECK(layout.shapes[2].pathPoints.size()==127);
  REQUIRE(layout.shapes[2].terrain.overrides.size()==127);
  CHECK(layout.shapes[2].terrain.overrides.back().bezier);
}

TEST_CASE("Linked Carver children share the sculpt budget with world edits and each other")
{
  Scene scene;
  auto layout=carver::NewWorld();
  auto pair=[&](auto& items,LevelKind kind) {
    const auto master=layout.NewId(), copy=layout.NewId();
    items.emplace_back().id=master;
    items.emplace_back().id=copy;
    LevelHierarchy{scene}.Edit({kind,copy}).prototype={kind,master};
  };
  pair(layout.shapes,LevelKind::Shape);
  pair(layout.chambers,LevelKind::Chamber);
  pair(layout.passages,LevelKind::Passage);
  const auto old=layout;
  auto& world=layout.sculpt;
  world.spacing=.25f;
  for (size_t i=0;i<carver::SculptLayer::limit-5;++i) {
    auto& block=world.blocks.emplace_back();
    block.x=int(i);
    block.values[0]=64;
  }
  for (auto* layer:{&layout.shapes[0].sculpt,&layout.chambers[0].sculpt,&layout.passages[0].sculpt}) {
    layer->spacing=.25f;
    layer->blocks.emplace_back().values[1]=128;
  }
  const auto beforeSync=layout;
  // Three source edits leave room for two inherited changes.
  CHECK(LinkedMembers::Refresh(scene,old,scene,layout)==1);
  CHECK(layout.SculptBlockCount()==carver::SculptLayer::limit);
  CHECK(layout.shapes[1].sculpt.blocks.size()==1);
  CHECK(layout.chambers[1].sculpt.blocks.size()==1);
  CHECK(layout.passages[1].sculpt.blocks.empty());
  LevelSelection selected;
  selected.Pick({LevelKind::Chamber,layout.chambers[0].id});
  LevelCommands edit{scene,layout};
  CHECK_FALSE(edit.Duplicate(selected));
  CHECK(layout.chambers.size()==2);
  layout=beforeSync;
  layout.sculpt.blocks.pop_back();
  CHECK(LinkedMembers::Refresh(scene,old,scene,layout)==0);
  CHECK(layout.SculptBlockCount()==carver::SculptLayer::limit);
  CHECK(layout.passages[1].sculpt.blocks==layout.passages[0].sculpt.blocks);
}

TEST_CASE("37J missing path supports and material references produce actionable world issues")
{
  Scene scene;
  auto layout=carver::NewWorld();
  auto& shape=layout.shapes.emplace_back();
  shape.id=layout.NewId();
  shape.terrain.kind=carver::TerrainKind::SurfacePath;
  shape.terrain.relative=true;
  shape.layer.support=77;
  shape.terrain.material="absent";
  auto issues=carver::CheckWorld(scene,layout,nullptr,PlayerDims{});
  REQUIRE(issues.size()==2);
  for (const auto& issue:issues) {
    REQUIRE(issue.severity==carver::Severity::Error);
    REQUIRE_FALSE(issue.elements.empty());
    CHECK(issue.elements.front()==shape.id);
  }
}

TEST_CASE("37L history trims edits, invalidates abandoned redo and rejects oversized documents")
{
  SnapshotHistory history(3,2048);
  history.Reset(0);
  for (int i=1;i<=5;++i) REQUIRE(history.Commit(i));
  CHECK(history.UndoCount()==2);
  CHECK(history.Undo()==4);
  CHECK(history.Undo()==3);
  CHECK_FALSE(history.CanUndo());
  CHECK(history.Redo()==4);
  REQUIRE(history.Commit(8));
  CHECK_FALSE(history.CanRedo());
  CHECK(history.Undo()==4);
  CHECK(history.Redo()==8);
  REQUIRE(history.Commit(std::string(4096,'x')));
  CHECK_FALSE(history.CanUndo());
  CHECK_FALSE(history.CanRedo());
  CHECK(history.Undo().is_null());
}

TEST_CASE("37J starts check the full capsule including its side, enclosed volumes and standing contact")
{
  Scene scene;
  scene.playerStart={};
  carver::Layout layout;
  auto& o=scene.objects.emplace_back();
  o.id=scene.NewId();
  o.brushType=BrushType::Standalone;
  auto clear=[&] {return carver::CheckWorld(scene,layout,nullptr,PlayerDims{}).empty();};
  o.transform.position={0,-.5f,0};
  CHECK(clear());
  o.transform.position={.65f,.8f,0};
  CHECK_FALSE(clear());
  o.collides=false;
  CHECK(clear());
  o.collides=true;
  o.transform.position={0,1,0};
  o.transform.scale=glm::vec3(10);
  CHECK_FALSE(clear());
  o.brushType=BrushType::Additive;
  CHECK_FALSE(clear());
}

TEST_CASE("AlpineStudy scales the generated summit and sculpt together around the level pivot")
{
  namespace cc=carver;
  const auto root=std::filesystem::path(__FILE__).parent_path().parent_path();
  cc::Layout source;
  REQUIRE(cc::LoadLayout((root/"levels"/"AlpineStudy.carver.json").string(),source));
  const auto it=std::find_if(source.shapes.begin(),source.shapes.end(),
      [](const auto& s){return s.name=="High summit";});
  REQUIRE(it!=source.shapes.end());
  Scene scene;
  auto layout=cc::NewWorld();
  layout.params=source.params;
  auto& s=layout.shapes.emplace_back(*it);
  s.sculpt={};
  const cc::CaveSdf before(layout);
  REQUIRE(before.Land());
  const auto* original=before.Land()->Find(s.id);
  REQUIRE(original);
  const auto origin=s.pos;
  const glm::vec2 xz(origin.x+3,origin.z-2);
  const glm::vec3 top(xz.x,original->Top(xz),xz.y);
  s.sculpt.spacing=.125f;
  cc::SculptField field(s.sculpt);
  const cc::SculptField::Change edit[]={{glm::ivec3(glm::round((top-origin)*8.f)),.125f}};
  REQUIRE(field.Apply(0,edit,1)==cc::SculptField::Result::Changed);
  s.sculpt=field.Data();
  const float delta=cc::CaveSdf(layout).Eval(top);
  REQUIRE(delta>.05f);

  LevelSelection selected;
  selected.Pick({LevelKind::Shape,s.id});
  const glm::vec3 scale(1.5f,1.25f,.5f),pivot(7,0,5);
  LevelCommands{scene,layout}.TransformSet(selected,pivot,{},glm::mat3(1),scale);
  const cc::CaveSdf after(json(layout).get<cc::Layout>());
  REQUIRE(after.Land());
  const auto* result=after.Land()->Find(s.id);
  REQUIRE(result);
  CHECK(result->mountain.width==original->mountain.width);
  CHECK(result->mountain.height==original->mountain.height);
  const auto moved=pivot+(top-pivot)*scale;
  CHECK(result->Top({moved.x,moved.z})==doctest::Approx(moved.y).epsilon(.0001));
  CHECK(after.Eval(moved)==doctest::Approx(scale.y*delta).epsilon(.0001));
  CHECK(layout.SculptBlockCount()==1);
}

TEST_CASE("A linked box carries its own sculpt through inherited scale and undo")
{
  Scene scene;
  auto layout=carver::NewWorld();
  auto& box=layout.shapes.emplace_back();
  box.id=layout.NewId();
  box.mode=carver::ShapeMode::Fill;
  box.floorCut=false;
  box.blend=0;
  auto& p=box.primitives.emplace_back();
  p.kind=carver::PrimitiveKind::Box;
  p.size=glm::vec3(1);
  LevelSelection master;
  master.Pick({LevelKind::Shape,box.id});
  auto linked=master;
  LevelCommands edit{scene,layout};
  REQUIRE(LinkedMembers::Place(edit,linked,{12,0,0}));
  auto* copy=layout.FindShape(linked.Primary().id);
  REQUIRE(copy);
  copy->sculpt.spacing=.125f;
  carver::SculptField field(copy->sculpt);
  const carver::SculptField::Change mark[]={{{8,0,0},.125f}};
  REQUIRE(field.Apply(0,mark,1)==carver::SculptField::Result::Changed);
  copy->sculpt=field.Data();

  SnapshotHistory history;
  history.Reset(LevelSnapshot(scene,layout));
  const auto prior=layout;
  edit.TransformSet(master,{},{},glm::mat3(1),{2,1,.5f});
  REQUIRE(LinkedMembers::Refresh(scene,prior,scene,layout)==0);
  REQUIRE(history.Commit(LevelSnapshot(scene,layout)));
  REQUIRE(layout.SculptBlockCount()==1);
  const carver::CaveSdf scaled(layout);
  CHECK(scaled.Eval({2,0,0})==doctest::Approx(0.f));
  CHECK(scaled.Eval({14,0,0})==doctest::Approx(.25f));
  const carver::CaveSdf restored(history.Undo().at("layout").get<carver::Layout>());
  CHECK(restored.Eval({13,0,0})==doctest::Approx(.125f));
  const carver::CaveSdf redone(history.Redo().at("layout").get<carver::Layout>());
  CHECK(redone.Eval({14,0,0})==doctest::Approx(.25f));
}
