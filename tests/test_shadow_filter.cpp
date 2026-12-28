// The filters of shaders/shadow_filter.hlsli and of sun_filter, sun_tint and lamp_filter.hlsli,
// compiled as they are and run on depth maps made from simple shapes.
#include <doctest/doctest.h>
#include <engine/gpu/LocalShadows.h>
#include <engine/gpu/SunLayout.h>
#include <glm/gtc/matrix_access.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <functional>
#include <random>
#include <vector>

namespace shadow_filter {
using float2=glm::vec2;
using float3=glm::vec3;
using float4=glm::vec4;
using float4x4=glm::mat4;
using glm::abs;
using glm::ceil;
using glm::clamp;
using glm::cos;
using glm::dot;
using glm::exp2;
using glm::floor;
using glm::log2;
using glm::max;
using glm::min;
using glm::sin;
using glm::sqrt;
using glm::step;
template<typename T> T lerp(T a,T b,float t) {return a+(b-a)*t;}

// A map made of shapes instead of texels: depth at the centre of a texel.
struct Scene {
  std::vector<glm::vec4> layers;                       // centre, metres per texel, bias
  float size=2048;
  std::function<float(int layer,glm::vec2 across)> depth;  // 0 nearest to the sun, 1 clear
} scene;
float4 SunLayer(int i) {return scene.layers[i];}
float4 ReadSunMap(float2 corner,int layer)
{
  const auto& l=scene.layers[layer];
  const auto at=[&](float dx,float dy) {
    const float2 texel=glm::clamp(corner+float2(dx,dy),float2(.5f),float2(scene.size-.5f))-.5f*scene.size;
    return scene.depth(layer,float2(l.x+texel.x*l.z,l.y-texel.y*l.z));
  };
  return {at(-.5f,.5f),at(.5f,.5f),at(.5f,-.5f),at(-.5f,-.5f)};
}
#include "../shaders/sun_filter.hlsli"

// The image of the coloured glass, made of shapes too: colour and depth, clear is 1.
struct Glass {
  float size=512;
  std::function<glm::vec4(int layer,glm::vec2 across)> at;
} glass;
float4 ReadPane(float2 texel)
{
  const int layer=texel.x>glass.size ? 0 : int(scene.layers.size())-1;
  const auto& l=scene.layers[layer];
  const float side=l.z*scene.size/glass.size;
  const float2 from=glm::floor(glm::mod(texel,glass.size))+.5f-.5f*glass.size;
  return glass.at(layer,float2(l.x+from.x*side,l.y-from.y*side));
}
#include "../shaders/sun_tint.hlsli"

// A lamp's atlas made of shapes: distance along a ray, or infinity.
struct Lamp {
  cave::Light light;
  cave::LocalShadows atlas;
  std::function<float(glm::vec3 direction)> distance;
  float Near() const {return std::min(.025f,light.range*.01f);}
} lamp;
float4 ReadLampMap(float2 corner)
{
  const auto at=[&](float dx,float dy) {
    const glm::vec2 p=corner+glm::vec2(dx,dy);
    for (const auto& f:lamp.atlas.faces) {
      const auto t=f.tile;
      if (t.z<=0 || p.x<t.x || p.y<t.y || p.x>t.x+t.z || p.y>t.y+t.z) continue;
      const float slope=.5f*t.w*t.z;
      const glm::vec2 ndc((p.x-t.x)/t.z*2-1,1-(p.y-t.y)/t.z*2);
      const glm::vec3 right(glm::row(f.projection,0)),up(glm::row(f.projection,1)),axis(glm::row(f.projection,3));
      const auto ray=axis+slope*slope*(right*ndc.x+up*ndc.y);
      const float along=lamp.distance(glm::normalize(ray))/glm::length(ray);
      const float n=lamp.Near(),e=lamp.light.range;
      return along>=e ? 1.f : std::clamp(e/(e-n)*(1-n/along),0.f,1.f);
    }
    return 1.f;
  };
  return {at(-.5f,.5f),at(.5f,.5f),at(.5f,-.5f),at(-.5f,-.5f)};
}
#include "../shaders/lamp_filter.hlsli"
}

using namespace shadow_filter;
namespace {
constexpr float span=100,texel=.0078125f;
constexpr float sunTangent=.004625f; // half of 0.53 degrees

// A floor with a flat plate above it, both seen along the light. The plate
// covers the side of an edge that "plate" says, "gap" metres nearer to the sun.
struct Floor {
  glm::vec3 normal{0,0,1};  // right, up, toward the sun
  float gap=2;
  std::function<bool(glm::vec2)> plate=[](glm::vec2) {return false;};

  float Depth(glm::vec2 p) const {return .5f+(normal.x*p.x+normal.y*p.y)/normal.z/span;}
  SunReceiver At(glm::vec2 p) const {return {glm::vec3(p,Depth(p)),normal,normal};}
  void Use(float metresPerTexel=texel) const {
    scene.layers={{0,0,metresPerTexel,.0005f}};
    scene.size=2048;
    scene.depth=[floor=*this](int,glm::vec2 p) {
      return floor.plate(p) ? .5f-floor.gap/span : floor.Depth(p);
    };
  }
};
SunMaps Maps(float widest=.1875f,float tangent=sunTangent)
{
  return {scene.size,int(scene.layers.size()),span,tangent,widest,.5f,cave::sun::FadeStart,cave::sun::FadeEnd};
}
float Seen(const Floor& floor,glm::vec2 p,glm::vec2 noise={.37f,.61f},int taps=16,SunMaps maps=Maps())
{
  return SunShadow(maps,floor.At(p),noise,taps).lit;
}

// What the old sun filter did: whole texels, compared where the read happens to fall.
float WholeTexels(const Floor& floor,glm::vec2 p,float radius)
{
  float lit=0;
  for (int i=0;i<16;++i) {
    const float a=2.4f*i,r=1.2247f*radius*std::sqrt((i+.5f)/16);
    const auto at=(glm::floor(p/texel+r*glm::vec2(std::cos(a),std::sin(a)))+.5f)*texel;
    lit+=floor.plate(at) ? 0.f : 1.f;
  }
  return lit/16;
}
glm::vec3 Facing(float degrees,float around)
{
  const float a=glm::radians(degrees),b=glm::radians(around);
  return {std::sin(a)*std::cos(b),std::sin(a)*std::sin(b),std::cos(a)};
}
}

TEST_CASE("Coloured light has even edges and a pane does not colour its own lit side")
{
  // Its image has a quarter of the texels per side. Compared texel by texel, a tilted
  // pane was half in front of its own depth and half behind it: stripes, and teeth
  // along every edge that does not follow the texels.
  const glm::vec3 red(.7f,.1f,.05f);
  const auto light=[&](const Floor& receiver,glm::vec2 p,float behind) {
    auto r=receiver.At(p);
    r.at.z+=behind/span;
    return LightThroughPanes(Maps(),SunPanes{glass.size,span/65535,0},r);
  };
  std::mt19937 random(5);
  std::uniform_real_distribution<float> spread(-1,1);
  constexpr float side=4*texel;
  for (const float tilt:{0.f,30.f,60.f,75.f}) for (const float around:{0.f,25.f,90.f}) for (const float turn:{0.f,20.f,45.f}) {
    Floor pane;
    pane.normal=Facing(tilt,around);
    pane.Use();
    scene.layers.push_back({0,0,8*texel,.004f});
    const glm::vec2 out(std::cos(glm::radians(turn)),std::sin(glm::radians(turn))),along(-out.y,out.x);
    glass.at=[=](int,glm::vec2 p) {
      // As the image stores it, rounded to 16 bits.
      return glm::dot(p,out)<0 ? glm::vec4(red,std::round(pane.Depth(p)*65535)/65535) : glm::vec4(1);
    };
    CAPTURE(tilt); CAPTURE(around); CAPTURE(turn);
    float own=1,off=0;
    for (int i=0;i<200;++i) {
      const auto p=(spread(random)-1.1f)*out+spread(random)*along;
      own=std::min(own,light(pane,p,0).y);
      off=std::max(off,glm::length(light(pane,p,.5f)-red));
      off=std::max(off,glm::length(AirThroughPanes(Maps(),SunPanes{glass.size,span/65535,0},pane.At(p).at+glm::vec3(0,0,.5f/span))-red));
    }
    CHECK(own==1);
    CHECK(off<1e-4f);

    // Straight across the edge in small steps, and nearly level along it.
    float before=0,most=0,low=1,high=0;
    for (int i=-192;i<=192;++i) {
      const float now=light(pane,i*side/64*out,.5f).y;
      if (i>-192) most=std::max(most,std::abs(now-before));
      before=now;
      const float edge=light(pane,i*side/16*along,.5f).y;
      low=std::min(low,edge);
      high=std::max(high,edge);
    }
    CHECK(before==1);
    CHECK(most<.02f);
    if (turn>0) CHECK(high-low<.15f);
  }
}

TEST_CASE("A shadow edge fades evenly while its receiver slides over the texels")
{
  // The steps between neighbouring receivers are the staircase people see. A
  // blur over the finished image cannot remove them, only a continuous filter can.
  for (const float gap:{.02f,.5f,2.f,8.f,30.f}) for (const float turn:{0.f,20.f,45.f}) {
    Floor floor;
    floor.normal=Facing(35,70);
    floor.gap=gap;
    const glm::vec2 out(std::cos(glm::radians(turn)),std::sin(glm::radians(turn)));
    floor.plate=[=](glm::vec2 p) {return glm::dot(p,out)<0;};
    floor.Use();
    constexpr float step=texel/64;
    float before=-1,most=0,old=0,last=-1;
    for (float x=-40*texel;x<40*texel;x+=step) {
      const auto p=out*x+glm::vec2(.0031f,.0017f);
      const float seen=Seen(floor,p);
      REQUIRE(seen>=0);
      REQUIRE(seen<=1);
      if (before>=0) most=std::max(most,std::abs(seen-before));
      before=seen;
      const float whole=WholeTexels(floor,p,1.5f);
      if (last>=0) old=std::max(old,std::abs(whole-last));
      last=whole;
    }
    CAPTURE(gap);
    CAPTURE(turn);
    CHECK(most<.03f);
    CHECK(old>.05f); // the measure does see the staircase
  }
}

TEST_CASE("A sharp shadow ends within half a texel of its blocker, and drifts there without a step")
{
  // Walk along a slanted edge. Its true line runs between texels that are either
  // covered or not, so half a texel is the best a map can do.
  for (const float turn:{0.f,7.f,20.f,33.f,45.f}) for (const float gap:{.05f,1.f}) {
    Floor floor;
    floor.gap=gap;
    const float a=glm::radians(turn);
    const glm::vec2 out(std::cos(a),std::sin(a)),along(-out.y,out.x);
    floor.plate=[=](glm::vec2 p) {return glm::dot(p,out)<0;};
    floor.Use();
    float before=1e9f;
    for (int i=0;i<600;++i) {
      const auto on=along*(float(i)*texel*.037f);
      float lo=-3*texel,hi=3*texel;
      REQUIRE(Seen(floor,on+out*lo)<.5f);
      REQUIRE(Seen(floor,on+out*hi)>.5f);
      for (int k=0;k<12;++k) (Seen(floor,on+out*(.5f*(lo+hi)))<.5f ? lo : hi)=.5f*(lo+hi);
      CAPTURE(turn);
      CAPTURE(gap);
      REQUIRE(std::abs(lo)<.55f*texel);
      if (before<1e9f) REQUIRE(std::abs(lo-before)<.05f*texel);
      before=lo;
    }
  }
}

TEST_CASE("A surface in the open never shades itself")
{
  std::mt19937 random(7);
  std::uniform_real_distribution<float> unit(0,1);
  for (const float tilt:{0.f,30.f,60.f,75.f,85.f,88.f}) for (const float width:{texel,.05f,.44f}) {
    Floor floor;
    floor.normal=Facing(tilt,360*unit(random));
    floor.Use(width);
    for (int i=0;i<200;++i) {
      const glm::vec2 p=200*width*glm::vec2(unit(random)-.5f,unit(random)-.5f);
      CAPTURE(tilt);
      CAPTURE(width);
      REQUIRE(Seen(floor,p,{unit(random),unit(random)})==1);
    }
  }
}

TEST_CASE("The sun's penumbra widens with the gap and is the same in every map")
{
  // Distance over which the light comes back, averaged over the noise.
  const auto width=[](float gap,float metres) {
    Floor floor;
    floor.gap=gap;
    floor.plate=[](glm::vec2 p) {return p.x<0;};
    floor.Use(metres);
    float low=0,high=0;
    for (int i=-600;i<600;++i) {
      const float x=i*.001f;
      float seen=0;
      for (int k=0;k<64;++k) seen+=Seen(floor,{x,.0021f*k},{(k%8+.5f)/8,(k/8+.5f)/8})/64;
      if (seen<.1f) low=x;
      if (seen<.9f) high=x;
    }
    return high-low;
  };
  // An even disc of radius r brightens from 10 to 90 % over about 1.37 r.
  for (const float gap:{8.f,16.f,32.f}) {
    CAPTURE(gap);
    CHECK(width(gap,texel)==doctest::Approx(1.37f*gap*sunTangent).epsilon(.2));
    CHECK(width(gap,2*texel)==doctest::Approx(width(gap,texel)).epsilon(.15));
  }
  // The bound is in metres too.
  CHECK(width(49,texel)==doctest::Approx(width(49,2*texel)).epsilon(.15));
  // A contact shadow stays as sharp as the map allows.
  CHECK(width(.05f,texel)<3.5f*texel);
}

TEST_CASE("Blockers and gaps thinner than a texel fade instead of flickering")
{
  Floor floor;
  floor.gap=1;
  floor.plate=[](glm::vec2 p) {return std::abs(p.x)<.6f*texel;};
  floor.Use();
  float lo=1,hi=0;
  for (int i=0;i<256;++i) {
    // Same place under the bar, at every phase against the texels.
    const float shift=i*texel/256;
    scene.layers[0].x=shift;
    const float seen=Seen(floor,{0,0});
    lo=std::min(lo,seen);
    hi=std::max(hi,seen);
  }
  CHECK(hi<.8f);
  CHECK(lo>.2f);
}

TEST_CASE("Depth that says nothing leaves a surface lit, and clear depth beside a wall is no light")
{
  Floor floor;
  floor.Use();
  scene.depth=[](int,glm::vec2) {return 1.f;};
  CHECK(Seen(floor,{0,0})==1); // it casts nothing itself
  // Inside a shell of no thickness, at its outline: half of the map is empty.
  scene.depth=[](int,glm::vec2 p) {return p.x<.001f ? .4f : 1.f;};
  CHECK(Seen(floor,{0,0})==0);
  // Glass, or a floor set to cast nothing, is not in the map. There the same place is
  // the edge of a shadow, and it ends as softly as over a floor that is.
  Floor under;
  under.gap=10;
  under.plate=[](glm::vec2 p) {return p.x<.001f;};
  for (float x=-.3f;x<.3f;x+=.0037f) {
    under.Use();
    const float with=Seen(under,{x,.002f});
    scene.depth=[&](int,glm::vec2 p) {return under.plate(p) ? .5f-under.gap/span : 1.f;};
    const auto without=SunShadow(Maps(),under.At({x,.002f}),{.37f,.61f},16);
    CAPTURE(x);
    CHECK(without.open==doctest::Approx(with).epsilon(.001));
    CHECK(without.lit==(with<1 ? 0 : 1));
  }
}

TEST_CASE("A simplified copy of a surface does not lie in the shadow of the surface it stands for")
{
  // The maps hold the full surface. From a distance the camera draws a simplified copy, which may lie
  // anywhere within its error of it. Below it, it is behind the surface as the sun sees it.
  Floor floor;
  floor.gap=6;
  for (const float turn:{0.f,.3f,.8f,1.2f,1.45f}) for (const float around:{0.f,1.f,2.5f,4.f}) for (const float metres:{texel,16*texel}) {
    floor.normal={std::sin(turn)*std::cos(around),std::sin(turn)*std::sin(around),std::cos(turn)};
    for (const float off:{-.35f,-.1f,0.f,.1f,.35f}) {
      CAPTURE(turn); CAPTURE(around); CAPTURE(metres); CAPTURE(off);
      auto copy=floor.At({0,0});
      copy.at+=glm::vec3(floor.normal.x,floor.normal.y,-floor.normal.z/span)*off;
      floor.plate=[](glm::vec2) {return false;};
      floor.Use(metres);
      if (off<-.3f) CHECK(SunShadow(Maps(),copy,{.37f,.61f},16).lit<.01f);
      copy.slack=.35f;
      CHECK(SunShadow(Maps(),copy,{.37f,.61f},16).lit>.99f);
      // What really stands in the light still shades it.
      floor.plate=[](glm::vec2) {return true;};
      floor.Use(metres);
      CHECK(SunShadow(Maps(),copy,{.37f,.61f},16).lit<.01f);
    }
  }
}

TEST_CASE("Neighbouring maps blend without a seam, and past the last one the sun shines")
{
  Floor floor;
  floor.gap=4;
  floor.plate=[](glm::vec2 p) {return p.y<0;};
  floor.Use();
  scene.layers={{.21f,-.13f,texel,.0005f},{.4f,.3f,2.2f*texel,.0005f},{3,-2,8*texel,.0005f}};
  float before=-1;
  for (float x=0;x<60;x+=.004f) {
    const float seen=Seen(floor,{x,.003f});
    if (before>=0) {
      CAPTURE(x);
      REQUIRE(std::abs(seen-before)<.12f);
    }
    before=seen;
  }
  floor.plate=[](glm::vec2) {return true;};
  floor.Use();
  CHECK(Seen(floor,{0,0})==0);
  CHECK(Seen(floor,{8.1f,0})==1);
}

TEST_CASE("Shadow noise stays on the surface and changes from pixel to pixel")
{
  const glm::vec3 up(0,1,0),p(3.2f,1,-7.4f);
  CHECK(ShadowNoise(p,up,.004f)==ShadowNoise(p+glm::vec3(0,5,0),up,.004f));
  CHECK(ShadowNoise(p,up,.004f)==ShadowNoise(p,up,.0045f)); // zooming a little keeps the cells
  // Every 4x4 cells hold levels across the whole range.
  float lo=1,hi=0,jump=0;
  for (int y=0;y<4;++y) for (int x=0;x<4;++x) {
    const auto n=ShadowNoise(p+glm::vec3(x*.00390625f,0,y*.00390625f),up,.0039f);
    CHECK(n.x>=0);
    CHECK(n.x<1);
    CHECK(n.y>=0);
    CHECK(n.y<1);
    lo=std::min(lo,n.x);
    hi=std::max(hi,n.x);
    jump=std::max(jump,std::abs(n.x-n.y));
  }
  CHECK(lo<.15f);
  CHECK(hi>.85f);
  CHECK(jump>.3f);
  // Far from the origin the pattern must not collapse.
  const auto away=ShadowNoise(p+glm::vec3(3000,0,-2000),up,.004f);
  CHECK(away!=ShadowNoise(p+glm::vec3(3000.0079f,0,-2000),up,.004f));
}

// ---------------------------------------------------------------------------
// Where the maps lie
// ---------------------------------------------------------------------------
namespace {
cave::sun::Box Level(float half,float height=30) {return {{-half,-.6f*half,-height/2},{half,.6f*half,height/2}};}
}

TEST_CASE("Sun maps grow evenly from the camera to the whole level")
{
  using namespace cave::sun;
  for (const float half:{3.f,9.f,14.f,60.f,200.f,450.f,4000.f}) for (const float tangent:{0.f,sunTangent,.0142f,.0437f}) {
    CAPTURE(half);
    CAPTURE(tangent);
    const auto l=Place({},Level(half),{1,2},tangent,2048);
    REQUIRE(l.count>=1);
    REQUIRE(l.count<=Most);
    CHECK(l.layers[0].half>=Finest);
    if (l.count>1) CHECK(l.layers[0].half<=Coarsest);
    CHECK(l.layers[l.count-1].half>=half);
    CHECK(l.widest<=Penumbra*l.layers[0].half+1e-5f);
    for (int i=1;i<l.count;++i) {
      const float ratio=l.layers[i].half/l.layers[i-1].half;
      CHECK(ratio>1.3f);
      if (half<=450) CHECK(ratio<2.9f);
      CHECK(ratio==doctest::Approx(l.layers[1].half/l.layers[0].half).epsilon(.001));
    }
  }
}

TEST_CASE("Whatever the camera does, sun reads stay on the drawn part of a map")
{
  using namespace cave::sun;
  std::mt19937 random(3);
  std::uniform_real_distribution<float> unit(-1,1);
  for (const uint32_t size:{1024u,1536u,2048u}) for (const float half:{20.f,120.f,450.f}) {
    const auto level=Level(half);
    Layout kept;
    glm::vec2 eye(0);
    for (int frame=0;frame<400;++frame) {
      eye+=.6f*glm::vec2(unit(random),unit(random));
      if (frame%97==0) eye=.9f*half*glm::vec2(unit(random),.6f*unit(random));
      const auto l=Place(kept,level,eye,sunTangent,size);
      for (int i=0;i<l.count;++i) {
        const auto& layer=l.layers[i];
        const float reach=Reach(layer.half,l.widest,size);
        for (int k=0;k<2;++k) {
          CAPTURE(size);
          CAPTURE(half);
          CAPTURE(i);
          // The farthest receiver a clip map serves, and its filter, are inside it.
          if (i<l.count-1) REQUIRE(std::abs(eye[k]-layer.centre[k])+FadeEnd*layer.half+reach<=layer.half*1.0001f);
          // The nearest receiver the map serves never reads the hole.
          if (i && layer.hole>0) REQUIRE(FadeStart*l.layers[i-1].half-std::abs(eye[k]-layer.anchor[k])-reach>=layer.hole*.9999f);
        }
        if (i==l.count-1) continue;
        // Whole texels between any two places of a map.
        const auto texels=layer.centre*(float(size)/(2*layer.half));
        REQUIRE(glm::length(texels-glm::round(texels))<.02f);
      }
      kept=l;
    }
  }
}

TEST_CASE("A sun map stays where it is until the camera leaves the middle of it")
{
  using namespace cave::sun;
  const auto level=Level(450);
  auto l=Place({},level,{0,0},sunTangent,2048);
  int moves=0;
  for (float x=0;x<8;x+=.02f) {
    const auto next=Place(l,level,{x,0},sunTangent,2048);
    moves+=next.layers[0].centre!=l.layers[0].centre;
    l=next;
  }
  CHECK(moves<=16);  // half a metre at a time, not every frame
  // Standing on the border between two blocks must not swap them back and forth.
  l=Place({},level,{.24f,0},sunTangent,2048);
  for (int i=0;i<50;++i) {
    const auto next=Place(l,level,{i%2 ? .26f : .24f,0},sunTangent,2048);
    CHECK(next.layers[0]==l.layers[0]);
    l=next;
  }
}

TEST_CASE("Only maps that can show a caster need it")
{
  using namespace cave::sun;
  const auto l=Place({},Level(450),{0,0},sunTangent,2048);
  REQUIRE(l.count==Most);
  const auto body=[](float x,float y) {return Box{{x-.5f,y-.5f,0},{x+.5f,y+.5f,2}};};
  // The player stands beside the camera.
  CHECK(l.layers[0].Needs(body(1,1)));
  for (int i=1;i<l.count;++i) CHECK_FALSE(l.layers[i].Needs(body(1,1)));
  // A distant body is only in the large maps, but in every one of them that is read there.
  CHECK_FALSE(l.layers[0].Needs(body(300,0)));
  CHECK(l.layers[l.count-1].Needs(body(300,0)));
  // Bodies across a border are in both.
  const float edge=.88f*l.layers[0].half;
  CHECK(l.layers[0].Needs(body(edge,0)));
  CHECK(l.layers[1].Needs(body(edge,0)));
  // Something larger than the hole always counts.
  CHECK(l.layers[1].Needs({{-50,-50,0},{50,50,1}}));
}

TEST_CASE("The fit follows the level but not every step of a body in it")
{
  using namespace cave::sun;
  const auto level=Level(100);
  auto fit=Fit({},level);
  CHECK(fit.Holds(level));
  auto grown=level;
  grown.hi.x+=2;
  CHECK(Fit(fit,grown)==fit);
  grown.hi.x+=20;
  const auto next=Fit(fit,grown);
  CHECK(next.Holds(grown));
  CHECK_FALSE(next==fit);
  // A level swapped for a much smaller one gets its texels back.
  CHECK(Fit(fit,Level(20)).hi.x<30);
  // Falling out of the world costs a handful of fits, not one per frame.
  int fits=0;
  auto kept=fit;
  auto casters=level;
  for (int i=0;i<2000;++i) {
    casters.lo.z-=1;
    const auto now=Fit(kept,casters);
    fits+=!(now==kept);
    kept=now;
  }
  CHECK(fits<100);
}

TEST_CASE("Light axes are a rotation for every sun")
{
  for (const glm::vec3 sun:{glm::vec3(0,1,0),glm::vec3(0,-1,0),glm::vec3(.3f,.9f,-.2f),glm::vec3(1,0,0),glm::vec3(.01f,.999f,.01f)}) {
    const auto axes=cave::sun::Axes(glm::normalize(sun));
    CHECK(glm::length(axes*glm::normalize(sun)-glm::vec3(0,0,1))<1e-5f);
    CHECK(glm::determinant(axes)==doctest::Approx(1).epsilon(1e-4));
    const auto same=glm::mat3(glm::lookAtRH(glm::vec3(0),-glm::normalize(sun),
                                            std::abs(glm::normalize(sun).y)>.99f ? glm::vec3(0,0,1) : glm::vec3(0,1,0)));
    for (int i=0;i<3;++i) CHECK(glm::length(axes[i]-same[i])<1e-5f);
  }
}

// ---------------------------------------------------------------------------
// Lamps
// ---------------------------------------------------------------------------
namespace {
// A room around the lamp with a plate hanging in it. Both are planes.
struct Room {
  glm::vec3 lamp{.3f,2.6f,-.4f};
  float range=12;
  float height=2.6f;                 // of the lamp over the floor
  glm::vec3 normal{0,1,0};           // of the floor
  float plate=1;                     // how far the plate is over the floor along the normal, 0 none
  std::function<bool(glm::vec3)> covers=[](glm::vec3) {return true;};

  void Use(bool spot=false,float radius=.05f,float width=256) const {
    auto& l=shadow_filter::lamp;
    l.light={};
    l.light.enabled=l.light.castShadows=true;
    l.light.intensity=1;
    l.light.range=range;
    l.light.position=lamp;
    l.light.emitterRadius=radius;
    l.light.type=spot ? cave::LightType::Spot : cave::LightType::Point;
    l.light.spotAngleDeg=80;
    l.light.rotationDeg={-90,0,0};
    l.atlas={};
    l.atlas.cells=256;
    REQUIRE(l.atlas.Add(l.light,width)==1);
    l.atlas.Place();
    REQUIRE(l.atlas.faces[0].tile.z==width);
    l.distance=[room=*this](glm::vec3 d) {
      const float down=-glm::dot(d,room.normal);
      if (down<=0) return 1e6f;
      const float hit=(room.height-room.plate)/down;
      return room.plate>0 && room.covers(room.lamp+d*hit) ? hit : room.height/down;
    };
  }
  glm::vec3 OnFloor(float x,float z) const {
    const auto t=glm::normalize(glm::cross(normal,glm::vec3(.1f,.2f,1)));
    return lamp-normal*height+t*x+glm::cross(t,normal)*z;
  }
};
float LampSeen(const Room& room,glm::vec3 p,glm::vec2 noise={.37f,.61f},int taps=16)
{
  const auto& l=lamp.light;
  const bool cube=l.type==cave::LightType::Point;
  auto relative=p-l.position;
  const auto pick=[&](glm::vec3 v) {
    if (!cube) return 0;
    const auto a=glm::abs(v);
    if (a.x>=a.y && a.x>=a.z) return v.x>=0 ? 0 : 1;
    if (a.y>=a.z) return v.y>=0 ? 2 : 3;
    return v.z>=0 ? 4 : 5;
  };
  const float texel=lamp.atlas.faces[pick(relative)].tile.w;
  const float cosine=glm::dot(-glm::normalize(relative),room.normal);
  relative+=room.normal*std::min(.05f,texel*glm::length(relative)*std::sqrt(std::max(0.f,1-cosine*cosine)));
  LampReceiver r{glm::normalize(relative),room.normal,glm::length(relative),glm::dot(relative,room.normal)};
  const auto& face=lamp.atlas.faces[pick(relative)];
  const float slope=face.tile.w*face.tile.z*.5f;
  const auto up=std::abs(r.direction.y)<.999f ? glm::vec3(0,1,0) : glm::vec3(1,0,0);
  const auto right=glm::normalize(glm::cross(up,r.direction)),vertical=glm::cross(r.direction,right);
  const auto here=MapLampFace(r,face.projection,face.tile,slope,right,vertical);
  auto over=here;
  if (cube) {
    const auto a=glm::abs(r.direction);
    const float most=std::max(a.x,std::max(a.y,a.z));
    const auto& next=lamp.atlas.faces[pick(r.direction*glm::vec3(glm::lessThan(a,glm::vec3(most))))];
    over=MapLampFace(r,next.projection,next.tile,slope,right,vertical);
  }
  const auto map=MakeLampMap(here,over,cube,face.tile.z,texel,r.away,l.emitterRadius,lamp.Near(),l.range,1.f/16777216);
  return LampShadow(map,noise,taps).lit;
}
}

TEST_CASE("A lamp's shadow edge fades evenly over texels and cube edges")
{
  for (const float width:{256.f,1024.f}) for (const bool spot:{false,true}) for (const float radius:{0.f,.03f,.12f}) for (const float plate:{.05f,.6f,1.6f}) {
    Room room;
    room.normal=glm::normalize(glm::vec3(.12f,1,-.2f));
    room.plate=plate;
    // The plate's edge runs under the lamp and out through the cube's edges.
    room.covers=[&room](glm::vec3 p) {return glm::dot(p-room.lamp,glm::vec3(.8f,.1f,.6f))<.35f;};
    room.Use(spot,radius,width);
    const float metres=2.7f*lamp.atlas.faces[0].tile.w;
    float before=-1,most=0;
    int lit=0,dark=0;
    for (float x=-1.5f;x<1.9f;x+=metres/50) {
      const float seen=LampSeen(room,room.OnFloor(x,.7f*x));
      REQUIRE(seen>=0);
      REQUIRE(seen<=1);
      if (before>=0) most=std::max(most,std::abs(seen-before));
      before=seen;
      lit+=seen==1;
      dark+=seen==0;
    }
    CAPTURE(width);
    CAPTURE(spot);
    CAPTURE(radius);
    CAPTURE(plate);
    CHECK(lit>100);
    CHECK(dark>100);
    CHECK(most<.06f);
  }
}

TEST_CASE("Nothing in an open room is shaded by itself, at any angle and across every cube edge")
{
  std::mt19937 random(11);
  std::uniform_real_distribution<float> unit(0,1);
  for (int k=0;k<40;++k) {
    Room room;
    room.plate=0;
    room.normal=glm::normalize(glm::vec3(unit(random)-.5f,unit(random)-.5f,unit(random)-.5f));
    room.height=.2f+3*unit(random);
    room.Use(false,.05f,k%2 ? 1024.f : 256.f);
    for (int i=0;i<200;++i) {
      const auto p=room.OnFloor(16*(unit(random)-.5f),16*(unit(random)-.5f));
      if (glm::length(p-room.lamp)>.9f*room.range) continue;
      CAPTURE(k);
      CAPTURE(i);
      REQUIRE(LampSeen(room,p,{unit(random),unit(random)})==1);
    }
  }
}

TEST_CASE("A lamp's penumbra follows its size and the blocker's distance")
{
  const auto width=[](float radius,float plate,bool spot,float texels) {
    Room room;
    room.plate=plate;
    room.covers=[&room](glm::vec3 p) {return p.x<room.lamp.x;};
    room.Use(spot,radius,texels);
    float low=-1,high=-1;
    for (int i=-700;i<700;++i) {
      const float x=i*.0005f;
      float seen=0;
      const auto p=room.lamp+glm::vec3(x,-room.height,.21f);
      for (int k=0;k<64;++k) seen+=LampSeen(room,p,{(k%8+.5f)/8,(k/8+.5f)/8})/64;
      if (seen<.1f) low=x;
      if (seen<.9f) high=x;
    }
    return high-low;
  };
  // Similar triangles: emitter radius times plate-to-floor over lamp-to-plate.
  const auto exact=[](float radius,float plate) {return 1.37f*radius*plate/(2.6f-plate);};
  for (const float texels:{256.f,1024.f}) {
    CAPTURE(texels);
    CHECK(width(.1f,1,true,texels)==doctest::Approx(exact(.1f,1)).epsilon(.2));
    CHECK(width(.05f,1.6f,true,texels)==doctest::Approx(exact(.05f,1.6f)).epsilon(.2));
    CHECK(width(.1f,1,false,texels)==doctest::Approx(exact(.1f,1)).epsilon(.25));
    CHECK(width(.1f,.02f,true,texels)<3.5f*2.6f*lamp.atlas.faces[0].tile.w);
  }
}
