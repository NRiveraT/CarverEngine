#include <carver/Sdf.h>
#include <carver/SculptProjection.h>
#include <stdexcept>
#include <carver/PrimitiveResize.h>
#include <carver/SurfaceBrush.h>
#include <doctest/doctest.h>
#include <algorithm>
#include <filesystem>

using namespace cave::carver;

namespace {
void Put(SculptLayer& layer,glm::ivec3 node,float metres)
{
  layer.spacing=.125f;
  SculptField field(layer);
  const SculptField::Change changes[]={{node,metres}};
  REQUIRE(field.Apply(0,changes,SculptLayer::limit)==SculptField::Result::Changed);
  layer=field.Data();
}

Layout Ball()
{
  auto layout=NewWorld();
  layout.params.noiseAmp=0;
  auto& shape=layout.shapes.emplace_back();
  shape.id=layout.NewId();
  shape.mode=ShapeMode::Fill;
  shape.floorCut=false;
  shape.blend=0;
  auto& sphere=shape.primitives.emplace_back();
  sphere.kind=PrimitiveKind::Sphere;
  sphere.size=glm::vec3(2.f);
  return layout;
}
}

TEST_CASE("Object offsets move, rotate and duplicate with a Carver shape. World offsets stay put")
{
  auto layout=Ball();
  auto& source=layout.shapes[0];
  Put(source.sculpt,{16,0,0},.125f);
  Put(layout.sculpt,{16,0,0},.0625f);
  const CaveSdf original(layout);
  CHECK(original.Eval({2,0,0})==doctest::Approx(.1875f));

  source.pos={21,2,0};
  source.rotationDeg={0,90,0};
  auto copy=source;
  copy.id=layout.NewId();
  copy.pos.x=-21;
  layout.shapes.push_back(copy);
  const auto loaded=cave::json(layout).get<Layout>();
  const CaveSdf edited(loaded);
  for (const auto& s:loaded.shapes) {
    ShapeFrame frame;
    REQUIRE(edited.SculptFrame(s.id,frame));
    const auto p=frame.ToWorld({2,0,0});
    CHECK(edited.Eval(p)==doctest::Approx(.125f).epsilon(.0001));
    CHECK(edited.Eval(s.pos+glm::vec3(2,0,0))==doctest::Approx(0));
  }
  std::vector<Aabb> dirty;
  edited.SculptDirty(&original,dirty,0);
  CHECK(std::any_of(dirty.begin(),dirty.end(),[](const Aabb& b){return b.Distance({2,0,0})==0;}));
  CHECK(std::any_of(dirty.begin(),dirty.end(),[](const Aabb& b){return b.min.x>18;}));
  auto unedited=loaded;
  unedited.sculpt={};
  const CaveSdf withoutWorld(unedited);
  CHECK(edited.Eval({2,0,0})-withoutWorld.Eval({2,0,0})==doctest::Approx(.0625f));
}

TEST_CASE("A later cut removes local displacement. World sculpt acts after that cut")
{
  auto layout=Ball();
  Put(layout.shapes.front().sculpt,{0,16,0},.125f);
  auto cut=layout.shapes.front();
  cut.sculpt={};
  cut.id=layout.NewId();
  cut.pos={0,3,0};
  cut.primitives.front().size=glm::vec3(1.f);
  cut.mode=ShapeMode::Carve;
  layout.shapes.push_back(cut);
  const glm::vec3 top(0,2,0);
  const CaveSdf carved(layout);
  CHECK(carved.Eval(top)==doctest::Approx(0));
  Put(layout.sculpt,{0,16,0},.0625f);
  const CaveSdf world(layout);
  CHECK(world.Eval(top)==doctest::Approx(.0625f));
  CHECK(world.ElementAt(top)==cut.id);
}

TEST_CASE("A draft replaces the committed field once and supplies the next brush pick")
{
  auto layout=Ball();
  auto& source=layout.shapes.front();
  Put(source.sculpt,{0,16,0},.04f);
  const CaveSdf base(layout);
  SculptDraft draft;
  draft.id=source.id;
  REQUIRE(base.SculptFrame(source.id,draft.frame));
  draft.field=SculptField(source.sculpt);
  const glm::vec3 top(0,2,0);
  CHECK(base.EvalDraft(top,&draft)==base.Eval(top));
  SurfaceBrush brush;
  brush.center=top;
  const auto before=base.Eval(top);
  REQUIRE(SculptDab(draft.field,brush,SculptLayer::limit,
      [&](glm::vec3 p){return base.SculptValue(p,draft);})==SculptField::Result::Changed);
  CHECK(base.Eval(top)==before);
  CHECK(base.EvalDraft(top,&draft)>before);
  float t=0;
  REQUIRE(base.Raycast({0,4,0},{0,-1,0},6,t,&draft));
  CHECK(t<1.95f);
  source.sculpt=draft.field.Data();
  const CaveSdf baked(layout);
  CHECK(baked.Eval(top)==base.EvalDraft(top,&draft));
  CHECK(layout.PrimitiveCount()==1);
}

TEST_CASE("Chamber floor sculpt follows the room frame")
{
  Layout layout;
  layout.params.noiseAmp=0;
  auto& room=layout.chambers.emplace_back();
  room.id=layout.NewId();
  room.pos={6,3,-8};
  Put(room.sculpt,{0,0,0},.125f);
  const CaveSdf edited(layout);
  CHECK(edited.Eval(room.pos)==doctest::Approx(.125f));
  room.sculpt.enabled=false;
  const CaveSdf muted(layout);
  CHECK(muted.Eval(room.pos)==doctest::Approx(0));
}

TEST_CASE("AlpineStudy High summit keeps its procedural field across local and world sculpt drafts")
{
  const auto root=std::filesystem::path(__FILE__).parent_path().parent_path();
  Layout source;
  REQUIRE(LoadLayout((root/"levels"/"AlpineStudy.carver.json").string(),source));
  const auto summit=std::find_if(source.shapes.begin(),source.shapes.end(),
      [](const Shape& s){return s.name=="High summit";});
  REQUIRE(summit!=source.shapes.end());
  auto level=NewWorld();
  level.params=source.params;
  auto& mountain=level.shapes.emplace_back(*summit);
  mountain.sculpt={};
  SdfCache cache;
  const CaveSdf base(level,&cache);
  REQUIRE(base.Land());
  const auto* form=base.Land()->Find(mountain.id);
  REQUIRE(form);
  const glm::vec3 top(mountain.pos.x,form->Top({mountain.pos.x,mountain.pos.z}),mountain.pos.z);
  const auto local=form->frame.ToLocal(top);
  Put(mountain.sculpt,glm::ivec3(glm::round(local*8.f)),.125f);
  const CaveSdf object(level,&cache);
  CHECK(object.Land()==base.Land());
  CHECK(object.Eval(top)>base.Eval(top)+.05f);
  Put(level.sculpt,glm::ivec3(glm::round(top*8.f)),.125f);
  const CaveSdf world(level,&cache);
  CHECK(world.Land()==base.Land());
  CHECK(world.Eval(top)>object.Eval(top));
  CHECK_FALSE(world.FineSculptBoxes().empty());
  CHECK(level.PrimitiveCount()==0);
  CHECK(level.shapes.size()==1);
}

TEST_CASE("A one-sided resize holds the opposite face and scales detail along the primitive axes")
{
  auto level=Ball();
  auto& s=level.shapes.front();
  auto& p=s.primitives.front();
  p.kind=PrimitiveKind::Box;
  p.rotationDeg={0,90,0};
  p.pos={1,0,0};
  // The primitive's local +X points towards shape -Z.
  Put(s.sculpt,{8,0,-16},.125f);
  Put(s.sculpt,{8,0,16},.0625f);
  Put(s.sculpt,{8,16,0},.125f);
  const auto before=p;
  const CaveSdf original(level);
  p=DragPrimitiveFace(before,0,1,4,false);
  FollowPrimitive(s,before,p);
  const CaveSdf resized(level);
  const auto frame=PrimitiveFrame(p);
  CHECK(resized.Eval(frame.ToWorld({4,0,0}))==doctest::Approx(.25f).epsilon(.0001));
  CHECK(resized.Eval({1,0,2})==doctest::Approx(.125f).epsilon(.0001));
  CHECK(resized.Eval(frame.ToWorld({0,2,0}))==doctest::Approx(.125f).epsilon(.0001));
  CHECK(resized.SculptOverlaps({{.95f,-.05f,-6.05f},{1.05f,.05f,-5.95f}}));
  std::vector<Aabb> dirty;
  resized.SculptDirty(&original,dirty,0);
  for (auto z:{-2.f,-6.f})
    CHECK(std::any_of(dirty.begin(),dirty.end(),[&](const auto& b){return b.Distance({1,0,z})==0;}));
}

TEST_CASE("A stretched sphere keeps the sculpt zero crossing through another stroke and save")
{
  auto level=Ball();
  auto& s=level.shapes.front();
  // A constant offset across the X pole, with a zero at 2.125 m.
  for (int i=16;i<=18;++i) Put(s.sculpt,{i,0,0},.125f);
  Put(level.sculpt,{16,0,0},.0625f);
  const auto samples=s.sculpt.blocks.front().values;
  ResizePrimitive(s,s.primitives.front(),{4,1,3});
  const CaveSdf stretched(level);
  CHECK(stretched.Eval({4.25f,0,0})==doctest::Approx(0.f).epsilon(.00001));
  CHECK(stretched.Eval({4.125f,0,0})>0);
  CHECK(stretched.Eval({4.375f,0,0})<0);
  REQUIRE(s.sculpt.grids.size()==1);
  CHECK(s.sculpt.blocks.front().values==samples);
  // New dabs are still expressed in metres, even over existing detail.
  Put(s.sculpt,{34,0,0},.0625f);
  const CaveSdf edited(level);
  CHECK(edited.Eval({4.25f,0,0})==doctest::Approx(.0625f));
  s.sculpt.enabled=false;
  ResizeCompound(s,2.f);
  s.sculpt.enabled=true;
  REQUIRE(s.sculpt.grids.size()==2);
  const auto restored=cave::json(level).get<Layout>();
  const CaveSdf reloaded(restored);
  CHECK(reloaded.Eval({8.5f,0,0})==doctest::Approx(.125f));
  CHECK(restored.sculpt.grids.empty());
  CHECK(SculptField(restored.sculpt).Sample({2,0,0})==doctest::Approx(.0625f));
}

TEST_CASE("Nonuniform compression promotes local refinement without allocating more sculpt blocks")
{
  auto level=Ball();
  level.params.voxelSize=.5f;
  auto& s=level.shapes.front();
  s.sculpt.spacing=.25f;
  SculptField field(s.sculpt);
  const SculptField::Change dab[]={{{0,8,0},.25f}};
  REQUIRE(field.Apply(0,dab,1)==SculptField::Result::Changed);
  s.sculpt=field.Data();
  CHECK(CaveSdf(level).FineSculptBoxes().empty());
  for (int i=0;i<32;++i) {
    ResizeCompound(s,glm::vec3(2,.5f,1));
    ResizeCompound(s,glm::vec3(.5f,2,1));
  }
  ResizeCompound(s,glm::vec3(2,.5f,1));
  REQUIRE(s.sculpt.grids.size()==1);
  CHECK(level.SculptBlockCount()==1);
  CHECK(s.sculpt.blocks.front().values==field.Data().blocks.front().values);
  const CaveSdf compressed(level);
  REQUIRE(compressed.FineSculptBoxes().size()==1);
  CHECK(compressed.FineSculptBoxes()[0].Distance({0,1,0})==0.f);
}

TEST_CASE("A fresh brush stays circular in metres on a nonuniformly resized object")
{
  auto level=Ball();
  auto& s=level.shapes.front();
  auto& p=s.primitives.front();
  p.kind=PrimitiveKind::Box;
  Put(s.sculpt,{8,16,0},.125f);
  ResizePrimitive(s,p,{5,3,1});
  const CaveSdf base(level);
  SculptDraft draft;
  draft.id=s.id;
  REQUIRE(base.SculptFrame(s.id,draft.frame));
  draft.field=SculptField(s.sculpt);
  SurfaceBrush brush;
  brush.center={0,3,0};
  brush.radius=.5f;
  REQUIRE(SculptDab(draft.field,brush,SculptLayer::limit,
      [&](glm::vec3 local){return base.SculptValue(local,draft);})==SculptField::Result::Changed);
  const float raised=base.EvalDraft({.375f,3,0},&draft);
  CHECK(raised>0.f);
  CHECK(base.EvalDraft({0,3,.375f},&draft)==doctest::Approx(raised));
  CHECK(base.EvalDraft({.625f,3,0},&draft)==doctest::Approx(0.f));
  CHECK(base.EvalDraft({0,3,.625f},&draft)==doctest::Approx(0.f));
  s.sculpt=draft.field.Data();
  const CaveSdf committed(level);
  CHECK(committed.Eval({.375f,3,0})==doctest::Approx(raised));
  CHECK(committed.Eval({2.5f,3,0})==doctest::Approx(.1875f));
}

TEST_CASE("Layer strength leaves draft and published sculpt coordinates identical")
{
  auto level=Ball();
  auto& s=level.shapes.front();
  s.layer.strength=.5f;
  Put(s.sculpt,{0,8,0},.125f);
  const CaveSdf base(level);
  SculptDraft draft;
  draft.id=s.id;
  REQUIRE(base.SculptFrame(draft.id,draft.frame));
  draft.field=SculptField(s.sculpt);
  const glm::vec3 top(0,1,0);
  CHECK(base.EvalDraft(top,&draft)==doctest::Approx(.125f));
  CHECK(base.Eval(top)==doctest::Approx(base.EvalDraft(top,&draft)));
  CHECK(base.SculptValue(top,draft)==doctest::Approx(base.Eval(top)));
}

TEST_CASE("Scaling a clipped carve carries the floor offset in local vertical metres")
{
  auto level=Ball();
  auto& s=level.shapes.front();
  s.mode=ShapeMode::Carve;
  s.floorCut=true;
  Put(s.sculpt,{0,0,0},.125f);
  ResizePrimitive(s,s.primitives.front(),{2,6,2});
  const CaveSdf base(level);
  SculptDraft draft;
  draft.id=s.id;
  REQUIRE(base.SculptFrame(s.id,draft.frame));
  draft.field=SculptField(s.sculpt);
  CHECK(base.SculptValue({0,0,0},draft)==doctest::Approx(.375f));
}

TEST_CASE("High summit strokes keep their depth through seed changes, save and reversal")
{
  const auto root=std::filesystem::path(__FILE__).parent_path().parent_path();
  Layout source;
  REQUIRE(LoadLayout((root/"levels"/"AlpineStudy.carver.json").string(),source));
  const auto summit=std::find_if(source.shapes.begin(),source.shapes.end(),
      [](const Shape& s){return s.name=="High summit";});
  REQUIRE(summit!=source.shapes.end());
  auto before=NewWorld();
  before.params=source.params;
  auto& s=before.shapes.emplace_back(*summit);
  s.sculpt={};
  const auto top=[&](const Layout& l) {
    const TerrainField field(l);
    const auto* f=field.Find(s.id);
    REQUIRE(f);
    return f->Top({s.pos.x,s.pos.z})-s.pos.y;
  };
  const float h=top(before);
  const int y=int(std::round(h*8));
  Put(s.sculpt,{0,y,0},.125f);
  Put(s.sculpt,{0,-32,0},-.0625f); // underside of the same column
  Put(before.sculpt,{8,0,0},.0625f);
  const auto expected=SculptField(s.sculpt).Sample({0,h,0});
  REQUIRE(expected>.05f);

  auto edited=before;
  auto& changed=edited.shapes.front();
  changed.terrain.relief.seed+=37;
  const float next=top(edited);
  const auto report=ReprojectSculpts(before,edited);
  REQUIRE(report.transferred==1);
  REQUIRE(report.skipped==0);
  CHECK(edited.sculpt.blocks==before.sculpt.blocks);
  CHECK(edited.sculpt.lifts.empty());
  REQUIRE(changed.sculpt.lifts.size()==1);
  CHECK(changed.sculpt.blocks.front().values==s.sculpt.blocks.front().values);
  const auto saved=cave::json(edited).get<Layout>();
  const auto& layer=saved.shapes.front().sculpt;
  const SculptField moved(layer);
  CHECK(moved.Sample({0,next,0})==doctest::Approx(expected).epsilon(.0001));
  CHECK(moved.Sample({0,-4,0})==doctest::Approx(-.0625f));
  CHECK(moved.Bounds().Distance({0,next,0})==0.f);
  const CaveSdf sdf(saved);
  CHECK(sdf.Eval(s.pos+glm::vec3(0,next,0))==doctest::Approx(expected).epsilon(.0002));
  std::vector<Aabb> dirty;
  const SculptField old(s.sculpt);
  moved.ChangesSince(&old,dirty,0);
  for (float height:{h,next})
    CHECK(std::any_of(dirty.begin(),dirty.end(),[&](const Aabb& box){return box.Distance({0,height,0})==0.f;}));

  auto back=saved;
  back.shapes.front().terrain.relief.seed=s.terrain.relief.seed;
  REQUIRE(ReprojectSculpts(saved,back).transferred==1);
  const auto& restored=back.shapes.front().sculpt;
  CHECK(restored.grids.size()==layer.grids.size());
  CHECK(restored.lifts.size()==layer.lifts.size());
  CHECK(SculptField(restored).Sample({0,h,0})==doctest::Approx(expected).epsilon(.0001));

  auto resized=layer;
  REQUIRE(resized.Scale({2,3,.5f}));
  CHECK(SculptField(resized).Sample({0,3*next,0})==doctest::Approx(3*expected).epsilon(.0002));
  Put(resized,{32,0,0},.0625f);
  CHECK(SculptField(resized).Sample({4,0,0})==doctest::Approx(.0625f));
}

TEST_CASE("Projection blends adjacent columns across negative coordinates and validates saved data")
{
  SculptLayer layer;
  Put(layer,{-1,0,0},.125f);
  Put(layer,{0,0,0},.125f);
  auto legacy=cave::json(layer);
  CHECK_FALSE(legacy.contains("lifts"));
  CHECK(legacy.get<SculptLayer>().lifts.empty());
  layer.grids.emplace_back();
  for (auto& block:layer.blocks) {
    block.grid=1;
    auto& tile=layer.lifts.emplace_back();
    tile.grid=1;
    tile.x=block.x;
    tile.values.fill(block.x<0?-1.f:1.f);
  }
  const SculptField field(layer);
  CHECK(field.Sample({-.0625f,0,0})==doctest::Approx(.125f));
  CHECK(field.Sample({-.125f,-1,0})==doctest::Approx(.125f));
  CHECK(field.Sample({0,1,0})==doctest::Approx(.125f));
  CHECK(field.Sample({0,0,0})==0.f);
  auto data=cave::json(layer);
  SUBCASE("missing tile"){data["lifts"].erase(0);}
  SUBCASE("duplicate tile"){data["lifts"][0]=data["lifts"][1];}
  SUBCASE("wrong sample count"){data["lifts"][0]["values"].erase(0);}
  SUBCASE("invalid height"){data["lifts"][0]["values"][0]=1.e8f;}
  SUBCASE("unmapped tile"){data["lifts"][0]["grid"]=0;}
  CHECK_THROWS_AS(data.get<SculptLayer>(),std::invalid_argument);
}
