#include <doctest/doctest.h>
#include <carver/PlantPlaces.h>
#include <carver/RegionCook.h>
#include <carver/Shapes.h>
#include <carver/Terrain.h>
#include <engine/gpu/PlantPace.h>
#include <engine/scene/Scene.h>
#include <cstring>
#include <functional>
#include <set>

// Where plants stand: the rules that must stay true whatever the plants look like.
namespace {
using namespace cave;
using namespace cave::carver;
using Ground=std::shared_ptr<const plant::Ground>;

struct Level {
  Layout layout=NewWorld();
  Scene scene;
  CaveMesher mesher;
  PlantPlaces places;
  std::unordered_map<ChunkKey,uint64_t,ChunkKeyHash> revisions;
  uint64_t revision=0;

  Level() {
    layout.params.voxelSize=.5f;
    scene.render.plants.cover.preset="Meadow";
  }
  Shape& Land(glm::vec3 pos={0,0,0},float size=1) {
    auto land=MakeShapePreset(ShapePreset::Landmass);
    land.id=layout.NewId();
    land.pos=pos;
    land.terrain.depth=6;
    for (auto& p:land.pathPoints) p*=size;
    layout.shapes.push_back(land);
    return layout.shapes.back();
  }
  Ground Grow(glm::vec3 eye={0,2,0}) {
    mesher.Update(layout);
    REQUIRE(mesher.Error().empty());
    ++revision;
    for (const auto& key:mesher.Changed()) revisions[key]=revision;
    PlantPlaces::World world;
    world.layout=&layout;
    world.scene=&scene;
    world.field=mesher.LastSdf();
    world.revision=revision;
    world.eye=eye;
    world.rock=[&](std::vector<PlantPlaces::Rock>& all) {
      for (const auto& [key,chunk]:mesher.Chunks()) all.push_back({key,&chunk,revisions[key]});
    };
    places.Finish(world);
    CHECK(places.Waiting()==0);
    return places.Ground();
  }
};

struct Spot {glm::vec3 at; float share,growth;};
void Each(const plant::Ground& ground,const std::function<void(const Spot&)>& visit)
{
  constexpr int side=plant::tileSide;
  for (const auto& piece:ground.pieces) {
    const auto& plan=ground.lands[piece->land].plan;
    REQUIRE(piece->samples.size()==piece->tiles.size()*side*side);
    for (size_t k=0;k<piece->tiles.size();++k) for (int i=0;i<side*side;++i) {
      const auto& t=piece->tiles[k];
      const auto s=piece->samples[k*side*side+size_t(i)].ground;
      const auto p=plan.World(glm::vec2(t.at)*plant::PlantTile+glm::vec2(i%side,i/side)*plant::cellSide);
      visit({{p.x,t.low+t.range*float(s&0xffffu)/65535.f,p.y},float((s>>16)&255u)/255.f,float(s>>24)*1.5f/255.f});
    }
  }
}
bool Same(const plant::Ground& a,const plant::Ground& b)
{
  if (a.pieces.size()!=b.pieces.size() || a.lands!=b.lands) return false;
  for (size_t i=0;i<a.pieces.size();++i) {
    const auto &p=*a.pieces[i],&q=*b.pieces[i];
    if (p.land!=q.land || p.at!=q.at || p.samples.size()!=q.samples.size() || p.trees.size()!=q.trees.size() ||
        std::memcmp(p.samples.data(),q.samples.data(),p.samples.size()*sizeof(plant::Sample))) return false;
  }
  return true;
}
std::vector<glm::vec3> Trees(const plant::Ground& ground)
{
  std::vector<glm::vec3> all;
  for (const auto& p:ground.pieces) for (const auto& t:p->trees) all.push_back(t.root);
  std::sort(all.begin(),all.end(),[](auto a,auto b) {return std::tie(a.x,a.z)<std::tie(b.x,b.z);});
  return all;
}
} // namespace

TEST_CASE("Plants: the same level grows the same plants, wherever the camera starts")
{
  Level a,b;
  a.Land({0,0,0},2);
  b.Land({0,0,0},2);
  const auto first=a.Grow({0,2,0}),second=b.Grow({15,30,-12});
  REQUIRE_FALSE(first->Empty());
  CHECK(first->area>1200); // of 1600 square metres
  CHECK(Same(*first,*second));
}

TEST_CASE("Plants: they stand on the rock that is drawn")
{
  Level level;
  auto& land=level.Land({0,0,0},2);
  land.pathPoints[1].y=3; // a slope
  const auto ground=level.Grow();
  int counted=0;
  float worst=0;
  Each(*ground,[&](const Spot& s) {
    if (s.share<.5f || ++counted%37) return;
    float nearest=1e30f;
    for (const auto& [key,chunk]:level.mesher.Chunks()) {
      const auto& m=chunk.mesh;
const auto box=ChunkBounds(key,level.layout.params.voxelSize);
      if (s.at.x<box.min.x-1 || s.at.x>box.max.x+1 || s.at.z<box.min.z-1 || s.at.z>box.max.z+1) continue;
      for (size_t i=0;i+2<m.indices.size();i+=3) {
        const auto a=m.vertices[m.indices[i]].position,b=m.vertices[m.indices[i+1]].position,c=m.vertices[m.indices[i+2]].position;
        const float det=(b.x-a.x)*(c.z-a.z)-(c.x-a.x)*(b.z-a.z);
        if (std::abs(det)<1e-7f) continue;
        const float u=((s.at.x-a.x)*(c.z-a.z)-(c.x-a.x)*(s.at.z-a.z))/det,v=((b.x-a.x)*(s.at.z-a.z)-(s.at.x-a.x)*(b.z-a.z))/det;
        if (u<-1e-4f || v<-1e-4f || u+v>1.0001f) continue;
        nearest=std::min(nearest,std::abs(a.y+u*(b.y-a.y)+v*(c.y-a.y)-s.at.y));
      }
    }
    worst=std::max(worst,nearest);
  });
  CHECK(counted>5000);
  CHECK(worst<.02f);
}

TEST_CASE("Plants: cuts, roads and buildings keep them out")
{
  Level level;
  level.Land({0,0,0},2);
  auto hole=MakeShapePreset(ShapePreset::Shaft);
  hole.id=level.layout.NewId();
  hole.pos={-10,0,-10};
  hole.primitives={hole.primitives.front()};
  hole.primitives[0].kind=PrimitiveKind::Box;
  hole.primitives[0].pos={0,0,0};
  hole.primitives[0].size={3,4,3};
  hole.mode=ShapeMode::Carve;
  level.layout.shapes.push_back(hole);
  auto road=MakeShapePreset(ShapePreset::SurfacePath);
  road.id=level.layout.NewId();
  road.pos={8,0,0};
  level.layout.shapes.push_back(road);
  Object house;
  house.id=level.scene.nextId++;
  house.shape=PrimitiveShape::Box;
  house.transform.position={-10,1,8};
  house.transform.scale={4,4,4};
  level.scene.objects.push_back(house);
  const auto ground=level.Grow();
  float inHole=0,onRoad=0,inHouse=0,open=1;
  Each(*ground,[&](const Spot& s) {
    const auto p=glm::vec2(s.at.x,s.at.z);
    const auto inside=[&](glm::vec2 c,glm::vec2 half) {return glm::all(glm::lessThan(glm::abs(p-c),half));};
    if (inside({-10,-10},{2.5f,2.5f})) inHole=std::max(inHole,s.share);
    if (inside({8,0},{.5f,4.f})) onRoad=std::max(onRoad,s.share);
    if (inside({-10,8},{1.8f,1.8f})) inHouse=std::max(inHouse,s.share);
    if (inside({0,-6},{2,2})) open=std::min(open,s.share);
  });
  CHECK(inHole==0);
  CHECK(onRoad==0);
  CHECK(inHouse==0);
  CHECK(open>.9f);
}

TEST_CASE("Plants: an edit leaves all others where they are, and undo brings the old ones back")
{
  Level level;
  level.Land({0,0,0},4);
  const auto before=level.Grow();
  const auto saved=level.layout;
  const auto made=level.places.Made();
  auto hole=MakeShapePreset(ShapePreset::Sphere);
  hole.id=level.layout.NewId();
  hole.mode=ShapeMode::Carve;
  hole.pos={24,0,24};
  level.layout.shapes.push_back(hole);
  const auto after=level.Grow();
  size_t kept=0,changed=0;
  for (const auto& p:before->pieces) {
    const bool same=std::find(after->pieces.begin(),after->pieces.end(),p)!=after->pieces.end();
    ++(same ? kept : changed);
    const glm::vec2 middle=.5f*glm::vec2(p->lo.x+p->hi.x,p->lo.z+p->hi.z);
    if (glm::distance(middle,{24,24})>2+PlantPlaces::reach+12+4) CHECK(same);
  }
  CHECK(changed>=1);
  CHECK(changed<=4);
  CHECK(kept>20);
  CHECK(level.places.Made()-made<=before->pieces.size()/2); // those on the chunks that were built again
  level.layout=saved;
  CHECK(Same(*before,*level.Grow()));
}

TEST_CASE("Plants: a dragged corner keeps the plants on the ground that did not change")
{
  Level level;
  auto& land=level.Land({0,0,0},3);
  std::map<std::pair<int,int>,uint32_t> old;
  const auto key=[](glm::vec3 p) {return std::pair{int(std::lround(p.x*4)),int(std::lround(p.z*4))};};
  Each(*level.Grow(),[&](const Spot& s) {if (s.share>.9f) old[key(s.at)]=uint32_t(s.share*255+.5f);});
  land.pathPoints[2]+=glm::vec3(6,0,6);
  int missing=0,near=0;
  std::set<std::pair<int,int>> now;
  Each(*level.Grow(),[&](const Spot& s) {if (s.share>.5f) now.insert(key(s.at));});
  for (const auto& [k,share]:old) {
    if (k.first>40 || k.second>40) continue; // near the corner anything may change
    ++near;
    missing+=!now.contains(k);
  }
  CHECK(near>5000);
  CHECK(missing==0);
  CHECK(now.size()>old.size());
}

TEST_CASE("Plants: they move with their land, and places for trees stay")
{
  Level level;
  auto& land=level.Land({0,0,0},4);
  land.terrain.plants.preset="Forest floor";
  const auto before=level.Grow();
  const auto trees=Trees(*before);
  REQUIRE(trees.size()>10);
  for (size_t i=0;i<trees.size();++i) for (size_t k=0;k<i;++k) CHECK(glm::distance(trees[i],trees[k])>1.5f);
  // Other grass on the same land is no reason for a tree to move.
  land.terrain.plants.height=1.4f;
  land.terrain.plants.flowers=0;
  CHECK(Trees(*level.Grow())==trees);
  // Whole chunks, so that the rock itself is the same.
  land.pos={16,0,0};
  const auto moved=Trees(*level.Grow());
  REQUIRE(moved.size()==trees.size());
  float worst=0;
  for (const auto& t:trees) {
    float nearest=1e30f;
    for (const auto& m:moved) nearest=std::min(nearest,glm::distance(m,t+glm::vec3(16,0,0)));
    worst=std::max(worst,nearest);
  }
  CHECK(worst<.05f);
}

TEST_CASE("Plants: each land has its own, a land that says nothing follows the level")
{
  Level level;
  level.Land({-20,0,0});
  auto& steppe=level.Land({20,0,0});
  steppe.terrain.plants.preset="Dry steppe";
  auto ground=level.Grow();
  REQUIRE(ground->lands.size()==3);
  CHECK(ground->lands[1].look==PlantCover{.preset="Meadow"}.Look());
  CHECK(ground->lands[2].look==PlantCover{.preset="Dry steppe"}.Look());
  steppe.terrain.plants.preset="None";
  ground=level.Grow();
  for (const auto& p:ground->pieces) CHECK(p->land!=2);
  CHECK_FALSE(ground->Empty());
  level.scene.render.plants.cover.preset.clear();
  CHECK(level.Grow()->Empty());
}

TEST_CASE("Plants: a level without them stays as it was, and with them the rock is not built again")
{
  Level level;
  auto& land=level.Land();
  level.scene.render.plants.cover={};
  CHECK(level.Grow()->Empty());
  const auto source=TerrainSource(land);
  const auto cooked=RegionCook::Revision(level.layout,{});
  land.terrain.plants.preset="Alpine";
  land.terrain.plants.amount=.5f;
  CHECK(TerrainSource(land)==source);
  CHECK(RegionCook::Revision(level.layout,{})==cooked);
  level.mesher.Update(level.layout);
  CHECK(level.mesher.Changed().empty());
  // Files from before there were plants.
  auto old=json(land);
  old["terrain"].erase("plants");
  CHECK(old.get<Shape>().terrain.plants==PlantCover{});
}

TEST_CASE("Plants: settings survive a file, and unknown presets grow nothing")
{
  PlantCover cover{.preset="Alpine",.amount=1.5f,.height=.7f,.flowers=2,.wild=-.2f,.dry=.4f,.steepest=30,.heights={-4,60},.seed=9};
  CHECK(json(cover).get<PlantCover>()==cover);
  CHECK(cover.Grows());
  cover.preset="Something from a newer Carver";
  CHECK_FALSE(cover.Grows());
  std::set<std::string> names;
  for (const auto& p:PlantPresets()) {
    CHECK(names.insert(p.name).second);
    CHECK(p.look.height>0);
    CHECK(PlantCover{.preset=p.name}.Look()==p.look);
  }
  CHECK(names.size()>=4);
}

TEST_CASE("Plants: they keep to a third of the free time, thin quickly and come back slowly")
{
  // A computer that needs 14 ms for the rest and 12 ms for all plants.
  PlantPace pace;
  const float rest=14,all=12;
  float smallest=1,before=1;
  int frames=0;
  for (;frames<400;++frames) {
    pace.Take(rest+all*pace.share,all*pace.share);
    CHECK(pace.share>=before*.9799f); // no step anybody sees
    before=pace.share;
    smallest=std::min(smallest,pace.share);
    if (pace.spent<=pace.allowed) break;
  }
  CHECK(frames<60);
  CHECK(all*pace.share<=PlantPace::Allowed(rest)*1.001f);
  // It settles.
  for (int k=0;k<500;++k) pace.Take(rest+all*pace.share,all*pace.share);
  const float settled=pace.share;
  for (int k=0;k<500;++k) pace.Take(rest+all*pace.share,all*pace.share);
  CHECK(pace.share==settled);
  CHECK(rest+all*pace.share<PlantPace::frame);
  // Enough time again: slower than it went.
  int back=0;
  while (pace.share<1 && back<5000) {pace.Take(4+2*pace.share,2*pace.share); ++back;}
  CHECK(back>5*frames);
  CHECK(pace.share==1);
  // Even a hopeless frame keeps some, and nonsense from a driver changes nothing.
  for (int k=0;k<1000;++k) pace.Take(80,30);
  CHECK(pace.share==PlantPace::least);
  pace.share=1;
  pace.Take(5,9);
  pace.Take(NAN,1);
  CHECK(pace.share==1);
}
