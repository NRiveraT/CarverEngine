// The culling rule of shaders/depth_pyramid.hlsli, compiled as it is and run on depth
// images made here. --check-culling runs the shaders themselves on a level.
#include <doctest/doctest.h>
#include <engine/gpu/DepthPyramid.h>
#include <engine/gpu/Renderer.h>
#include <algorithm>
#include <random>
#include <vector>

using namespace cave::pyramid;

namespace {
// The depth of a view: 1 at the near plane, 0 where nothing was drawn.
struct Picture {
  uint2 view;
  std::vector<float> depth;
  Picture(uint2 view,float everywhere):view(view),depth(size_t(view.x)*view.y,everywhere) {}
  float& At(uint x,uint y) {return depth[size_t(y)*view.x+x];}
  float At(uint x,uint y) const {return depth[size_t(y)*view.x+x];}
  void Fill(uint2 from,uint2 to,float z) {
    for (uint y=from.y;y<std::min(to.y,view.y);++y) for (uint x=from.x;x<std::min(to.x,view.x);++x) At(x,y)=z;
  }
};
// Each cell by its definition: the farthest pixel under it.
std::vector<float> Reduce(const Picture& picture)
{
  const uint2 view=picture.view;
  std::vector<float> cells(PyramidStart(view,PyramidLevels),1.f);
  for (uint level=0;level<PyramidLevels;++level) {
    const uint start=PyramidStart(view,level),pitch=PyramidSize(view,level).x,side=8u<<level;
    for (uint y=0;y<view.y;++y) for (uint x=0;x<view.x;++x) {
      float& cell=cells[start+y/side*pitch+x/side];
      cell=std::min(cell,picture.At(x,y));
    }
  }
  return cells;
}
// A box over the pixels from..to, both included.
BoxView Over(uint2 view,float2 from,float2 to,float nearest)
{
  BoxView box{};
  const float2 a=from/float2(view)*2.f-1.f,b=(to+1.f)/float2(view)*2.f-1.f;
  box.low={a.x,-b.y};
  box.high={b.x,-a.y};
  box.nearest=nearest;
  box.whole=true;
  return box;
}
const uint2 views[]={{1,1},{33,7},{640,360},{1280,720},{1367,771},{1919,1079},{2542,1372}};
constexpr float wall=.02f; // depth of what stands in front
}

TEST_CASE("Every level of the depth pyramid halves the one before and covers the view")
{
  for (const uint2 view:{uint2(1,1),uint2(8,8),uint2(9,8),uint2(320,180),uint2(1367,771),uint2(3840,2160),uint2(7680,4320)}) {
    uint cells=0;
    for (uint level=0;level<PyramidLevels;++level) {
      CAPTURE(level);
      const uint2 size=PyramidSize(view,level);
      CHECK(PyramidStart(view,level)==cells);
      // Every pixel has a cell, and no cell is without a pixel.
      const uint side=8u<<level;
      CHECK(size==(view+side-1u)/side);
      if (level) CHECK(size==(PyramidSize(view,level-1)+1u)/2u);
      cells+=size.x*size.y;
    }
    CHECK(PyramidStart(view,PyramidLevels)==cells);
  }
  // Under 0.7 MiB in 4K.
  CHECK(4*PyramidStart(uint2(3840,2160),PyramidLevels)<717000);
}

TEST_CASE("A box behind everything under it is hidden, at the edge of the screen and at any size")
{
  for (const uint2 view:views) {
    const Picture picture(view,wall);
    const auto cells=Reduce(picture);
    const float2 end=float2(view)-1.f,middle=glm::floor(end*.5f);
    const auto hidden=[&](float2 from,float2 to,float nearest=.5f*wall) {
      return BehindDepth({cells},view,Over(view,from,to,nearest));
    };
    CAPTURE(view.x);
    CAPTURE(view.y);
    CHECK(hidden(middle,middle));
    // On each edge and in each corner.
    CHECK(hidden(float2(0),float2(0)));
    CHECK(hidden(end,end));
    CHECK(hidden({0,middle.y},{4,middle.y}));
    CHECK(hidden({end.x-4,middle.y},{end.x,middle.y}));
    CHECK(hidden({middle.x,0},{middle.x,4}));
    CHECK(hidden({middle.x,end.y-4},{middle.x,end.y}));
    // Partly outside, where nobody can see it.
    CHECK(hidden(float2(-500),float2(3)));
    CHECK(hidden(end-3.f,end+500.f));
    // Larger than 160 pixels, up to more than the view.
    for (const float size:{161.f,200.f,400.f,900.f}) CHECK(hidden(middle-size*.5f,middle+size*.5f));
    CHECK(hidden(float2(0),end));
    CHECK(hidden(float2(-3000),end+3000.f));
    // The same places in front of the wall or in it stay.
    CHECK_FALSE(hidden(middle,middle,2*wall));
    CHECK_FALSE(hidden(middle,middle,wall));
    CHECK_FALSE(hidden(float2(0),float2(0),2*wall));
    CHECK_FALSE(hidden(end-3.f,end+500.f,2*wall));
    CHECK_FALSE(hidden(float2(-3000),end+3000.f,2*wall));
  }
}

TEST_CASE("A box that shows through a single pixel stays")
{
  std::mt19937 random(7);
  for (const uint2 view:{uint2(640,360),uint2(1367,771)}) for (int turn=0;turn<60;++turn) {
    Picture picture(view,wall);
    const uint2 hole(random()%view.x,random()%view.y);
    picture.At(hole.x,hole.y)=0;
    const auto cells=Reduce(picture);
    const float2 at(hole);
    for (const float reach:{0.f,3.f,40.f,170.f,2000.f}) {
      CHECK_FALSE(BehindDepth({cells},view,Over(view,at-reach,at+reach,.5f*wall)));
      // To one side of the hole.
      CHECK_FALSE(BehindDepth({cells},view,Over(view,at,at+reach,.5f*wall)));
      CHECK_FALSE(BehindDepth({cells},view,Over(view,at-reach,at,.5f*wall)));
    }
  }
}

TEST_CASE("The depth test never drops what a look at every pixel would show, and asks little")
{
  std::mt19937 random(11);
  const auto unit=[&] {return std::uniform_real_distribution<float>(0,1)(random);};
  int dropped=0,covered=0;
  for (const uint2 view:{uint2(640,360),uint2(1367,771),uint2(1001,511)}) for (int scene=0;scene<4;++scene) {
    Picture picture(view,0);
    for (int k=0;k<30;++k) {
      const float2 from=float2(unit(),unit())*float2(view),size=float2(unit(),unit())*500.f;
      picture.Fill(uint2(from),uint2(from+size),wall*(.5f+unit()));
    }
    const auto cells=Reduce(picture);
    for (int k=0;k<700;++k) {
      const float side=std::exp2(unit()*10.f);
      const float2 from=float2(unit(),unit())*(float2(view)+300.f)-150.f,to=from+float2(unit(),unit())*side;
      const auto box=Over(view,glm::floor(from),glm::floor(to),wall*(.3f+unit()));
      const glm::ivec2 a=glm::max(glm::ivec2(glm::floor(from)),0),b=glm::min(glm::ivec2(glm::floor(to)),glm::ivec2(view)-1);
      if (a.x>b.x || a.y>b.y) continue;
      float farthest=1;
      for (int y=a.y;y<=b.y;++y) for (int x=a.x;x<=b.x;++x) farthest=std::min(farthest,picture.At(uint(x),uint(y)));
      const bool behind=box.nearest<farthest;
      const PyramidCells asked{cells};
      const bool hidden=BehindDepth(asked,view,box);
      REQUIRE(asked.reads<=64);
      if (hidden) REQUIRE(behind);
      covered+=behind;
      dropped+=hidden;
      // It must drop a box when everything on the finest cells around it is nearer: those
      // within the pixel that it leaves around the box, for a larger box up to a third of
      // its length.
      const int length=std::max(b.x-a.x,b.y-a.y)+1;
      const auto farthestCell=[&](int around) {
        const int pitch=int(PyramidSize(view,0).x);
        const auto low=glm::max(a-around,0)/8,high=glm::min(b+around,glm::ivec2(view)-1)/8;
        float cell=1;
        for (int y=low.y;y<=high.y;++y) for (int x=low.x;x<=high.x;++x) cell=std::min(cell,cells[size_t(y*pitch+x)]);
        return cell;
      };
      if (box.nearest*1.01f<farthestCell(length<56 ? 3 : 4+length/3)) REQUIRE(hidden);
      if (box.nearest>=farthestCell(0)) REQUIRE_FALSE(hidden);
    }
  }
  MESSAGE(dropped," of ",covered," covered boxes dropped");
  CHECK(covered>800);
  CHECK(dropped>.9*covered);
  // Not even a box over a whole 4K view asks for much.
  const uint2 large(3840,2160);
  const auto cells=Reduce(Picture(large,wall));
  const PyramidCells asked{cells};
  CHECK(BehindDepth(asked,large,Over(large,float2(0),float2(large)-1.f,.5f*wall)));
  CHECK(asked.reads<=160);
}

TEST_CASE("Boxes of a level keep their place in front, behind and through the near plane")
{
  cave::Camera camera;
  camera.position={0,1.7f,0};
  const uint2 view(1367,771);
  const auto vp=camera.Projection(float(view.x)/view.y)*camera.View();
  const auto depth=[&](float metres) {
    const auto q=vp*float4(0,1.7f,-metres,1);
    return q.z/q.w;
  };
  // A wall across the view, 10 m ahead, with nothing drawn below the horizon on the right.
  Picture picture(view,depth(10));
  const auto closed=Reduce(picture);
  picture.Fill(uint2(900,500),view,0);
  const auto open=Reduce(picture);
  const auto kept=[&](const std::vector<float>& cells,float3 a,float3 b) {
    const auto box=SeeBox(vp,a,b);
    return !box.outside && (!box.whole || !BehindDepth({cells},view,box));
  };
  // Beyond the wall: small, as large as a house, and past the edge of the view.
  CHECK_FALSE(kept(closed,{-1,1,-22},{1,2,-20}));
  CHECK_FALSE(kept(closed,{-12,0,-40},{12,12,-20}));
  CHECK_FALSE(kept(closed,{-60,-5,-60},{0,8,-30}));
  CHECK_FALSE(kept(closed,{10,-5,-60},{90,8,-30}));
  CHECK_FALSE(kept(closed,{-400,-50,-400},{400,90,-30}));
  // Before it, through it, and through the near plane.
  CHECK(kept(closed,{-1,1,-6},{1,2,-5}));
  CHECK(kept(closed,{-1,1,-20},{1,2,-9}));
  CHECK(kept(closed,{-1,1,-20},{1,2,1}));
  CHECK(kept(closed,{-400,-50,-400},{400,90,400}));
  // Seen through the opening, even by a corner.
  CHECK(kept(open,{4,-6,-40},{20,0,-20}));
  CHECK(kept(open,{-400,-50,-400},{400,90,-30}));
  CHECK_FALSE(kept(open,{-20,0,-40},{-4,6,-20}));
  // Behind the eye, beside the view and past the far plane.
  CHECK_FALSE(kept(open,{-1,1,2},{1,2,4}));
  CHECK_FALSE(kept(open,{60,0,-12},{70,2,-10}));
  CHECK_FALSE(kept(open,{-1,1,-4000},{1,2,-3500}));
  // Broken bounds never remove anything.
  CHECK(kept(closed,float3(std::numeric_limits<float>::infinity()),float3(1)));
  CHECK(kept(closed,float3(std::numeric_limits<float>::quiet_NaN()),float3(1)));
}
