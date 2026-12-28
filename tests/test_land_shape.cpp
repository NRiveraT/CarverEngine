// The one landmass: which shape of land it has, and what giving it another shape does to the land and to its level.
#include <doctest/doctest.h>
#include <carver/LandShape.h>
#include <carver/LandStore.h>
#include <carver/LandmassResize.h>
#include <carver/Mountain.h>
#include <carver/Terrain.h>
#include <engine/reflect/Reflect.h>
#include <engine/scene/Scene.h>
#include <land/LandFile.h>
#include <land/LandSolver.h>

#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace cave;
using namespace cave::carver;

namespace {

// A land as the Land tool draws it, with values of its own in everything a land can hold, so that a change that loses
// one of them shows.
Shape Drawn(Layout& layout,glm::vec3 at) {
  Shape s;
  s.id=layout.NewId();
  s.name="Plateau "+std::to_string(s.id);
  s.pos=at;
  s.rotationDeg={0,30,0};
  s.closedPath=true;
  s.pathPoints={{-12,0,-8},{14,0,-9},{15,1.5f,7},{-10,0,9}};
  s.blend=.4f;
  s.exact=true;
  auto& t=s.terrain;
  t.kind=TerrainKind::Landmass;
  t.depth=11;
  t.skirt=1.5f;
  t.noise=.75f;
  t.frequency=.2f;
  t.join=3;
  t.refine=true;
  t.material="Slate";
  t.plants.preset="None";
  t.plants.seed=9;
  t.set.pattern=RockPattern::Ledges;
  t.set.size=3;
  t.overrides.resize(2);  // an edge of its own on the second point
  t.overrides[1].enabled=true;
  t.overrides[1].rim=.6f;
  t.relief.enabled=true;  // a ridge of its own
  t.relief.height=14;
  t.relief.seed=3;
  s.sculpt.spacing=1;     // a stroke
  SculptBlock stroke;
  stroke.x=1;
  stroke.z=-1;
  stroke.values[5]=120;
  s.sculpt.blocks.push_back(stroke);
  s.layer.strength=.75f;
  s.order=7;
  return s;
}

// What "Shape" offers for a ready land of the solver, and for null the drawn outline.
const LandChoice& Choice(const land::Preset* preset) {
  for (const auto& c : LandChoices()) if (c.solved==preset) return c;
  throw std::logic_error("Shape does not offer this land");
}

int Index(const land::Preset& preset) { return int(&preset-land::Presets().data()); }

float SizeOf(const land::Preset& preset) { return land::LandPlan::Read(preset.text).size; }

const land::Preset& Smallest() {
  const land::Preset* least=&land::Presets().front();
  for (const auto& p : land::Presets()) if (SizeOf(p)<SizeOf(*least)) least=&p;
  return *least;
}

// The square of a mountain around `middle`, as MakeMountain lays its points.
std::vector<glm::vec3> Square(glm::vec3 middle,float size) {
  const float half=size/2;
  return {middle+glm::vec3(-half,0,-half),middle+glm::vec3(half,0,-half),middle+glm::vec3(half,0,half),middle+glm::vec3(-half,0,half)};
}

// Heights that tell the sides of a land apart: 2 m up with every point along its first side, half a metre along the other.
std::shared_ptr<const LandMap> Ramp(float size,uint64_t key) {
  land::Land a;
  a.points=17;
  a.step=size/16;
  a.feature=size;
  for (auto* map : {&a.flow,&a.loose,&a.wear,&a.stream,&a.road}) map->assign(17*17,0.f);
  a.height.resize(17*17);
  for (int i=0;i<17*17;++i) a.height[size_t(i)]=5+2.f*float(i%17)+.5f*float(i/17);
  return std::make_shared<LandMap>(land::LandFile(a,key),key);
}

// The level as the editor records it for Undo (LiveEditor::Record).
json Recorded(const Scene& scene,const Layout& layout) { return {{"scene",json(scene)},{"layout",layout}}; }

} // namespace

TEST_CASE("Land shape: a land that holds the plan of the solver is solved, any other land is drawn")
{
  Layout layout;
  const auto drawn=Drawn(layout,{0,0,0});
  CHECK(ShapeOf(drawn.terrain)==LandShape::Drawn);  // a ridge is no plan
  CHECK(ShapeOf(TerrainSettings{})==LandShape::Drawn);
  for (const auto& preset : land::Presets()) {
    CAPTURE(preset.name);
    CHECK(ShapeOf(MakeMountain(preset,{0,0,0}).terrain)==LandShape::Solved);
  }
}

TEST_CASE("Land shape: Shape offers the drawn outline and then every ready land of the solver")
{
  const auto& all=LandChoices();
  const auto& ready=land::Presets();
  REQUIRE(ready.size()>=3);
  REQUIRE(all.size()==ready.size()+1);
  CHECK(all[0].solved==nullptr);
  CHECK(std::string(all[0].name)=="Drawn outline");
  CHECK(std::string(all[0].help).size()>10);
  for (size_t i=0;i<ready.size();++i) {
    CAPTURE(i);
    CHECK(all[i+1].solved==&ready[i]);
    CHECK(std::string(all[i+1].name)==ready[i].name);
    CHECK(std::string(all[i+1].help)==ready[i].help);
  }
}

TEST_CASE("Land shape: a mountain is the ready land whose lines it holds, also after its values changed")
{
  Layout layout;
  CHECK(ChoiceOf(Drawn(layout,{0,0,0}))==0);
  for (const auto& preset : land::Presets()) {
    CAPTURE(preset.name);
    auto mountain=MakeMountain(preset,{3,0,4});
    CHECK(ChoiceOf(mountain)==Index(preset)+1);
    auto plan=land::LandPlan::Read(preset.text);
    plan.rain*=.5f;
    plan.seed+=11;
    mountain.terrain.relief.plan=plan.Write(preset.text);
    REQUIRE(mountain.terrain.relief.plan!=preset.text);
    CHECK(ChoiceOf(mountain)==Index(preset)+1);  // the same land with other weather
    // Lines of its own: no ready land.
    auto own=plan;
    REQUIRE(!own.lines.empty());
    REQUIRE(!own.lines.front().points.empty());
    own.lines.front().points.front().z+=25;
    mountain.terrain.relief.plan=own.Write(preset.text);
    CHECK(ChoiceOf(mountain)==-1);
    auto wider=plan;
    wider.size*=2;
    mountain.terrain.relief.plan=wider.Write(preset.text);
    CHECK(ChoiceOf(mountain)==-1);
    mountain.terrain.relief.plan="size many metres";  // a text with a mistake is no ready land either
    CHECK(ChoiceOf(mountain)==-1);
  }
}

TEST_CASE("Land shape: a drawn land that becomes a ready mountain keeps everything of its own but what its heights are made from")
{
  for (const auto& preset : land::Presets()) {
    CAPTURE(preset.name);
    Scene scene;
    Layout layout;
    layout.shapes.push_back(Drawn(layout,{40,2,-15}));
    auto& land=layout.shapes.back();
    const auto before=land;
    std::string news;
    REQUIRE(SetLandShape(scene,layout,land,Choice(&preset),news)=="");
    // What the heights are made from is the mountain's: the outline, the edges that hung on its points, the relief,
    // and the frame the heights are made in, which is the land's own.
    auto expected=before;
    expected.pathPoints=Square({1.5f,0,0},SizeOf(preset));  // around the middle of the outline it had: x -12 to 15, z -9 to 9
    expected.terrain.overrides.clear();
    expected.terrain.relief=MakeMountain(preset,{}).terrain.relief;
    expected.terrain.domainLocked=true;
    expected.terrain.domainOrigin={40,-15};
    expected.terrain.domainRotation={0,0,0};
    expected.terrain.domainScale={1,1,1};
    CHECK(inspect::Same(land,expected));
    // Said one by one, so that a loss names itself.
    CHECK(land.id==before.id);
    CHECK(land.name==before.name);
    CHECK(land.pos==glm::vec3(40,2,-15));
    CHECK(land.rotationDeg==glm::vec3(0,30,0));
    CHECK(land.sculpt.blocks==before.sculpt.blocks);
    CHECK(land.sculpt.blocks.size()==1);
    CHECK(land.terrain.depth==11);
    CHECK(land.terrain.material=="Slate");
    CHECK(land.terrain.plants==before.terrain.plants);
    CHECK(land.terrain.set==before.terrain.set);
    CHECK(land.terrain.skirt==1.5f);
    CHECK(land.terrain.join==3);
    CHECK(land.terrain.noise==.75f);
    CHECK(land.terrain.refine);
    CHECK(land.blend==.4f);
    CHECK(land.exact);
    CHECK(land.layer.strength==.75f);
    CHECK(land.order==7);
    CHECK(land.closedPath);
    CHECK(land.terrain.relief.plan==preset.text);
    CHECK(ShapeOf(land.terrain)==LandShape::Solved);
    CHECK(ChoiceOf(land)==Index(preset)+1);
    CHECK(layout.shapes.size()==1);
  }
}

TEST_CASE("Land shape: the square of the mountain stands around the middle of the outline the land had")
{
  const auto& preset=Smallest();
  Scene scene;
  Layout layout;
  layout.shapes.push_back(Drawn(layout,{40,2,-15}));
  auto& land=layout.shapes.back();
  land.pathPoints={{100,0,-50},{130,0,-48},{128,2,-10},{104,0,-12}};  // far from the origin of its own frame
  land.terrain.overrides.clear();
  std::string news;
  REQUIRE(SetLandShape(scene,layout,land,Choice(&preset),news)=="");
  const auto footprint=MeasureLandmass(land);
  CHECK(footprint.center.x==doctest::Approx(115));
  CHECK(footprint.center.z==doctest::Approx(-30));
  CHECK(footprint.size.x==doctest::Approx(SizeOf(preset)));
  CHECK(footprint.size.z==doctest::Approx(SizeOf(preset)));
  REQUIRE(land.pathPoints.size()==4);
  for (const auto& p : land.pathPoints) CHECK(p.y==0);  // the mountain stands on the plane of the land
  CHECK(land.pos==glm::vec3(40,2,-15));
}

TEST_CASE("Land shape: the mountain turns with the land, its heights lie over the same places of the land's own frame")
{
  const auto& preset=Smallest();
  const float size=SizeOf(preset), step=size/16;
  // A round trip through a turned frame can land just to either side of a grid line.
  // Compare the stored heights there and the ramp between them, in grid steps from the first corner.
  const std::vector<glm::vec2> places={{3,2},{8,8},{12,5},{6,13},
                                       {3.05f,2.05f},{8.05f,8.05f},{12.05f,5.05f},{6.05f,13.05f}};
  const auto above=[&](glm::vec3 turn,int seed) {
    CAPTURE(turn.y);
    Scene scene;
    auto layout=NewWorld();
    Shape drawn;
    drawn.id=layout.NewId();
    drawn.pos={40,2,-15};
    drawn.rotationDeg=turn;
    drawn.closedPath=true;
    drawn.pathPoints={{20,0,-8},{46,0,-9},{47,0,7},{22,0,9}};
    drawn.terrain.kind=TerrainKind::Landmass;
    drawn.terrain.depth=8;
    layout.shapes.push_back(drawn);
    auto& land=layout.shapes.back();
    std::string news;
    REQUIRE(SetLandShape(scene,layout,land,Choice(&preset),news)=="");
    CHECK(land.rotationDeg==turn);
    // Heights of this case alone: a plan with a seed that nothing else in this program has a land for.
    auto& r=land.terrain.relief;
    auto plan=land::LandPlan::Read(r.plan);
    plan.seed=seed;
    r.plan=plan.Write(r.plan);
    r.land="levels/LandShapeTurn"+std::to_string(seed)+".land";
    LandStore::Finish(r,Ramp(size,LandStore::PlanKey(r.plan)));
    const TerrainField field(layout);
    const auto* form=field.Find(land.id);
    REQUIRE(form);
    const auto corner=MeasureLandmass(land).center-glm::vec3(size/2,0,size/2);
    std::vector<float> heights;
    for (const auto at : places) {
      const auto p=form->frame.ToWorld(corner+glm::vec3(at.x*step,0,at.y*step));
      heights.push_back(form->Top({p.x,p.z})-p.y);
    }
    return heights;
  };
  int seed=987100;
  for (const float turn : {0.f,30.f,-75.f,180.f}) {  // 0 is the control: a land that is not turned
    const auto heights=above({0,turn,0},++seed);
    REQUIRE(heights.size()==places.size());
    for (size_t i=0;i<places.size();++i) {
      CAPTURE(turn);
      CAPTURE(i);
      CHECK(heights[i]==doctest::Approx(5+2*places[i].x+.5f*places[i].y).epsilon(.002));
    }
  }
}

TEST_CASE("Land shape: a land that cannot hold the mountain keeps everything, and its level stays as it was")
{
  const auto& preset=Smallest();
  struct Trouble { const char* what; std::function<void(Shape&)> put; const char* reason; };
  const Trouble troubles[]={
    // A tilted square reaches deeper than the base of the land: its lowest corner would hang in the air.
    {"tilted with a shallow base",[](Shape& s) { s.rotationDeg={10,0,0}; s.terrain.depth=2; },"Increase landmass depth below the lowest edge."},
    {"on its side",[](Shape& s) { s.rotationDeg={90,0,0}; },"The footprint is edge-on to the ground."},
    {"at the end of the world",[](Shape& s) { s.pos={99990,0,0}; },"Non-finite or out-of-world terrain point."},
  };
  for (const auto& trouble : troubles) {
    CAPTURE(trouble.what);
    Scene scene;
    scene.materials.rock="Basalt";
    Layout layout;
    layout.shapes.push_back(Drawn(layout,{0,0,0}));
    auto& land=layout.shapes[0];
    land.rotationDeg={0,0,0};
    land.terrain.noise=0;
    trouble.put(land);
    const auto before=land;
    const auto sceneBefore=scene;
    const auto paramsBefore=layout.params;
    std::string news="said before";
    CHECK(SetLandShape(scene,layout,land,Choice(&preset),news)==trouble.reason);
    CHECK(inspect::Same(land,before));
    CHECK(inspect::Same(scene,sceneBefore));
    CHECK(inspect::Same(layout.params,paramsBefore));
    CHECK(news.empty());
  }
  // Control: the tilted land with a base that is deep enough takes the mountain.
  Scene scene;
  Layout layout;
  layout.shapes.push_back(Drawn(layout,{0,0,0}));
  auto& land=layout.shapes[0];
  land.rotationDeg={10,0,0};
  land.terrain.noise=0;
  land.terrain.depth=40;
  std::string news;
  CHECK(SetLandShape(scene,layout,land,Choice(&preset),news)=="");
  CHECK(ShapeOf(land.terrain)==LandShape::Solved);
}

TEST_CASE("Land shape: the level gets what placing that mountain in it without the land would have given it")
{
  for (const auto& preset : land::Presets()) {
    CAPTURE(preset.name);
    Scene scene,placedScene;
    scene.materials.rock=placedScene.materials.rock="Basalt";
    Layout layout,placedLayout;
    layout.shapes.push_back(Drawn(layout,{40,2,-15}));
    std::string news="said before";
    REQUIRE(SetLandShape(scene,layout,layout.shapes[0],Choice(&preset),news)=="");
    const auto placedNews=DressLevel(placedScene,placedLayout,preset);
    CHECK(inspect::Same(scene,placedScene));
    CHECK(inspect::Same(layout.params,placedLayout.params));
    CHECK(news==placedNews);
    CHECK(scene.materials.rock=="Mountain rock");
    CHECK(layout.params.voxelSize==MountainVoxel(SizeOf(preset)));
  }
  // Control: with land that was there before, the level keeps its rock.
  const auto& preset=land::Presets().front();
  Scene scene;
  scene.materials.rock="Basalt";
  Layout layout;
  layout.shapes.push_back(Drawn(layout,{0,0,0}));
  layout.shapes.push_back(Drawn(layout,{90,0,0}));
  std::string news;
  REQUIRE(SetLandShape(scene,layout,layout.shapes[1],Choice(&preset),news)=="");
  CHECK(ShapeOf(layout.shapes[1].terrain)==LandShape::Solved);
  CHECK(ShapeOf(layout.shapes[0].terrain)==LandShape::Drawn);
  CHECK(scene.materials.rock=="Basalt");
}

TEST_CASE("Land shape: what a mountain changes for the whole level goes and comes with the level as the editor records it")
{
  // The one ready land that is high enough for snow.
  const land::Preset* high=nullptr;
  for (const auto& p : land::Presets()) if (!high && MakeMountain(p,{}).terrain.relief.height>100) high=&p;
  REQUIRE(high);
  Scene scene;
  scene.materials.rock="Basalt";
  auto layout=NewWorld();
  layout.params.voxelSize=.25f;
  layout.shapes.push_back(Drawn(layout,{40,2,-15}));
  REQUIRE_FALSE(scene.materials.snow.enabled);
  const auto sceneBefore=scene;
  const auto layoutBefore=layout;
  const auto before=Recorded(scene,layout);
  std::string news;
  REQUIRE(SetLandShape(scene,layout,layout.shapes[0],Choice(high),news)=="");
  // The level did change: rock in coarser steps, the rock of a level whose only land this is, and snow.
  CHECK(layout.params.voxelSize==1.f);
  CHECK(scene.materials.rock=="Mountain rock");
  CHECK(scene.materials.snow.enabled);
  CHECK(news.find("steps of 1 m instead of 0.25 m")!=std::string::npos);
  const auto sceneAfter=scene;
  const auto layoutAfter=layout;
  const auto after=Recorded(scene,layout);
  // Undo
  scene=before.at("scene").get<Scene>();
  layout=before.at("layout").get<Layout>();
  CHECK(inspect::Same(scene,sceneBefore));
  CHECK(inspect::Same(layout,layoutBefore));
  CHECK(layout.params.voxelSize==.25f);
  CHECK(scene.materials.rock=="Basalt");
  CHECK_FALSE(scene.materials.snow.enabled);
  CHECK(ChoiceOf(layout.shapes[0])==0);
  // Redo
  scene=after.at("scene").get<Scene>();
  layout=after.at("layout").get<Layout>();
  CHECK(inspect::Same(scene,sceneAfter));
  CHECK(inspect::Same(layout,layoutAfter));
  CHECK(ChoiceOf(layout.shapes[0])==Index(*high)+1);
}

TEST_CASE("Land shape: a mountain that becomes drawn land keeps its outline and everything of its own, and loses only its relief")
{
  for (const auto& preset : land::Presets()) {
    CAPTURE(preset.name);
    Scene scene;
    Layout layout;
    layout.shapes.push_back(Drawn(layout,{5,1,5}));
    std::string news;
    REQUIRE(SetLandShape(scene,layout,layout.shapes[0],Choice(&preset),news)=="");
    auto& land=layout.shapes[0];
    land.name="Ridge of the north";
    land.terrain.relief.land="levels/Any.land";
    land.terrain.overrides.resize(1);  // an edge of its own on the first corner of the square
    land.terrain.overrides[0].enabled=true;
    land.terrain.overrides[0].rim=2;
    const auto mountain=land;
    const auto sceneBefore=scene;
    const auto paramsBefore=layout.params;
    news="said before";
    REQUIRE(SetLandShape(scene,layout,land,Choice(nullptr),news)=="");
    auto expected=mountain;
    expected.terrain.relief={};
    CHECK(inspect::Same(land,expected));
    CHECK(land.pathPoints==mountain.pathPoints);
    CHECK(land.pathPoints.size()==4);
    CHECK(land.rotationDeg==glm::vec3(0,30,0));
    CHECK(land.sculpt.blocks.size()==1);
    CHECK(land.terrain.material=="Slate");
    CHECK(ShapeOf(land.terrain)==LandShape::Drawn);
    CHECK(ChoiceOf(land)==0);
    // The level keeps what the mountain brought: its steps, its materials, its snow.
    CHECK(news.empty());
    CHECK(inspect::Same(scene,sceneBefore));
    CHECK(inspect::Same(layout.params,paramsBefore));
  }
}

TEST_CASE("Land shape: a mountain that becomes another ready mountain keeps its files, its place and everything of its own")
{
  const auto& first=land::Presets().front();
  const auto& other=Smallest();
  REQUIRE(&first!=&other);
  Scene scene;
  Layout layout;
  layout.shapes.push_back(Drawn(layout,{40,2,-15}));
  auto& land=layout.shapes[0];
  std::string news;
  REQUIRE(SetLandShape(scene,layout,land,Choice(&first),news)=="");
  land.terrain.relief.land="levels/Any.land";  // as the editor names the files of a mountain
  const auto mountain=land;
  REQUIRE(SetLandShape(scene,layout,land,Choice(&other),news)=="");
  auto expected=mountain;
  expected.pathPoints=Square({1.5f,0,0},SizeOf(other));
  expected.terrain.relief=MakeMountain(other,{}).terrain.relief;
  expected.terrain.relief.land="levels/Any.land";
  CHECK(inspect::Same(land,expected));
  CHECK(ChoiceOf(land)==Index(other)+1);

  // A mountain with lines of its own takes a ready shape as any other does. Its lines are what the shape replaces.
  auto plan=land::LandPlan::Read(land.terrain.relief.plan);
  REQUIRE(!plan.lines.empty());
  REQUIRE(!plan.lines.front().points.empty());
  plan.lines.front().points.front().z+=25;
  land.terrain.relief.plan=plan.Write(land.terrain.relief.plan);
  REQUIRE(ChoiceOf(land)==-1);
  REQUIRE(SetLandShape(scene,layout,land,Choice(&other),news)=="");
  CHECK(inspect::Same(land,expected));
}

TEST_CASE("Land shape: a land that has the chosen shape already stays as it is")
{
  Scene scene;
  Layout layout;
  layout.shapes.push_back(Drawn(layout,{0,0,0}));
  const auto drawn=layout.shapes[0];
  REQUIRE(drawn.terrain.relief.enabled);
  std::string news;
  REQUIRE(SetLandShape(scene,layout,layout.shapes[0],Choice(nullptr),news)=="");
  CHECK(inspect::Same(layout.shapes[0],drawn));  // its ridge is not lost

  // A ready mountain with weather of its own keeps it when its own shape is chosen again.
  const auto& preset=land::Presets().front();
  auto mountain=MakeMountain(preset,{200,0,0});
  mountain.id=layout.NewId();
  auto plan=land::LandPlan::Read(preset.text);
  plan.rain*=.5f;
  mountain.terrain.relief.plan=plan.Write(preset.text);
  mountain.terrain.material="Slate";
  layout.shapes.push_back(mountain);
  const auto sceneBefore=scene;
  const auto paramsBefore=layout.params;
  REQUIRE(SetLandShape(scene,layout,layout.shapes[1],Choice(&preset),news)=="");
  CHECK(inspect::Same(layout.shapes[1],mountain));
  CHECK(inspect::Same(scene,sceneBefore));
  CHECK(inspect::Same(layout.params,paramsBefore));
  CHECK(news.empty());
  // Control: another ready land does replace it.
  REQUIRE(land::Presets().size()>1);
  REQUIRE(SetLandShape(scene,layout,layout.shapes[1],Choice(&land::Presets().back()),news)=="");
  CHECK(ChoiceOf(layout.shapes[1])==int(land::Presets().size()));
}

TEST_CASE("Land shape: a land that is locked, hidden, attached or no landmass keeps its shape, and its level stays as it was")
{
  struct Obstacle { const char* what; std::function<void(Shape&)> put; const char* reason; };
  const Obstacle obstacles[]={
    {"locked",[](Shape& s) { s.layer.locked=true; },"This layer is hidden or locked."},
    {"hidden",[](Shape& s) { s.layer.visible=false; },"This layer is hidden or locked."},
    {"attached",[](Shape& s) { s.attach.kind=AttachKind::Chamber; s.attach.id=1; },"Select a free Landmass."},
    {"a surface path",[](Shape& s) { s.terrain.kind=TerrainKind::SurfacePath; },"Select a free Landmass."},
    {"no terrain",[](Shape& s) { s.terrain.kind=TerrainKind::None; },"Select a free Landmass."},
  };
  const auto& preset=land::Presets().front();
  for (const auto& obstacle : obstacles)
    for (const bool solved : {false,true}) {
      CAPTURE(obstacle.what);
      CAPTURE(solved);
      Scene scene;
      Layout layout;
      layout.shapes.push_back(Drawn(layout,{0,0,0}));
      auto& land=layout.shapes[0];
      if (solved) {
        const auto id=land.id;
        land=MakeMountain(land::Presets().back(),{0,0,0});
        land.id=id;
      }
      obstacle.put(land);
      const auto before=land;
      const auto sceneBefore=scene;
      const auto paramsBefore=layout.params;
      std::string news="said before";
      CHECK(SetLandShape(scene,layout,land,Choice(solved ? nullptr : &preset),news)==obstacle.reason);
      CHECK(inspect::Same(land,before));
      CHECK(inspect::Same(scene,sceneBefore));
      CHECK(inspect::Same(layout.params,paramsBefore));
      CHECK(news.empty());
    }
  // Control: the same land without an obstacle takes the shape.
  Scene scene;
  Layout layout;
  layout.shapes.push_back(Drawn(layout,{0,0,0}));
  std::string news;
  CHECK(SetLandShape(scene,layout,layout.shapes[0],Choice(&preset),news)=="");
  CHECK(ShapeOf(layout.shapes[0].terrain)==LandShape::Solved);
}

TEST_CASE("Land shape: the land that becomes a mountain does not count as land that was there before")
{
  const auto& preset=land::Presets().front();
  Scene scene;
  scene.materials.rock="Basalt";
  Layout layout;
  layout.shapes.push_back(Drawn(layout,{0,0,0}));
  DressLevel(scene,layout,preset,&layout.shapes[0]);
  CHECK(scene.materials.rock=="Mountain rock");
  // Controls, as it was: other land decides the rock, and a level without land takes that of the mountain.
  Scene other;
  other.materials.rock="Basalt";
  DressLevel(other,layout,preset);
  CHECK(other.materials.rock=="Basalt");
  layout.shapes.push_back(Drawn(layout,{90,0,0}));
  Scene two;
  two.materials.rock="Basalt";
  DressLevel(two,layout,preset,&layout.shapes[0]);
  CHECK(two.materials.rock=="Basalt");
  Scene empty;
  Layout none;
  DressLevel(empty,none,preset);
  CHECK(empty.materials.rock=="Mountain rock");
}

TEST_CASE("Land shape: the news names everything a mountain changed for the level, and nothing it left alone")
{
  const land::Preset* high=nullptr;
  for (const auto& p : land::Presets()) if (!high && MakeMountain(p,{}).terrain.relief.height>100) high=&p;
  REQUIRE(high);
  REQUIRE(SizeOf(*high)==512.f);
  REQUIRE(SizeOf(Smallest())==160.f);
  std::string news;
  {
    // Fine rock, a rock of its own and no snow: the high mountain changes all three, and says all three.
    Scene scene;
    scene.materials.rock="Basalt";
    auto layout=NewWorld();
    layout.params.voxelSize=.25f;
    layout.shapes.push_back(Drawn(layout,{40,2,-15}));
    REQUIRE(SetLandShape(scene,layout,layout.shapes[0],Choice(high),news)=="");
    CHECK(news=="Rock of this level is now made in steps of 1 m instead of 0.25 m, because the land is 512 m wide. "
                "The level's rock is Mountain rock now instead of Basalt. The level has snow from 72 m up now.");
    CHECK(scene.materials.snow.elevation==72.f);
  }
  {
    // A level that never named its rock: there is no name to give for what was there. No snow on a low mountain.
    Scene scene;
    auto layout=NewWorld();
    layout.params.voxelSize=.25f;
    layout.shapes.push_back(Drawn(layout,{40,2,-15}));
    REQUIRE(SetLandShape(scene,layout,layout.shapes[0],Choice(&Smallest()),news)=="");
    CHECK(news=="Rock of this level is now made in steps of 0.5 m instead of 0.25 m, because the land is 160 m wide. "
                "The level's rock is Mountain rock now.");
    CHECK_FALSE(scene.materials.snow.enabled);
  }
  {
    // Placing a mountain says the same as a land that becomes one.
    Scene scene;
    scene.materials.rock="Basalt";
    auto layout=NewWorld();
    layout.params.voxelSize=.25f;
    CHECK(DressLevel(scene,layout,*high)=="Rock of this level is now made in steps of 1 m instead of 0.25 m, because the land is 512 m wide. "
                                           "The level's rock is Mountain rock now instead of Basalt. The level has snow from 72 m up now.");
  }
  {
    // Control: a level that has coarse rock, the rock of the mountain and snow of its own hears nothing, and keeps its snow.
    Scene scene;
    scene.materials.rock="Mountain rock";
    scene.materials.snow.enabled=true;
    scene.materials.snow.material="Wind crust";
    scene.materials.snow.elevation=9.5f;
    auto layout=NewWorld();
    layout.params.voxelSize=1;
    layout.shapes.push_back(Drawn(layout,{40,2,-15}));
    news="said before";
    REQUIRE(SetLandShape(scene,layout,layout.shapes[0],Choice(high),news)=="");
    CHECK(news.empty());
    CHECK(scene.materials.snow.material=="Wind crust");
    CHECK(scene.materials.snow.elevation==9.5f);
    CHECK(layout.params.voxelSize==1.f);
  }
  {
    // Control: with land that was there before the level keeps its rock, and the news does not name any.
    Scene scene;
    scene.materials.rock="Basalt";
    auto layout=NewWorld();
    layout.params.voxelSize=1;
    layout.shapes.push_back(Drawn(layout,{0,0,0}));
    layout.shapes.push_back(Drawn(layout,{400,0,0}));
    REQUIRE(SetLandShape(scene,layout,layout.shapes[1],Choice(&Smallest()),news)=="");
    CHECK(news.empty());
    CHECK(scene.materials.rock=="Basalt");
  }
}
