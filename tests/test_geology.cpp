#include <doctest/doctest.h>
#include <carver/WorldLighting.h>
#include <engine/scene/Scene.h>
#include <engine/gpu/RockShell.h>
#include <engine/gpu/ShadowChanges.h>
#include <engine/Paths.h>
#include <engine/scene/TextureDetail.h>
#include <limits>
#include <glm/gtc/packing.hpp>

using namespace cave;
using namespace cave::carver;

TEST_CASE("37G stone textures share bounded pages and wrap at integer offsets")
{
  MaterialLibrary library;
  for (auto preset:{Geology::Granite,Geology::Strata,Geology::Scree,Geology::Granite}) {
    auto& material=library.entries.emplace_back();
    material.name=std::to_string(library.entries.size());
    material.geology=preset;
    material.projection=Projection::Triplanar;
  }
  const auto pages=library.Pages();
  REQUIRE(pages->names.size()==9);
  CHECK(pages->errors.empty());
  CHECK(pages->pixels.size()==9*4*TexturePages::side*TexturePages::side);
  CHECK(library.Pages()==pages);
  for (int i=0;i<9;++i) {
    CHECK(pages->SampleRGBA(i,{.375f,.25f})==pages->SampleRGBA(i,{-1.625f,1.25f}));
    if (i%3!=2) {
      CHECK(pages->SampleRGBA(i,{0,0}).a==1.f);
      continue;
    }
    int low=255,high=0;
    constexpr size_t stride=TexturePages::side*TexturePages::side*4;
    for (size_t at=i*stride+3;at<(i+1)*stride;at+=4) {
      low=std::min(low,int(pages->pixels[at]));
      high=std::max(high,int(pages->pixels[at]));
    }
    CHECK(high-low>32);
    const auto m=library.Resolve(library.entries[i/3].name,{1,1,1},Projection::Triplanar,0,glm::mat4(1),*pages);
    DiffuseTerms terms;
    m.Evaluate(*pages,{.2f,0,.3f},{0,1,0},{},&terms);
    const auto packed=pages->SampleRGBA(i,{.2f,.3f});
    CHECK(terms.height==doctest::Approx(packed.a));
    CHECK(terms.ao==doctest::Approx(packed.r));
  }
  const auto restored=json(library).get<MaterialLibrary>();
  CHECK(restored.entries[1].geology==Geology::Strata);
  CHECK(restored.Pages()->hashes==pages->hashes);
  auto normal=TextureDetail::Read(pages->names[1],true);
  CHECK(normal.blocks.size()==TextureDetail::bytes);
  // The alpha endpoints of each BC3 block retain the height interval.
  const auto relief=TextureDetail::Read(pages->names[2],false);
  REQUIRE(relief.blocks.size()==TextureDetail::bytes);
  size_t varied=0;
  for (size_t i=0;i<relief.blocks.size();i+=16)
    varied+=relief.blocks[i]!=relief.blocks[i+1];
  CHECK(varied>0);
  auto& parent=library.entries[0];
  parent.assetId="stone";
  auto& child=library.entries[1];
  child.parentId=parent.assetId;
  CHECK(library.Effective(child).geology==Geology::Granite);
  child.SetOverride("geology",true);
  CHECK(library.Effective(child).geology==Geology::Strata);
}

TEST_CASE("37G cliffs are opt in, respect surface overrides and remain beneath snow")
{
  Scene scene;
  auto& library=scene.materials;
  CHECK_FALSE(library.ResolveCliff(*library.Pages()).Enabled());
  library.rock="Base";
  for (auto name:{"Base","Cliff","Snow"}) library.entries.emplace_back().name=name;
  library.entries[0].baseColor.rgb={.2f,.2f,.2f};
  library.entries[1].baseColor.rgb={.6f,.6f,.6f};
  library.entries[2].baseColor.rgb={.9f,.9f,.9f};
  library.cliff={true,"Cliff",42,18,.6f};
  ChunkMap chunks;
  auto& chunk=chunks[{0,0,0}];
  chunk.mesh.vertices={{{-1,0,-1},{1,0,0}},{{0,0,1},{1,0,0}},{{1,0,-1},{1,0,0}}};
  chunk.mesh.indices={0,1,2};
  auto sample=[&]() {
    WorldLighting world(scene,chunks);
    CHECK(world.Prepare());
    glm::vec3 n{},color{};
    float distance=3;
    CHECK(world.ClosestSurface({0,1,0},{0,-1,0},distance,n,color));
    return color.r;
  };
  CHECK(sample()==doctest::Approx(.6f));
  chunk.terrainSlots.push_back({0,3,"Base"});
  CHECK(sample()==doctest::Approx(.2f));
  chunk.terrainSlots.clear();
  library.snow={true,"Snow",-10,2,85,8};
  for(auto& vertex:chunk.mesh.vertices) vertex.normal=glm::normalize(glm::vec3(1,.33f,0));
  CHECK(sample()==doctest::Approx(.9f));
  const auto cliff=library.ResolveCliff(*library.Pages());
  const auto snow=library.ResolveSnow(*library.Pages());
  CHECK(TerrainWeights(cliff,snow,{1,20,3},-1).y==0);
  CHECK(TerrainWeights(cliff,snow,{1,20,3},1).x==0);
  library.cliff.slope=std::numeric_limits<float>::infinity();
  CHECK_FALSE(library.ResolveCliff(*library.Pages()).Enabled());
}

TEST_CASE("37G height transitions preserve endpoints and favor ridges over depressions")
{
  CHECK(TerrainBlendWeight(.5f,.2f,.8f,.75f)>.75f);
  CHECK(TerrainBlendWeight(.5f,.8f,.2f,.75f)<.25f);
  for (const float a:{0.f,.3f,1.f}) for(const float b:{0.f,.7f,1.f}) {
    CHECK(TerrainBlendWeight(0,a,b,1)==0);
    CHECK(TerrainBlendWeight(1,a,b,1)==1);
    float previous=0;
    for (int j=1;j<128;++j) {
      const float t=j/128.f;
      const float weight=TerrainBlendWeight(t,a,b,1);
      CHECK(weight>previous);
      CHECK(weight<1);
      CHECK(weight+TerrainBlendWeight(1-t,b,a,1)==doctest::Approx(1.f));
      CHECK(TerrainBlendWeight(t,a,b,0)==t);
      CHECK(TerrainBlendWeight(t,a,a,1)==t);
      previous=weight;
    }
  }
}

TEST_CASE("37G authored ORM height is optional and independent of opacity and occlusion")
{
  MaterialLibrary library;
  library.terrainContrast=.4f;
  auto& entry=library.entries.emplace_back();
  entry.ormMap="packed.png";
  entry.occlusionStrength=.75f;
  TexturePages pages;
  pages.names={"l:packed.png"};
  pages.pixels.resize(4*TexturePages::side*TexturePages::side,255);
  for (size_t i=0;i<pages.pixels.size();i+=4) {
    pages.pixels[i]=51;
    pages.pixels[i+3]=204;
  }
  for(bool enabled:{false,true}) {
    entry.ormHeight=enabled;
    const auto m=library.Resolve(entry.name,{1,1,1},Projection::Triplanar,0,glm::mat4(1),pages);
    DiffuseTerms terms;
    const auto sample=m.Evaluate(pages,{0,0,0},{0,1,0},{},&terms);
    CHECK(sample.covered);
    CHECK(terms.height==doctest::Approx(enabled?.8f:.5f));
    CHECK(terms.ao==doctest::Approx(.4f));
  }
  const auto restored=json(library).get<MaterialLibrary>();
  CHECK(restored.terrainContrast==.4f);
  CHECK(restored.entries[0].ormHeight);
}

TEST_CASE("Terrain lighting uses both packed layers at the actual hit and ignores legacy face assignments")
{
  Scene scene;
  auto& library=scene.materials;
  library.rock="Base";
  for (auto name:{"Base","A","B"}) library.entries.emplace_back().name=name;
  library.entries[0].baseColor.rgb={1,0,0};
  library.entries[1].baseColor.rgb={0,1,0};
  library.entries[2].baseColor.rgb={0,0,1};
  ChunkMap chunks;
  auto& chunk=chunks[{0,0,0}];
  chunk.palette.names={"A","B"};
  chunk.terrainSlots.push_back({0,3,"B"});
  chunk.mesh.vertices={{{1,0,0},{0,1,0},glm::packHalf2x16(glm::vec2(1,0))},
                       {{0,0,0},{0,1,0},0},
                       {{0,0,1},{0,1,0},glm::packHalf2x16(glm::vec2(0,1))}};
  chunk.mesh.indices={0,1,2};
  WorldLighting world(scene,chunks);
  REQUIRE(world.Prepare());
  glm::vec3 normal{},color{};
  float distance=3;
  REQUIRE(world.ClosestSurface({.25f,1,.5f},{0,-1,0},distance,normal,color));
  CHECK(color.r==doctest::Approx(.25f));
  CHECK(color.g==doctest::Approx(.25f));
  CHECK(color.b==doctest::Approx(.5f));
}

TEST_CASE("Rock relief uses an opaque triplanar height map and a bounded depth")
{
  MaterialLibrary library;
  auto& entry=library.entries.emplace_back();
  entry.name="Relief";
  entry.ormMap="rock.png";
  entry.ormHeight=true;
  TexturePages pages;
  pages.names={"l:rock.png"};
  const auto depth=[&](Projection projection=Projection::Triplanar) {
    return library.Resolve("Relief",{1,1,1},projection,0,glm::mat4(1),pages).params.emission.w;
  };
  CHECK(depth()==0);
  entry.reliefCm=7;
  CHECK(depth()==doctest::Approx(-.07f));
  CHECK(depth(Projection::Primitive)==0);
  CHECK(json(library).get<MaterialLibrary>().entries.front().reliefCm==7);
  entry.reliefCm=100;
  CHECK(depth()==doctest::Approx(-.12f));
  entry.alphaMask=true;
  CHECK(depth()==0);
  entry.alphaMask=false;
  entry.textureOpacity=true;
  CHECK(depth()==0);
  entry.textureOpacity=false;
  entry.opacity=.75f;
  CHECK(depth()==0);
  entry.opacity=1;
  entry.ormHeight=false;
  CHECK(depth()==0);
  entry.ormHeight=true;
  entry.ormMap="missing.png";
  CHECK(depth()==0);
}

namespace rock_math {
using std::min;
using std::max;
using std::clamp;
using glm::smoothstep;
#include "../shaders/rock_math.hlsli"
}

TEST_CASE("38C rock shadows stop at the lamp and ignore flat or receding relief")
{
  using namespace rock_math;
  const auto depth=.08f;
  CHECK(RockTraceReach(depth,.8f,.1f,.01f)==doctest::Approx(.01f));
  CHECK(RockTraceReach(depth,.8f,.1f,20.f)==doctest::Approx(.16f));
  CHECK(RockTraceReach(depth,.3f,.6f,20.f)==doctest::Approx(.04f));
  CHECK(RockTraceReach(depth,0,.5f,20.f)==0);
  for(float d:{.5f,.501f,.9f}) {
    const auto flat=RockBlockerSlope(depth,.5f,d,.025f);
    CHECK(RockHorizonVisibility(flat,.1f,1.f)==1);
  }
  const auto ridge=RockBlockerSlope(depth,.5f,.3f,.04f);
  CHECK(RockHorizonVisibility(ridge,.1f,1)==0);
  CHECK(RockHorizonVisibility(ridge,.1f,.5f)==doctest::Approx(.5f));
  CHECK(RockHorizonVisibility(ridge,.1f,0)==1);
  CHECK(RockHorizonVisibility(ridge,.8f,1)==1);
}

TEST_CASE("38C shadow maps refresh both vacated and newly displaced faces")
{
  RockShadowState a;
  a.shell.eyeLimit={0,0,0,.02f};
  CHECK(a.Near({11.f,-1,-1},{25.f,1,1}));
  CHECK_FALSE(a.Near({13.f,-1,-1},{25.f,1,1}));
  const uint64_t nearFace=uint64_t(1)<<51, old=nearFace|1, now=nearFace|4;
  CHECK(a.DirtyFaces(a,old,old)==0);
  CHECK(a.DirtyFaces(a,old,now)==5);
  auto b=a;
  ++b.generation;
  CHECK(b.DirtyFaces(a,old,now)==(old|now));
  b=a;
  ++b.cliffHash;
  CHECK(b.DirtyFaces(a,old,old)==old);
  b=a;
  b.shell.eyeLimit.y=.01f;
  CHECK(b.DirtyFaces(a,old,old)==old);
  CHECK(RockShadowState{}.DirtyFaces(a,old,0)==old);
}

TEST_CASE("38C Locker chamber light sees a displaced edge on both sides of a cube seam")
{
  const auto file=ProjectRoot()/"levels"/"DavyJonesLocker.scene.json";
  if(!std::filesystem::exists(file)) return;
  Scene scene;
  REQUIRE(LoadScene(file.string(),scene));
  auto it=std::find_if(scene.lights.begin(),scene.lights.end(),[](const auto& light) {
    return light.name=="Hub 2 / Vault wash" && light.type==LightType::Point && light.enabled && light.castShadows;
  });
  if(it==scene.lights.end()) return; // the level can be edited independently
  LocalShadows shadows;
  int first=shadows.Add(*it)-1;
  REQUIRE(first>=0);
  shadows.Place();
  auto& lib=scene.materials;
  auto pages=lib.Pages();
  REQUIRE(pages);
  auto base=lib.TerrainCoat(lib.rock,*pages);
  auto shell=RockShellUniforms::Make(it->position,base.params,lib.ResolveCliff(*pages),lib.ResolveSnow(*pages));
  if(!(shell.Pad()>0)) return;
  const auto seam=it->position+glm::vec3(1,0,1)*std::min(2.f,it->range*.25f);
  ShadowChanges bounds;
  bounds.IncludeBox(seam-shell.Pad(),seam+shell.Pad(),glm::mat4(1));
  CHECK(bounds.Touches(shadows.faces[first].projection));   // +X
  CHECK(bounds.Touches(shadows.faces[first+4].projection)); // +Z
  CHECK_FALSE(bounds.Touches(shadows.faces[first+1].projection));
  CHECK_FALSE(bounds.Touches(shadows.faces[first+5].projection));
}

TEST_CASE("Rock shell bounds cover both layers and grazing rays keep a finite material lookup")
{
  using namespace rock_math;
  MaterialParams base;
  CliffLayer cliff;
  CHECK(RockShellUniforms::Make({},base,cliff,{}).Pad()==0);
  base.emission.w=-.03f;
  base.layers.z=2;
  auto& rock=cliff.surface.params;
  rock.emission.w=-.08f;
  rock.layers.z=5;
  CHECK(RockShellUniforms::Make({},base,cliff,{}).Pad()==doctest::Approx(.0075f));
  cliff.limits={.2f,.7f,.4f,0};
  const auto shell=RockShellUniforms::Make({},base,cliff,{});
  REQUIRE(shell.Pad()==doctest::Approx(.02f));
  CHECK(shell.baseInfo.z==2);
  CHECK(shell.cliffInfo.z==5);
  // Streamed detail slots and missing textures cannot affect vertex positions.
  rock.layers.z=256;
  CHECK(RockShellUniforms::Layer(rock).x==0);
  rock.layers.z=-1;
  CHECK(RockShellUniforms::Layer(rock).x==0);
  CHECK(RockShellOffset(.02f,shell.Pad(),0,4)==shell.Pad());
  CHECK(RockShellOffset(-.02f,shell.Pad(),0,4)==-shell.Pad());
  CHECK(RockShellOffset(.02f,shell.Pad(),1,4)==0);
  CHECK(RockShellOffset(.02f,shell.Pad(),0,12)==0);
  // At 8 cm depth and facing 0.1 a convex fit used to discard solid
  // rock even when the neighbouring triangle kept that exact point.
  CHECK(RockRayLength(.08f,.1f)>0);
  CHECK(RockRayLength(.08f,0)==0);
  CHECK(RockRayLength(.08f,1)==doctest::Approx(.08f));
  for (int i=0;i<=128;++i) {
    const float w=float(i)/128;
    const float shift=glm::mix(-.5f*shell.baseInfo.x,.5f*shell.cliffInfo.x,w);
    CHECK(std::abs(RockShellOffset(shift,shell.Pad(),0,8))<=shell.Pad());
    const float travel=RockRayLength(.12f,w);
    CHECK(std::isfinite(travel));
    CHECK(travel>=0);
    CHECK(travel<=.24f);
  }
}
