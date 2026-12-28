#include <doctest/doctest.h>
#include <carver/CaveMesh.h>
#include <carver/DualContour.h>
#include <carver/RockSet.h>
#include <carver/SculptField.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cstdio>
#include <map>
#include <random>

using namespace cave::carver;

namespace {
using Point=std::array<float,3>;
Point At(glm::vec3 p) { return {p.x,p.y,p.z}; }

// A block of land whose sides follow no axis of the grid.
Layout Block(float edges,float skirt=0,float voxel=.25f)
{
  auto level=NewWorld();
  level.params.voxelSize=voxel;
  auto land=MakeShapePreset(ShapePreset::Landmass);
  land.id=level.NewId();
  land.pos={.37f,.11f,-.23f};
  land.rotationDeg={0,17,0};
  land.pathPoints={{-6,0,-4},{6,0,-4},{6,0,1},{2,0,5},{-6,0,5}};
  land.terrain.depth=4;
  land.terrain.skirt=skirt;
  land.terrain.noise=0;
  land.exact=true;
  land.blend=edges;
  level.shapes.push_back(land);
  return level;
}

struct Surface {
  size_t triangles=0, open=0, crossed=0, pieces=0;
  std::vector<std::pair<glm::vec3,glm::vec3>> creases; // edges of the mesh where it turns by more than 30 degrees
  std::vector<std::pair<glm::vec3,glm::vec3>> thin;    // edges of triangles too thin to tell
};
Surface Read(const ChunkMap& chunks)
{
  Surface out;
  std::map<std::pair<Point,Point>,std::pair<int,glm::vec3>> edges;
  std::map<Point,Point> joined; // each corner with another of the same piece
  const auto piece=[&](Point p) {
    while (true) {
      const auto next=joined.try_emplace(p,p).first->second;
      if (next==p) return p;
      p=joined[p]=joined[next];
    }
  };
  for (const auto& [key,chunk]:chunks) {
    const auto& m=chunk.mesh;
    out.triangles+=m.indices.size()/3;
    for (size_t t=0;t<m.indices.size();t+=3) {
      glm::vec3 p[3];
      for (int i=0;i<3;++i) p[i]=m.vertices[m.indices[t+i]].position;
      for (int i=1;i<3;++i) joined[piece(At(p[i]))]=piece(At(p[0]));
      const auto wide=glm::cross(p[1]-p[0],p[2]-p[0]);
      const float longest=std::max({glm::distance(p[0],p[1]),glm::distance(p[1],p[2]),glm::distance(p[2],p[0])});
      // A triangle of less than a tenth of a millimetre between two others has no direction that could be seen.
      const auto n=glm::length(wide)<1e-4f*longest ? glm::vec3(0) : glm::normalize(wide);
      for (int i=0;i<3;++i) {
        auto& edge=edges[{At(p[i]),At(p[(i+1)%3])}];
        ++edge.first;
        edge.second=n;
      }
    }
  }
  for (const auto& [p,to]:joined) out.pieces+=p==to;
  for (const auto& [ends,edge]:edges) {
    if (edge.first!=1) ++out.crossed;
    const auto back=edges.find({ends.second,ends.first});
    if (back==edges.end()) { ++out.open; continue; }
    if (!(ends.first<ends.second)) continue;
    const std::pair<glm::vec3,glm::vec3> line{{ends.first[0],ends.first[1],ends.first[2]},{ends.second[0],ends.second[1],ends.second[2]}};
    if (edge.second==glm::vec3(0) || back->second.second==glm::vec3(0)) out.thin.push_back(line);
    else if (glm::dot(edge.second,back->second.second)<.866f) out.creases.push_back(line);
  }
  return out;
}

float ToSegment(glm::vec3 p,glm::vec3 a,glm::vec3 b)
{
  const auto d=b-a;
  const float l=glm::dot(d,d);
  return glm::distance(p,a+d*(l>0 ? glm::clamp(glm::dot(p-a,d)/l,0.f,1.f) : 0.f));
}

ChunkMap Build(const Layout& level)
{
  CaveMesher mesher;
  mesher.Update(level);
  REQUIRE(mesher.Error().empty());
  return mesher.Chunks();
}
}

TEST_CASE("Rock edges: a cell finds the corner, the edge and the plane of its crossings")
{
  std::mt19937 random(7);
  std::uniform_real_distribution<float> any(-1,1);
  for (int round=0;round<200;++round) {
    const glm::vec3 origin(100*any(random),20*any(random),100*any(random));
    const glm::vec3 corner=origin+.4f*glm::vec3(any(random),any(random),any(random));
    glm::vec3 n[3]={glm::normalize(glm::vec3(1,.2f*any(random),.2f*any(random))),
                    glm::normalize(glm::vec3(.2f*any(random),1,.2f*any(random))),
                    glm::normalize(glm::vec3(.2f*any(random),.2f*any(random),1))};
    for (int planes=1;planes<=3;++planes) {
      CellPlanes cell(origin);
      for (int k=0;k<planes;++k)
        for (int j=0;j<3;++j) {
          const glm::vec3 r(any(random),any(random),any(random));
          cell.Add(corner+.3f*(r-n[k]*glm::dot(r,n[k])),n[k]);
        }
      const auto point=cell.Solve(origin-glm::vec3(.5f),origin+glm::vec3(.5f));
      if (planes==3) CHECK(glm::distance(point.p,corner)<1e-3f);
      // A point that had to be moved into the cell gives up the least important plane first.
      CHECK(std::abs(glm::dot(point.p-corner,n[0]))<(planes==1 ? 1.f : 1e-3f));
      CHECK((planes==1 ? point.turn==0 : point.turn>.5f));
    }
  }
}

TEST_CASE("Rock edges: a straight drawn edge stays within 1 cm of its line at 25 cm voxels")
{
  for (const float skirt:{0.f,1.f,-1.f})
  for (const bool simplify:{false,true}) {
    auto level=Block(0,skirt);
    level.params.simplify=simplify;
    const auto surface=Read(Build(level));
    CHECK(surface.open==0);
    CHECK(surface.crossed==0);
    const auto& land=level.shapes.back();
    const auto frame=glm::mat3(glm::rotate(glm::mat4(1),glm::radians(land.rotationDeg.y),glm::vec3(0,1,0)));
    std::vector<std::pair<glm::vec3,glm::vec3>> drawn;
    const size_t n=land.pathPoints.size();
    // A corner of the foot is where the two walls stand after leaning out by the skirt.
    const auto foot=[&](size_t i) {
      const auto side=[&](size_t k) { const auto d=glm::normalize(land.pathPoints[(k+1)%n]-land.pathPoints[k]); return glm::vec3(d.z,0,-d.x); };
      const auto a=side((i+n-1)%n), b=side(i);
      return land.pos+frame*(land.pathPoints[i]+skirt*(a+b)/(1+glm::dot(a,b))-glm::vec3(0,land.terrain.depth,0));
    };
    for (size_t i=0;i<n;++i) {
      const auto a=land.pos+frame*land.pathPoints[i], b=land.pos+frame*land.pathPoints[(i+1)%n];
      drawn.push_back({a,b});
      drawn.push_back({foot(i),foot((i+1)%n)});
      drawn.push_back({a,foot(i)});
    }
    float wrong=0, missed=0;
    for (const auto& [a,b]:surface.creases)
      for (float t:{0.f,.5f,1.f}) {
        float near=1e9f;
        for (const auto& [c,d]:drawn) near=std::min(near,ToSegment(glm::mix(a,b,t),c,d));
        if (near>.01f) std::printf("  %.3f %.3f %.3f is %.1f mm off\n",glm::mix(a,b,t).x,glm::mix(a,b,t).y,glm::mix(a,b,t).z,1000*near);
        wrong=std::max(wrong,near);
      }
    for (const auto& [c,d]:drawn)
      for (int k=0;k<=100;++k) {
        float near=1e9f;
        for (const auto* list:{&surface.creases,&surface.thin})
          for (const auto& [a,b]:*list) near=std::min(near,ToSegment(glm::mix(c,d,k/100.f),a,b));
        missed=std::max(missed,near);
      }
    std::printf("  straight edges, skirt %.0f, simplify %d: %zu triangles, mesh to line %.2f mm, line to mesh %.2f mm\n",
                skirt,int(simplify),surface.triangles,1000*wrong,1000*missed);
    CHECK(wrong<.01f);
    CHECK(missed<.01f);
  }
}

TEST_CASE("Rock edges: exact edges cost no triangle and the radius does what it says")
{
  auto level=Block(0,2);
  level.params.simplify=false;
  const auto sharp=Read(Build(level));
  level.shapes.back().exact=false;
  const auto old=Read(Build(level));
  CHECK(sharp.triangles<=old.triangles*1.03);
  std::printf("  %zu triangles with exact edges, %zu averaged\n",sharp.triangles,old.triangles);
  // The top edge between two points far from a corner: rock there is worn off by the radius, nothing else moves.
  for (const float radius:{0.f,.15f,.6f}) {
    auto worn=Block(radius);
    const CaveSdf sdf(worn);
    const auto& land=worn.shapes.back();
    const auto frame=glm::mat3(glm::rotate(glm::mat4(1),glm::radians(land.rotationDeg.y),glm::vec3(0,1,0)));
    const auto edge=land.pos+frame*glm::vec3(0,0,-4);
    const auto in=glm::normalize(frame*glm::vec3(0,-1,1));
    float lo=-.01f, hi=2;
    for (int i=0;i<40;++i) { const float t=.5f*(lo+hi); (sdf.Eval(edge+in*t)<0 ? lo : hi)=t; }
    CHECK(lo==doctest::Approx(radius*(std::sqrt(2.f)-1)).epsilon(.25).scale(1));
    CHECK(sdf.Eval(edge+frame*glm::vec3(0,0,2)+glm::vec3(0,.01f,0))<0);
    CHECK(sdf.Eval(edge+frame*glm::vec3(0,0,2)-glm::vec3(0,.01f,0))>0);
    std::printf("  radius %.2f m wears %.3f m off the edge\n",radius,lo);
  }
}

TEST_CASE("Rock edges: neighbours with different edges and old rock close in one mesh")
{
  for (const float other:{-1.f,0.f,.6f})
    for (const bool simplify:{false,true}) {
      auto level=Block(0,1);
      auto second=level.shapes.back();
      second.id=level.NewId();
      second.pos+=glm::vec3(8,-1.3f,3);
      second.exact=other>=0;
      second.blend=std::abs(other);
      level.shapes.push_back(second);
      level.params.simplify=simplify;
      const auto surface=Read(Build(level));
      CHECK(surface.open==0);
      // Turning one leaves the other as it was.
      const CaveSdf sdf(level);
      CHECK(sdf.EdgeAt(level.shapes.front().pos+glm::vec3(-3,0,0)).exact);
      CHECK(sdf.EdgeAt(second.pos+glm::vec3(3,0,0)).exact==second.exact);
    }
}

TEST_CASE("Rock edges: sculpting across a sharp edge leaves no hole")
{
  for (const bool simplify:{false,true}) {
    auto level=Block(0);
    auto& land=level.shapes.back();
    land.rotationDeg={0,0,0};
    land.pos={0,0,0};
    level.params.simplify=simplify;
    land.sculpt.spacing=.25f;
    SculptField field(land.sculpt);
    std::vector<SculptField::Change> changes;
    for (int z=-19;z<=-13;++z) for (int y=-4;y<=3;++y) for (int x=-8;x<=8;++x) {
      const float d=glm::length(glm::vec3(x,y,z+16)*.25f);
      if (d<1.f) changes.push_back({{x,y,z},.3f*(1-d*d)*(x<0 ? 1.f : -1.f)});
    }
    REQUIRE(field.Apply(0,changes,SculptLayer::limit)==SculptField::Result::Changed);
    land.sculpt=field.Data();
    const auto surface=Read(Build(level));
    CHECK(surface.open==0);
  }
}

namespace {
RockSet Set(int pattern,float depth=.8f,float size=2,float tilt=12) { return {RockPattern(pattern),depth,size,tilt}; }
constexpr int kPatterns=4;
glm::mat3 Turned(const Shape& s) { return glm::mat3(glm::rotate(glm::mat4(1),glm::radians(s.rotationDeg.y),glm::vec3(0,1,0))); }
}

TEST_CASE("Rock set: blocks only take rock away, at most their depth, and the field stays a distance")
{
  std::mt19937 random(3);
  std::uniform_real_distribution<float> any(-1,1);
  for (int pattern=1;pattern<=kPatterns;++pattern)
    for (const float edges:{0.f,.15f,.6f}) {
      const auto set=Set(pattern);
      const RockBlocks blocks(set,77u*pattern);
      float added=0, taken=0, steep=0, mean=0;
      constexpr int count=60000;
      for (int i=0;i<count;++i) {
        // A wall that leans a little, the rock behind it.
        const glm::vec3 p(9*any(random),7*any(random),1+2.5f*any(random)), n=glm::normalize(glm::vec3(.1f,-.2f,1));
        const auto drawn=[&](const glm::vec3& q) { return glm::dot(q,n); };
        const auto at=[&](const glm::vec3& q) { return blocks.Break(drawn(q),q,edges,drawn); };
        const float wall=glm::dot(p,n), f=at(p);
        if (wall>set.depth && wall<set.depth+.1f) CHECK(f>=-1e-4f);
        if (std::abs(wall)<.01f) mean+=f/count;
        added=std::max(added,f-wall);
        // In front of the wall and deep behind it only a safe distance is promised.
        taken=std::max(taken,wall-f);
        const auto step=.15f*std::abs(any(random))*glm::normalize(glm::vec3(any(random),any(random),any(random))+1e-3f);
        steep=std::max(steep,(std::abs(at(p+step)-f)-1e-4f)/std::max(glm::length(step),1e-3f));
      }
      CHECK(added<1e-4f);
      CHECK(taken<set.depth+1e-3f);
      CHECK(steep<1.01f);
      std::printf("  pattern %d, edges %.2f: takes up to %.3f m, steepest %.3f\n",pattern,edges,taken,steep);
    }
}

TEST_CASE("Rock set: a broken rock closes in one mesh, keeps its top and has no floating blocks")
{
  const auto pieces=Read(Build(Block(0,1))).pieces;
  for (int pattern=0;pattern<=kPatterns;++pattern)
    for (const float edges:{0.f,.3f}) {
      auto level=Block(edges,1);
      auto& land=level.shapes.back();
      land.terrain.set=Set(pattern);
      const auto surface=Read(Build(level));
      CHECK(surface.open==0);
      CHECK(surface.pieces==pieces);
      const CaveSdf sdf(level);
      CHECK(sdf.Eval(land.pos+glm::vec3(0,.01f,0))<0);
      CHECK(sdf.Eval(land.pos-glm::vec3(0,.01f,0))>0);
      std::printf("  pattern %d, edges %.1f: %zu triangles, %zu sharp edges, %zu shared by more than two, %zu pieces\n",
                  pattern,edges,surface.triangles,surface.creases.size(),surface.crossed,surface.pieces);
    }
}

TEST_CASE("Rock set: the blocks keep their place in a rock that is moved, turned, sculpted or saved")
{
  auto level=Block(.15f,1);
  level.shapes.back().terrain.set=Set(1);
  auto moved=level;
  auto& there=moved.shapes.back();
  there.terrain.LockDomain(there.pos,there.rotationDeg); // as the first stroke on it does
  there.pos+=glm::vec3(31,2,-17);
  there.rotationDeg.y+=40;
  const auto& here=level.shapes.back();
  const CaveSdf before(level), after(moved);
  std::mt19937 random(5);
  std::uniform_real_distribution<float> any(-1,1);
  float wrong=0;
  for (int i=0;i<4000;++i) {
    const glm::vec3 local(7*any(random),-2+2*any(random),-4+any(random));
    wrong=std::max(wrong,std::abs(before.Eval(here.pos+Turned(here)*local)-after.Eval(there.pos+Turned(there)*local)));
  }
  CHECK(wrong<2e-3f);
  auto text=cave::json(here);
  CHECK(text.get<Shape>().terrain.set==here.terrain.set);
  text["terrain"].erase("set"); // a level from before
  CHECK_FALSE(text.get<Shape>().terrain.set.On());
}

TEST_CASE("Rock set: a tunnel through broken rock stays clean")
{
  auto level=Block(.15f);
  Shape hole;
  hole.id=level.NewId();
  hole.floorCut=false;
  hole.blend=0;
  hole.pos=level.shapes.back().pos+glm::vec3(0,-2,0);
  Primitive bore;
  bore.kind=PrimitiveKind::Capsule;
  bore.size={.9f,20,1};
  bore.rotationDeg={90,0,0};
  hole.primitives.push_back(bore);
  level.shapes.push_back(hole);
  auto broken=level;
  broken.shapes.front().terrain.set=Set(1,.8f);
  const CaveSdf plain(level), rough(broken);
  std::mt19937 random(9);
  std::uniform_real_distribution<float> any(-1,1);
  float wrong=0;
  for (int i=0;i<4000;++i) {
    const float a=3.2f*any(random), r=.9f+.3f*any(random);
    const auto p=hole.pos+glm::vec3(r*std::cos(a),r*std::sin(a),1.5f*any(random));
    wrong=std::max(wrong,std::abs(plain.Eval(p)-rough.Eval(p)));
  }
  CHECK(wrong<1e-4f);
  CHECK(Read(Build(broken)).open==0);
}

TEST_CASE("Rock set: a broken room keeps its floor and only grows, at most by the depth")
{
  Layout level;
  level.version=4;
  level.background=Background::Rock;
  Chamber room;
  room.id=level.NewId();
  room.radius=5;
  room.height=5;
  room.edges=.15f;
  level.chambers.push_back(room);
  auto broken=level;
  broken.chambers.front().set=Set(1,.6f);
  const CaveSdf plain(level), rough(broken);
  std::mt19937 random(11);
  std::uniform_real_distribution<float> any(-1,1);
  float filled=0, farther=0;
  int opened=0;
  for (int i=0;i<20000;++i) {
    const glm::vec3 p(7*any(random),3+4*any(random),7*any(random));
    const float a=plain.Eval(p), b=rough.Eval(p);
    if (a<0) filled=std::max(filled,b);
    if (p.y<-.05f) CHECK(b>0);
    if (b<0 && a>0) { ++opened; farther=std::max(farther,a); }
  }
  CHECK(filled<=1e-4f);
  CHECK(opened>100);
  CHECK(farther<.6f+.05f);
  CHECK(Read(Build(broken)).open==0);
}
