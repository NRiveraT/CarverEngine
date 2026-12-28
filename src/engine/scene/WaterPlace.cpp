#include "WaterPlace.h"

#include <engine/physics/Physics.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <queue>
#include <utility>
#include <vector>

namespace cave {
namespace {
constexpr int widest=32,side=2*widest+1;  // cells from the middle of a square to its border at most, and along its side
constexpr float finest=.25f;              // metres between the points of the closest squares
constexpr int squares=6;                  // each twice as wide as the one before: 8 m to 256 m
constexpr float nothing=-1e30f;       // a floor that is not there: water runs out of the level
constexpr float sky=1e30f;            // a ceiling that is not there
constexpr float abyss=1e4f;           // metres below a surface: no ground of a level lies deeper

// Air between a ground and what is above it. Water gets from one column to the next where their air meets, so a low
// door lets it through and a bridge does not dam it.
struct Span {
  float floor,ceiling;
  bool Joins(const Span& other) const {return std::max(floor,other.floor)<std::min(ceiling,other.ceiling);}
};

// The air of one column from a height down, highest first, found by going from surface to surface. It ends at the
// first ground that is not above `low`: what lies under that is not looked for.
void Scan(const WaterGround& ground,glm::vec2 at,float top,float low,float bottom,std::vector<Span>& spans)
{
  float y=top,ceiling=sky;
  int inside=ground.solid({at.x,top,at.y});  // how many solid things the point is in
  while (y>bottom) {
    const auto hit=ground.below({at.x,y,at.y},y-bottom);
    if (!hit) break;
    if (hit->inside) inside=std::max(inside-1,0);
    else if (inside++==0) {
      spans.push_back({hit->height,ceiling});
      if (hit->height<=low) return;
    }
    ceiling=hit->height;
    y=hit->height-.01f;
  }
  if (!inside) spans.push_back({nothing,ceiling});
}

// The ground in one square around the place, read when it is asked for. Every point of it is a column of its own:
// a rim holds the water where a point stands on it, and it lets the water through where a point finds a way.
struct Square {
  const WaterGround& ground;
  glm::vec2 middle,alongX,alongZ;
  Span place;               // the air the place is in
  float top,low,bottom,cell;
  int half;                 // cells from the place to the border
  std::vector<Span> spans;  // of every column that was read, one column after the other
  std::vector<int> begin=std::vector<int>(size_t(side*side),-1),count=begin;

  static int At(int x,int y) {return (y+widest)*side+x+widest;}
  static int Ring(int x,int y) {return std::max(std::abs(x),std::abs(y));}

  // A column's air: where it begins in `spans` and how many there are.
  std::pair<int,int> Column(int x,int y) {
    const size_t at=size_t(At(x,y));
    if (begin[at]<0) {
      std::vector<Span> found;
      Scan(ground,middle+cell*(float(x)*alongX+float(y)*alongZ),top,low,bottom,found);
      if (!x && !y) found.push_back(place);
      std::sort(found.begin(),found.end(),[](const Span& a,const Span& b) {return a.floor<b.floor;});
      begin[at]=int(spans.size());
      for (const Span& span:found) {
        if (int(spans.size())>begin[at] && span.floor<spans.back().ceiling) spans.back().ceiling=std::max(spans.back().ceiling,span.ceiling);
        else spans.push_back(span);
      }
      count[at]=int(spans.size())-begin[at];
    }
    return {begin[at],count[at]};
  }
  // The air the place is in, as this square has it.
  int Seed() {
    const auto [first,n]=Column(0,0);
    for (int i=first;i<first+n;++i) if (spans[size_t(i)].Joins(place)) return i;
    return first;
  }
};

constexpr int beside[4][2]={{1,0},{-1,0},{0,1},{0,-1}};

// How high water must stand at the place to leave the square: the way out on which the highest ground is lowest
// (Priority-Flood, Barnes, Lehman and Mulla 2014, begun at the place instead of at the border). Empty: walls all around.
std::optional<float> WayOut(Square& square)
{
  struct Entry {
    float level;
    int node,x,y;
  };
  // Of equal levels the one further out first: flat ground is crossed in a line, not searched all over.
  const auto later=[](const Entry& a,const Entry& b) {
    return a.level!=b.level ? a.level>b.level : Square::Ring(a.x,a.y)<Square::Ring(b.x,b.y);
  };
  std::priority_queue<Entry,std::vector<Entry>,decltype(later)> open(later);
  std::vector<uint8_t> done;
  open.push({square.place.floor,square.Seed(),0,0});
  while (!open.empty()) {
    const Entry at=open.top();
    open.pop();
    if (done.size()<square.spans.size()) done.resize(square.spans.size(),0);
    if (std::exchange(done[size_t(at.node)],1)) continue;
    const Span here=square.spans[size_t(at.node)];
    if (here.floor<=nothing || Square::Ring(at.x,at.y)==square.half) return at.level;
    for (const auto& step:beside) {
      const int x=at.x+step[0],y=at.y+step[1];
      const auto [first,n]=square.Column(x,y);
      for (int i=first;i<first+n;++i) {
        const Span next=square.spans[size_t(i)];
        if (here.Joins(next)) open.push({std::max(at.level,next.floor),i,x,y});
      }
    }
  }
  return {};
}

struct Wet {
  glm::vec2 lo{0},hi{0};  // metres from the place, along the square's axes
  bool open=false;        // it goes on beyond the square
};

// What is under water of a level and joined to the place, at most so far from it.
Wet Flood(Square& square,float level,float limit=sky)
{
  struct At {
    int node,x,y;
  };
  const int most=int(std::min(float(square.half),std::ceil(limit/square.cell)));
  std::vector<uint8_t> seen;
  const auto mark=[&](int node) {
    if (seen.size()<square.spans.size()) seen.resize(square.spans.size(),0);
    return std::exchange(seen[size_t(node)],1);
  };
  std::vector<At> open{{square.Seed(),0,0}};
  mark(open[0].node);
  glm::ivec2 lo(0),hi(0);
  Wet wet;
  while (!open.empty()) {
    const At at=open.back();
    open.pop_back();
    lo=glm::min(lo,glm::ivec2(at.x,at.y));
    hi=glm::max(hi,glm::ivec2(at.x,at.y));
    if (Square::Ring(at.x,at.y)>=most) {wet.open|=most==square.half; continue;}
    const Span here=square.spans[size_t(at.node)];
    for (const auto& step:beside) {
      const int x=at.x+step[0],y=at.y+step[1];
      const auto [first,n]=square.Column(x,y);
      for (int i=first;i<first+n;++i) {
        const Span next=square.spans[size_t(i)];
        // Where there is no ground the water does not lie: it would hang in the air beyond the edge of the level.
        if (next.floor>nothing && next.floor<level && here.Joins(next) && !mark(i)) open.push_back({i,x,y});
      }
    }
  }
  // To the first dry point on each side: the shore lies between it and the last wet one.
  wet.lo=glm::max(square.cell*(glm::vec2(lo)-1.f),glm::vec2(-limit));
  wet.hi=glm::min(square.cell*(glm::vec2(hi)+1.f),glm::vec2(limit));
  return wet;
}

// Whether a wider square sees the water of a level go where the finer one before it sees it go. Its points are up to
// twice as far apart: a gully that carries the water away can pass between them, and then it knows nothing of the way
// out.
bool Agrees(Square& fine,Square& coarse,float level)
{
  const Wet close=Flood(fine,level);
  if (!close.open) return true;
  const Wet wide=Flood(coarse,level);
  return glm::all(glm::lessThanEqual(wide.lo,close.lo+coarse.cell)) && glm::all(glm::greaterThanEqual(wide.hi,close.hi-coarse.cell));
}

std::vector<Square> Squares(const WaterGround& ground,glm::vec2 middle,float turnDeg,Span place,float top,float low,float bottom)
{
  const float turn=glm::radians(turnDeg),c=std::cos(turn),s=std::sin(turn);
  std::vector<Square> all;
  all.reserve(squares);
  // The closest one reaches 4 m at the finest distance of the points, the next 8 m at the same distance, and from
  // there on both double: 16 m at half a metre up to 128 m at 4 m.
  for (int k=0;k<squares;++k)
    all.push_back({ground,middle,{c,-s},{s,c},place,top,low,bottom,k ? finest*float(1<<(k-1)) : finest,k ? widest : widest/2});
  return all;
}

WaterSpot Spot(const Square& square,const Wet& wet,float level,bool hollow)
{
  const glm::vec2 middle=square.middle+.5f*(wet.lo.x+wet.hi.x)*square.alongX+.5f*(wet.lo.y+wet.hi.y)*square.alongZ;
  return {{middle.x,level,middle.y},wet.hi-wet.lo,hollow};
}
}  // namespace

WaterGround CollidingGround(const Physics& level)
{
  const Physics* still=&level;
  WaterGround ground;
  ground.below=[still](glm::vec3 from,float reach)->std::optional<WaterGround::Surface> {
    RayHit hit;
    if (!still->Raycast(from,{0,-1,0},reach,hit,true)) return {};
    return WaterGround::Surface{hit.position.y,hit.normal.y<0};
  };
  ground.solid=[still](glm::vec3 at) {
    RayHit hit;
    return still->Raycast(at,{0,1,0},1e4f,hit,true) && hit.normal.y>0;
  };
  return ground;
}

WaterSpot FindWaterSpot(glm::vec3 place,const WaterGround& ground,const WaterSpotRules& rules)
{
  const glm::vec2 middle(place.x,place.z);
  const float bottom=place.y-rules.reach;
  // The air the place is in: from the ground that was pointed at up to what hangs over it.
  Span here{place.y,sky};
  std::vector<Span> column;
  Scan(ground,middle,place.y+rules.reach,place.y+.25f,bottom,column);
  // No ground under the place as far as this looks, on a workplane in the air: nothing holds the water or ends it.
  if (!column.empty() && column.back().floor<=nothing) return {{place.x,place.y+rules.shallow,place.z},glm::vec2(rules.pond),false};
  for (const Span& span:column) if (std::abs(span.floor-place.y)<=.25f) here.ceiling=std::max(span.ceiling,place.y+rules.shallow);
  const float top=std::clamp(here.ceiling-.05f,place.y+rules.shallow,place.y+rules.reach);
  auto all=Squares(ground,middle,0,here,top,place.y,bottom);

  // A hollow holds water up to the lowest way out of it. Every square looks twice as far as the one before: when the
  // water need not stand higher to get twice as far, the rim was found.
  const float deep=place.y+rules.shallow+rules.freeboard;  // a lower rim holds no more than a pond
  float rim=place.y;
  int held=-1;  // the square that found it
  for (int k=0;k<squares;++k) {
    const auto out=WayOut(all[size_t(k)]);
    if (!out) break;
    if (held>=0 && *out<=rim+rules.freeboard) break;
    if (*out<deep) continue;
    if (k && !Agrees(all[size_t(k-1)],all[size_t(k)],*out-rules.freeboard)) break;
    rim=*out;
    held=k;
  }

  Wet wet;
  int k=0;
  if (held>=0) {
    // In the finest square that holds all of it.
    for (;k<=held;++k) {
      wet=Flood(all[size_t(k)],rim-rules.freeboard);
      if (!wet.open) break;
    }
    return Spot(all[size_t(std::min(k,held))],wet,rim-rules.freeboard,true);
  }
  const float limit=.5f*rules.pond;
  while (k+1<squares && float(all[size_t(k)].half)*all[size_t(k)].cell<limit) ++k;
  wet=Flood(all[size_t(k)],place.y+rules.shallow,limit);
  return Spot(all[size_t(k)],wet,place.y+rules.shallow,false);
}

std::optional<WaterSpot> FindShore(glm::vec3 place,float turnDeg,const WaterGround& ground)
{
  // The ground under the surface there, however deep, and the air over it.
  const float bottom=place.y-abyss;
  std::vector<Span> column;
  Scan(ground,{place.x,place.z},place.y+.5f,place.y-.01f,bottom,column);
  if (column.empty() || column.back().floor>=place.y || column.back().floor<=nothing) return {};
  const Span here=column.back();
  auto all=Squares(ground,{place.x,place.z},turnDeg,here,std::min(here.ceiling-.05f,place.y+.5f),place.y,bottom);
  Wet wet;
  int k=0;
  for (;k<squares;++k) {
    wet=Flood(all[size_t(k)],place.y);
    if (!wet.open) break;
  }
  return Spot(all[size_t(std::min(k,squares-1))],wet,place.y,!wet.open);
}

}  // namespace cave
