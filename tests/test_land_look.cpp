// Landmass appearance presets and the existing material setup they share with solved mountains.
#include <doctest/doctest.h>
#include <carver/LandLook.h>
#include <carver/LandmassResize.h>
#include <carver/Mountain.h>
#include <carver/Shapes.h>
#include <engine/reflect/Reflect.h>
#include <engine/scene/Scene.h>

#include <algorithm>
#include <string>

using namespace cave;
using namespace cave::carver;

TEST_CASE("Land look: mountain materials, scales and existing overrides are preserved")
{
  bool broad=false,small=false,snowy=false;
  for (const auto& preset:land::Presets()) {
    CAPTURE(preset.name);
    const auto plan=land::LandPlan::Read(preset.text);
    const bool wide=plan.size>256;
    broad|=wide;
    small|=!wide;
    Layout layout=NewWorld();
    layout.params.voxelSize=.25f;
    Scene scene;
    scene.materials.rock="Original rock";
    const auto mountain=MakeMountain(preset,{0,0,0});
    const bool snow=mountain.terrain.relief.height>100;
    snowy|=snow;
    const auto news=DressLevel(scene,layout,preset);
    const auto& m=scene.materials;
    REQUIRE(m.entries.size()==(snow?4u:3u));
    CHECK(m.rock=="Mountain rock");
    CHECK(m.entries[0].name==m.rock);
    CHECK(m.entries[0].baseMap=="locker/cliff_side_diff_1k.jpg");
    CHECK(m.entries[0].normalMap=="locker/cliff_side_nor_dx_1k.jpg");
    CHECK(m.entries[0].ormMap=="locker/cliff_side_ormh_1k.png");
    CHECK(m.entries[0].tilesPerMeter==(wide?.07f:.12f));
    CHECK(m.entries[0].geology==Geology::Strata);
    CHECK(m.entries[1].name==mountain.terrain.relief.scree);
    CHECK(m.entries[1].tilesPerMeter==.5f);
    CHECK(m.entries[1].geology==Geology::Scree);
    CHECK(m.entries[2].name==mountain.terrain.relief.turf);
    CHECK(m.entries[2].baseColor.rgb==glm::vec3(.105f,.125f,.045f));
    CHECK(m.snow.enabled==snow);
    if (snow) {
      CHECK(m.snow.material==m.entries.back().name);
      CHECK(m.snow.elevation==72);
      CHECK(m.snow.transition==30);
      CHECK(m.snow.slope==56);
      CHECK(m.snow.slopeFade==18);
    }
    CHECK(layout.params.voxelSize==MountainVoxel(plan.size));
    CHECK(news.find("Original rock")!=std::string::npos);
    CHECK((news.find("snow")!=std::string::npos)==snow);
    // The second assignment must preserve the artist's named materials and world layers.
    layout.shapes.push_back(mountain);
    scene.materials.rock="Volcanic";
    scene.materials.entries[0].tilesPerMeter=.44f;
    scene.materials.entries[1].baseMap="my gravel.png";
    scene.materials.entries[2].roughness=.64f;
    scene.materials.cliff.enabled=true;
    scene.materials.cliff.material="My cliff";
    scene.materials.snow.elevation=12;
    const auto before=scene.materials;
    CHECK(DressLevel(scene,layout,preset).empty());
    CHECK(scene.materials==before);
  }
  CHECK(broad);
  CHECK(small);
  CHECK(snowy);
}

TEST_CASE("Land look: the usual tool stays unchanged and all opt-in outlines build and reopen")
{
  const auto& list=LandLooks();
  REQUIRE(list.size()==6);
  const glm::vec3 at(10,0,25);
  auto plain=MakeShapePreset(ShapePreset::Landmass);
  plain.pos=at;
  REQUIRE(json(MakeLand(list.front(),at,.5f))==json(plain));
  CHECK(MeasureLandmass(plain).size==glm::vec3(20,16,20));
  for (float spacing:{.25f,.5f}) for (size_t i=0;i<list.size();++i) {
    CAPTURE(spacing);
    CAPTURE(i);
    CAPTURE(list[i].name);
    auto layout=NewWorld();
    layout.params.voxelSize=spacing;
    auto& s=layout.shapes.emplace_back(MakeLand(list[i],at,spacing));
    s.id=layout.NewId();
    REQUIRE(LookOf(s,spacing)==int(i));
    CHECK(glm::length(MeasureLandmass(s).center)<1e-4f);
    REQUIRE_NOTHROW((void)TerrainField(layout));
    Scene scene;
    REQUIRE(SetLandLook(scene,layout,s,list[i]).empty());
    REQUIRE(scene.materials.entries.size()==(i?1u:0u));
    if (i) {
      const auto& material=scene.materials.entries.front();
      CHECK(material.name==s.terrain.material);
      CHECK(material.geology==Geology::Strata);
      CHECK(material.baseMap=="locker/cliff_side_diff_1k.jpg");
      CHECK((material.floorTint.rgb!=glm::vec3(1))==(s.terrain.plants.preset=="Meadow"));
      auto solved=s;
      auto copy=layout;
      Scene converted=scene;
      std::string message;
      REQUIRE(SetLandShape(converted,copy,solved,LandChoices().at(1),message).empty());
      CHECK(solved.terrain.material==s.terrain.material);
      CHECK(solved.terrain.material!=solved.terrain.relief.turf);
    }
    CHECK(scene.materials.rock.empty());
    CHECK_FALSE(scene.materials.cliff.enabled);
    CHECK_FALSE(scene.materials.snow.enabled);
    CHECK_FALSE(json(s).contains("look"));
    const auto saved=json::parse(json(layout).dump()).get<Layout>();
    REQUIRE(saved.shapes.size()==1);
    CHECK(LookOf(saved.shapes[0],spacing)==int(i));
    CHECK(json(saved)==json(layout));
    if (i==1 || i==2) CHECK(s.terrain.set.On());
    if (i==3 || i==4) CHECK(s.terrain.relief.enabled);
    if (i==1 || i==3 || i==5) CHECK(s.terrain.plants.preset=="Meadow");
    if (i==2 || i==4) CHECK(s.terrain.plants.preset=="None");
    if (i==5) CHECK(MeasureLandmass(s).size==glm::vec3(60,3,60));
  }
}

TEST_CASE("Land look: applying and reapplying preserves the authored land and shared materials")
{
  auto layout=NewWorld();
  layout.params.voxelSize=.5f;
  auto& s=layout.shapes.emplace_back(MakeShapePreset(ShapePreset::Landmass));
  s.id=layout.NewId();
  s.name="Basin";
  s.pos={5,1,-12};
  s.rotationDeg={0,35,0};
  s.layer.strength=.7f;
  s.order=11;
  s.terrain.overrides.resize(2);
  s.terrain.overrides[1].enabled=true;
  s.terrain.overrides[1].rim=.25f;
  REQUIRE_FALSE(ResizeLandmass(s,{50,12,50}));
  s.sculpt.spacing=1;
  s.sculpt.blocks.emplace_back().values[12]=76;
  const auto original=s;
  Scene scene;
  AddLandMaterials(scene,500);
  AddLandSurface(scene,kMeadowRock);
  REQUIRE(scene.materials.entries.size()==4);
  scene.materials.entries[3].baseMap="my own meadow.dds";
  scene.materials.entries[0].baseMap="my cliff.dds";
  scene.materials.entries[2].roughness=.64f;
  scene.materials.rock="World material";
  scene.materials.cliff={true,"Slate",54,7,.25f};
  scene.materials.snow.enabled=true;
  scene.materials.snow.elevation=80;
  const auto before=scene.materials;
  for (const auto& look:LandLooks()) {
    CAPTURE(look.name);
    REQUIRE(SetLandLook(scene,layout,s,look).empty());
    CHECK(std::string(LandLookName(s,.5f))==look.name);
    CHECK(scene.materials==before);
    CHECK(s.id==original.id);
    CHECK(s.name==original.name);
    CHECK(s.pos==original.pos);
    CHECK(s.rotationDeg==original.rotationDeg);
    CHECK(s.pathPoints==original.pathPoints);
    CHECK(s.terrain.depth==original.terrain.depth);
    CHECK(s.terrain.domainScale==original.terrain.domainScale);
    CHECK(s.terrain.domainOrigin==original.terrain.domainOrigin);
    CHECK(json(s.terrain.overrides)==json(original.terrain.overrides));
    CHECK(json(s.layer)==json(original.layer));
    CHECK(s.order==original.order);
    CHECK(json(s.sculpt)==json(original.sculpt));
    CHECK(MeasureLandmass(s).size==glm::vec3(50,12,50));
    const json applied=s;
    REQUIRE(SetLandLook(scene,layout,s,look).empty());
    CHECK(json(s)==applied);
    s.terrain.plants.seed++;
    CHECK(LookOf(s,.5f)==-1);
  }
  REQUIRE(SetLandLook(scene,layout,s,LandLooks().front()).empty());
  CHECK(json(s)==json(original));
}

TEST_CASE("Land look: protected, solved and invalid changes never touch the level")
{
  const auto& cliff=LandLooks().at(1);
  Scene scene;
  auto layout=NewWorld();
  auto reject=[&](Shape land) {
    const json before=land;
    const auto materials=scene.materials;
    CHECK_FALSE(SetLandLook(scene,layout,land,cliff).empty());
    CHECK(json(land)==before);
    CHECK(scene.materials==materials);
  };
  auto s=MakeShapePreset(ShapePreset::Landmass);
  s.id=layout.NewId();
  s.layer.locked=true;
  reject(s);
  s.layer.locked=false;
  s.layer.visible=false;
  reject(s);
  s.layer.visible=true;
  s.terrain.depth=.25f;
  s.pathPoints[0].y=-.2f; // valid when plain, too low with the extra noise
  reject(s);
  reject(MakeShapePreset(ShapePreset::SurfacePath));
  auto mountain=MakeMountain(land::Presets().front(),{0,0,0});
  REQUIRE_FALSE(CanUseLandLook(mountain));
  reject(mountain);
  mountain.terrain.relief.plan.clear();
  mountain.terrain.relief.land="untouched.land";
  CHECK_FALSE(CanUseLandLook(mountain));
  reject(mountain);
}

TEST_CASE("Land look: reject unbuildable relief before changing the land or its materials")
{
  Scene scene;
  auto level=NewWorld();
  const auto& peak=LandLooks().at(4);
  auto flat=MakeShapePreset(ShapePreset::Landmass);
  flat.id=level.NewId();
  for (auto& p:flat.pathPoints) p*=55;
  // The placed footprint fits, the original authoring domain is wider.
  REQUIRE_FALSE(ResizeLandmass(flat,{550,16,550}));
  auto& large=level.shapes.emplace_back(flat);
  REQUIRE_NOTHROW((void)TerrainField(level));
  const json before=level;
  const auto materials=scene.materials;
  CHECK_FALSE(SetLandLook(scene,level,large,peak).empty());
  CHECK(json(level)==before);
  CHECK(scene.materials==materials);

  // A non-relief cliff has a wider foot than the outline on top.
  auto rim=MakeShapePreset(ShapePreset::Landmass);
  rim.id=level.NewId();
  for (auto& p:rim.pathPoints) p.x*=51.15f;
  auto rimLevel=NewWorld();
  rimLevel.shapes.push_back(rim);
  REQUIRE_NOTHROW((void)TerrainField(rimLevel));
  Scene edgeScene;
  CHECK_FALSE(SetLandLook(edgeScene,rimLevel,rimLevel.shapes.front(),LandLooks().at(1)).empty());
  CHECK(json(rimLevel.shapes.front())==json(rim));
  CHECK(edgeScene.materials==materials);

  // A trial of the new shape alone cannot catch a full level.
  auto full=NewWorld();
  auto ridge=MakeLand(peak,{},full.params.voxelSize);
  for (auto& p:ridge.pathPoints) p*=5;
  ridge.id=full.NewId();
  full.shapes.push_back(ridge);
  const TerrainField first(full);
  const auto spent=first.Forms().front().mountain.heights.size();
  REQUIRE(spent>0);
  const auto count=MountainField::sampleBudget/spent;
  for (size_t i=1;i<count;++i) {
    ridge.id=full.NewId();
    ridge.pos.x+=200;
    full.shapes.push_back(ridge);
  }
  auto another=MakeShapePreset(ShapePreset::Landmass);
  another.pathPoints=ridge.pathPoints;
  another.pos.x=ridge.pos.x+200;
  const json original=another;
  Scene anotherScene;
  REQUIRE_NOTHROW((void)TerrainField(full));
  CHECK_FALSE(SetLandLook(anotherScene,full,another,peak).empty());
  CHECK(json(another)==original);
  CHECK(anotherScene.materials==materials);
  // Replacing the last existing ridge consumes its original share just once.
  REQUIRE(SetLandLook(anotherScene,full,full.shapes.back(),peak).empty());
  CHECK_NOTHROW((void)TerrainField(full));
}
