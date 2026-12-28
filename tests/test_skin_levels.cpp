#include <doctest/doctest.h>
#include <engine/scene/SkinLevels.h>
#include <glm/gtc/matrix_transform.hpp>
#include <cstring>

using namespace cave;

namespace {
// An arm: a round tube of two materials along X with a joint in the middle.
Skeleton Arm(std::vector<uint32_t>& indices,std::vector<uint32_t>& counts)
{
  Skeleton rig;
  rig.nodes.resize(2);
  rig.nodes[0].name="upper";
  rig.nodes[1].name="lower";
  rig.nodes[1].parent=0;
  rig.nodes[1].local=glm::translate(glm::mat4(1),{.5f,0,0});
  rig.joints={{0,glm::mat4(1)},{1,glm::translate(glm::mat4(1),{-.5f,0,0})}};
  const int rings=80,around=24;
  for (int r=0;r<=rings;++r) for (int a=0;a<around;++a) {
    const float x=float(r)/rings,turn=6.2831853f*a/around;
    const glm::vec3 out(0,std::cos(turn),std::sin(turn));
    rig.source.push_back({glm::vec3(x,0,0)+.05f*out,out,0});
    const float w=glm::smoothstep(.4f,.6f,x);
    Skeleton::Influence f;
    f.joint[1]=1;
    f.weight[0]=uint16_t(65535*(1-w));
    f.weight[1]=uint16_t(65535-f.weight[0]);
    rig.influences.push_back(f);
  }
  for (int r=0;r<rings;++r) {
    for (int a=0;a<around;++a) {
      const uint32_t i=r*around+a,j=r*around+(a+1)%around;
      for (auto k:{i,j,i+around,j,j+around,i+around}) indices.push_back(k);
    }
    if (r+1==rings/2 || r+1==rings) counts.push_back(uint32_t(indices.size())-(counts.empty()?0:counts[0]));
  }
  return rig;
}
}

TEST_CASE("simpler copies of a body keep its points, bones and materials")
{
  std::vector<uint32_t> indices,counts;
  const auto rig=Arm(indices,counts);
  const auto levels=MakeSkinLevels(rig,indices,counts);
  REQUIRE(levels.size()>2);
  CHECK(levels[0].error==0);
  size_t before=indices.size();
  for (size_t l=1;l<levels.size();++l) {
    const auto& level=levels[l];
    CHECK(level.error>levels[l-1].error);
    CHECK(level.indices.size()<before);
    before=level.indices.size();
    REQUIRE(level.counts.size()==counts.size());
    CHECK(level.counts[0]+level.counts[1]==level.indices.size());
    CHECK(level.points.size()==level.influences.size());
    for (auto i:level.indices) CHECK(i<level.points.size());
    // Every point is one of the body, with the bones it had there.
    bool same=true;
    for (size_t i=0;i<level.points.size();++i) {
      bool found=false;
      for (size_t k=0;k<rig.source.size() && !found;++k)
        found=rig.source[k].position==level.points[i].position && !std::memcmp(&rig.influences[k],&level.influences[i],16);
      same&=found;
    }
    CHECK(same);
  }
}

TEST_CASE("the level of a body follows its size on the screen and does not flicker")
{
  std::vector<SkinLevel> levels(3);
  levels[1].error=.005f;
  levels[2].error=.02f;
  CHECK(PickLevel(levels,1000)==0);
  CHECK(PickLevel(levels,140)==1);
  CHECK(PickLevel(levels,20)==2);
  // Between "surely good enough" and "a whole pixel wrong" it stays what it is.
  CHECK(PickLevel(levels,170,0)==0);
  CHECK(PickLevel(levels,170,1)==1);
  CHECK(PickLevel(levels,250,1)==0);
}

TEST_CASE("the box of a posed body holds every point and is not much larger")
{
  std::vector<uint32_t> indices,counts;
  const auto rig=Arm(indices,counts);
  const auto boxes=JointBoxes(rig);
  std::vector<glm::mat4> local{glm::mat4(1),rig.nodes[1].local*glm::rotate(glm::mat4(1),1.4f,glm::vec3(0,0,1))},palette;
  REQUIRE(rig.Palette(local,palette));
  glm::vec3 lo,hi;
  REQUIRE(PosedBounds(rig,boxes,palette,lo,hi));
  std::vector<Vertex> posed;
  REQUIRE(rig.Apply(palette,posed));
  glm::vec3 least(1e30f),most(-1e30f);
  for (const auto& v:posed) {least=glm::min(least,v.position);most=glm::max(most,v.position);}
  CHECK(glm::all(glm::lessThanEqual(lo,least+1e-5f)));
  CHECK(glm::all(glm::greaterThanEqual(hi,most-1e-5f)));
  CHECK(glm::all(glm::lessThan(least-lo,glm::vec3(.15f))));
  CHECK(glm::all(glm::lessThan(hi-most,glm::vec3(.15f))));
}
