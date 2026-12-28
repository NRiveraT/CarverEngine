#include <carver/PlantPlaces.h>
#include <engine/scene/ModelUse.h>
#include <glm/gtc/packing.hpp>
#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <set>
#include <thread>

namespace cave::carver {
using namespace plant;

namespace {
constexpr int cells=pieceTiles*int(PlantCells);          // of a square
constexpr int apron=int(PlantPlaces::reach/cellSide);
constexpr int side=cells+2*apron+1;                      // samples along a square and what it looks at around it
constexpr float step=.4f;                                // metres between samples that are still one surface
constexpr float endless=1e6f;
constexpr size_t mostFine=1024;                          // squares that keep all samples wherever the camera is
constexpr float fineReach=240;                           // metres around it in a larger level

// Tells two states of the level apart.
struct Hash {
  uint64_t value=0xcbf29ce484222325ull;
  Hash& Add(uint64_t v) {
    value^=v+0x9e3779b97f4a7c15ull+(value<<6)+(value>>2);
    value*=0xff51afd7ed558ccdull;
    value^=value>>32;
    return *this;
  }
  Hash& Add(float v) {return Add(uint64_t(std::bit_cast<uint32_t>(v)));}
  Hash& Add(glm::vec2 v) {return Add(v.x).Add(v.y);}
  Hash& Add(glm::vec3 v) {return Add(v.x).Add(v.y).Add(v.z);}
  Hash& Add(const std::string& s) {return Add(uint64_t(std::hash<std::string>{}(s)));}
};
float Ramp(float from,float to,float v) {return PlantRamp((v-from)/(to-from));}
glm::vec2 Flat(glm::vec3 p) {return {p.x,p.z};}

// The point of a segment nearest to p, as a share of its length.
float Along(glm::vec2 p,glm::vec2 a,glm::vec2 b) {
  const auto ab=b-a;
  return glm::clamp(glm::dot(p-a,ab)/std::max(glm::dot(ab,ab),1e-9f),0.f,1.f);
}
} // namespace

// The upward and downward triangles of one chunk, and how much of each is painted with something
// plants do not grow on.
struct PlantPlaces::Faces {
  struct Face {glm::vec3 p[3],n[3]; glm::vec3 foreign;};
  std::vector<Face> up;
  std::vector<std::array<glm::vec3,3>> down;
};
// A building, a prop or any other body that stands on the ground.
struct PlantPlaces::Solid {
  uint64_t key=0;
  Aabb box;
  bool building=false;                       // closed, and a roof keeps the light out
  std::shared_ptr<const MeshData> mesh;      // held so that its address stays its own
  std::vector<glm::vec3> positions;
  std::vector<uint32_t> indices;
};
// What holds for all squares of one state of the level.
struct PlantPlaces::Rules {
  enum What : uint8_t {Rockwork,Path,SolidPath,Landmass,Cut};
  struct Element {What what; uint32_t land;};
  std::map<uint32_t,Element> elements;       // by id in the field
  std::vector<bool> grows;                   // by place in lands_
  std::set<std::string> carries;             // materials that plants grow on
  std::string base;                          // of rock without its own
  CliffLayer cliff;
  SnowLayer snow;
  struct Water {glm::vec3 at; glm::vec2 half,axis; bool open;};
  std::vector<Water> water;
};
struct PlantPlaces::Job {
  struct Item {
    Key key;
    uint64_t wanted=0;
    bool fine=true;
    Land land;
    glm::vec2 heights{0};
    std::vector<std::shared_ptr<const Faces>> faces;
    std::vector<std::shared_ptr<const Solid>> solids;
    std::shared_ptr<const Piece> old,made;
  };
  std::shared_ptr<const CaveSdf> field;
  std::shared_ptr<const Rules> rules;
  std::vector<Item> items;
  // The picture for the distance: every page that a changed square touches, with all squares on it.
  std::vector<Land> lands;
  std::vector<std::shared_ptr<const Piece>> around;
  std::set<std::pair<int,int>> pages;
  std::vector<std::pair<std::pair<int,int>,std::shared_ptr<const CoverPage>>> drawn;
  double ms=0;

  std::shared_ptr<const Piece> Make(const Item& item) const;
  std::shared_ptr<const CoverPage> Draw(std::pair<int,int> at,std::span<const std::shared_ptr<const Piece>> pieces) const;
};

// ---------------------------------------------------------------------------
// One square
// ---------------------------------------------------------------------------
namespace {
struct Hit {
  int column;
  float y;
  glm::vec3 n;
  float foreign;
  int link[4]{-1,-1,-1,-1};                  // the same surface along +x, -x, +z, -z
  bool drop[4]{};                            // where it ends in the air
  float own=0,stranger=endless;                  // share of the land, metres to ground that is not to be grown on
  float edge=endless,shade=endless,cover=0;          // metres to a free edge, to open sky, height of a roof
  float share=0,growth=1,wet=0;
};
constexpr int stepX[4]={1,-1,0,0},stepZ[4]={0,0,1,-1};

// Metres along the surface to the nearest place where a field is zero already. "open" says what lets it pass.
template<class Open> void Spread(std::vector<Hit>& hits,float Hit::*field,float most,Open&& open) {
  for (int pass=0;pass<4;++pass) {
    bool changed=false;
    const auto visit=[&](Hit& h) {
      float best=h.*field;
      for (int d=0;d<4;++d) if (const int k=h.link[d];k>=0 && open(hits[k])) {
        best=std::min(best,hits[k].*field+cellSide);
        // The corner between two directions.
        const int t=d<2 ? 2 : 0;
        for (int e=t;e<t+2;++e) if (const int c=hits[k].link[e];c>=0 && open(hits[c])) best=std::min(best,hits[c].*field+1.4142f*cellSide);
      }
      if (best<h.*field && best<=most) {h.*field=best; changed=true;}
    };
    if (pass&1) for (auto h=hits.rbegin();h!=hits.rend();++h) visit(*h);
    else for (auto& h:hits) visit(h);
    if (!changed && pass) break;
  }
}

struct Crossing {float low,high,away; int facing; bool building;}; // of a column with a body: metres beside it, 1 its top, -1 its underside

// Heights of the triangle above a point of the plan. Walls stand on a line there.
bool HeightsAt(const std::array<glm::vec3,3>& t,glm::vec2 p,float& low,float& high,float& away) {
  const glm::vec2 a=Flat(t[0]),b=Flat(t[1]),c=Flat(t[2]);
  const auto cross=[](glm::vec2 u,glm::vec2 v) {return u.x*v.y-u.y*v.x;};
  const float full=cross(b-a,c-a);
  if (std::abs(full)>1e-5f) {
    const float v=cross(p-a,c-a)/full,w=cross(b-a,p-a)/full,u=1-v-w;
    if (u>=0 && v>=0 && w>=0) {low=high=u*t[0].y+v*t[1].y+w*t[2].y; away=0; return true;}
  }
  away=1e30f;
  glm::vec2 nearest(0);
  for (int k=0;k<3;++k) {
    const auto s=Flat(t[k]),e=Flat(t[(k+1)%3]);
    const auto at=glm::mix(s,e,Along(p,s,e));
    if (const float d=glm::distance(p,at);d<away) {away=d; nearest=at;}
  }
  low=1e30f; high=-1e30f;
  for (int k=0;k<3;++k) {
    const auto s=Flat(t[k]),e=Flat(t[(k+1)%3]);
    const float at=Along(nearest,s,e);
    if (glm::distance(glm::mix(s,e,at),nearest)>.01f) continue;
    const bool upright=glm::distance(s,e)<.01f;
    for (float y:{upright ? t[k].y : glm::mix(t[k].y,t[(k+1)%3].y,at),upright ? t[(k+1)%3].y : glm::mix(t[k].y,t[(k+1)%3].y,at)}) {
      low=std::min(low,y);
      high=std::max(high,y);
    }
  }
  return low<=high;
}

// Where trees may stand is numbered per square, before anybody asks whether one can. The lower number wins,
// so a tree stays when its neighbour has to go.
struct TreeSpot {glm::vec2 at; float radius; uint32_t rank; uint32_t hash;};
constexpr int treesASquare=12;
TreeSpot SpotOf(glm::ivec2 square,int number,uint32_t seed) {
  const uint32_t own=PlantHash2(square.x,square.y,seed+4001u),h=PlantHash(own+uint32_t(number)*0x9e3779b1u);
  const glm::vec2 u=glm::fract(glm::vec2(own&0xffffu,own>>16)/65536.f+float(number)*glm::vec2(.7548776662f,.5698402910f));
  return {(glm::vec2(square)+u)*pieceSide,glm::mix(1.8f,3.4f,PlantUnit(PlantHash(h+1u))),uint32_t(number)<<24|(h>>8),h};
}
} // namespace


std::shared_ptr<const Piece> PlantPlaces::Job::Make(const Item& item) const {
  auto piece=std::make_shared<Piece>();
  const auto place=std::get<0>(item.key);
  piece->land=place;
  piece->at={std::get<1>(item.key),std::get<2>(item.key)};
  const auto& plan=item.land.plan;
  const auto& look=item.land.look;
  const glm::vec2 corner=glm::vec2(piece->at)*pieceSide-reach; // of the first sample, in the plan of the land
  const auto local=[&](int column) {return corner+glm::vec2(column%side,column/side)*cellSide;};
  const auto inGrid=[&](glm::vec3 p) {return (glm::dvec2(plan.Local(Flat(p)))-glm::dvec2(corner))/double(cellSide);};
  // Every sample of the grid inside a triangle, with its three weights.
  const auto fill=[&](const auto& t,auto&& visit) {
    const glm::dvec2 p[3]={inGrid(t[0]),inGrid(t[1]),inGrid(t[2])};
    const auto low=glm::min(p[0],glm::min(p[1],p[2])),high=glm::max(p[0],glm::max(p[1],p[2]));
    if (high.x<0 || high.y<0 || low.x>side-1 || low.y>side-1) return;
    const double full=(p[1].x-p[0].x)*(p[2].y-p[0].y)-(p[2].x-p[0].x)*(p[1].y-p[0].y);
    if (std::abs(full)<1e-9) return;
    for (int z=std::max(0,int(std::ceil(low.y-1e-6)));z<=std::min(side-1,int(std::floor(high.y+1e-6)));++z)
      for (int x=std::max(0,int(std::ceil(low.x-1e-6)));x<=std::min(side-1,int(std::floor(high.x+1e-6)));++x) {
        const double b=((x-p[0].x)*(p[2].y-p[0].y)-(p[2].x-p[0].x)*(z-p[0].y))/full;
        const double c=((p[1].x-p[0].x)*(z-p[0].y)-(x-p[0].x)*(p[1].y-p[0].y))/full;
        const double a=1-b-c;
        if (a>=-1e-6 && b>=-1e-6 && c>=-1e-6) visit(z*side+x,glm::vec3(a,b,c));
      }
  };

  // The surface, one hit per sample and storey.
  std::vector<Hit> hits;
  std::vector<std::pair<int,float>> ceilings;
  for (const auto& faces:item.faces) {
    for (const auto& f:faces->up) fill(f.p,[&](int column,glm::vec3 w) {
      const auto n=glm::normalize(f.n[0]*w.x+f.n[1]*w.y+f.n[2]*w.z+glm::vec3(0,1e-5f,0));
      hits.push_back({column,f.p[0].y*w.x+f.p[1].y*w.y+f.p[2].y*w.z,n,glm::clamp(glm::dot(f.foreign,w),0.f,1.f)});
    });
    for (const auto& t:faces->down) fill(t,[&](int column,glm::vec3 w) {ceilings.push_back({column,t[0].y*w.x+t[1].y*w.y+t[2].y*w.z});});
  }
  std::sort(hits.begin(),hits.end(),[](const Hit& a,const Hit& b) {return a.column!=b.column ? a.column<b.column : a.y<b.y;});
  // Triangles share edges, so the same spot can turn up twice.
  hits.erase(std::unique(hits.begin(),hits.end(),[](const Hit& a,const Hit& b) {return a.column==b.column && b.y-a.y<.04f;}),hits.end());
  if (hits.empty()) return piece;
  std::vector<int> start(side*side+1);
  for (const auto& h:hits) ++start[h.column+1];
  for (size_t k=1;k<start.size();++k) start[k]+=start[k-1];
  float lowest=1e30f,highest=-1e30f;
  for (const auto& h:hits) {lowest=std::min(lowest,h.y); highest=std::max(highest,h.y);}

  // Neighbours on the same surface: where the slope leads, or at least not endless from this height.
  for (size_t k=0;k<hits.size();++k) {
    auto& h=hits[k];
    const int x=h.column%side,z=h.column/side;
    for (int d=0;d<4;++d) {
      const int nx=x+stepX[d],nz=z+stepZ[d];
      if (nx<0 || nz<0 || nx>=side || nz>=side) continue;
      const auto way=float(stepX[d])*plan.axis+float(stepZ[d])*glm::vec2(-plan.axis.y,plan.axis.x);
      const float expected=h.y-cellSide*glm::dot(way,Flat(h.n))/std::max(h.n.y,.25f);
      float nearest=1e30f,top=-1e30f;
      const int column=nz*side+nx;
      for (int n=start[column];n<start[column+1];++n) {
        const float away=std::min(std::abs(hits[n].y-expected)*1.5f,std::abs(hits[n].y-h.y));
        top=std::max(top,hits[n].y);
        if (away<step && away<nearest) {nearest=away; h.link[d]=n;}
      }
      if (h.link[d]>=0) continue;
      // Air or a wall? A steep wall has no hits of its own, so ask one sample farther.
      for (int far1=2;far1<4 && top<h.y+step;++far1) {
        const int fx=x+stepX[d]*far1,fz=z+stepZ[d]*far1;
        if (fx<0 || fz<0 || fx>=side || fz>=side) break;
        for (int n=start[fz*side+fx];n<start[fz*side+fx+1];++n) top=std::max(top,hits[n].y);
      }
      h.drop[d]=top<h.y+step;
      if (h.drop[d]) h.edge=0;
    }
  }

  // Buildings and everything else that stands there.
  std::vector<std::pair<int,Crossing>> bodies;
  constexpr float beside=.7f;
  for (const auto& solid:item.solids) for (size_t k=0;k+2<solid->indices.size();k+=3) {
    const std::array<glm::vec3,3> world{solid->positions[solid->indices[k]],solid->positions[solid->indices[k+1]],solid->positions[solid->indices[k+2]]};
    const float low=std::min({world[0].y,world[1].y,world[2].y}),high=std::max({world[0].y,world[1].y,world[2].y});
    if (high<lowest-.2f || low>highest+(solid->building ? 13.f : 1.6f)) continue;
    std::array<glm::vec3,3> t;
    glm::vec2 from(1e30f),to(-1e30f);
    for (int c=0;c<3;++c) {
      const auto p=plan.Local(Flat(world[c]))-corner;
      t[c]={p.x,world[c].y,p.y};
      from=glm::min(from,p);
      to=glm::max(to,p);
    }
    const auto up=glm::cross(world[1]-world[0],world[2]-world[0]);
    const float tilt=up.y/std::max(glm::length(up),1e-12f);
    const int facing=tilt>.05f ? 1 : tilt<-.05f ? -1 : 0;
    const glm::ivec2 a=glm::max(glm::ivec2(glm::ceil((from-beside)/cellSide)),0),b=glm::min(glm::ivec2(glm::floor((to+beside)/cellSide)),side-1);
    for (int z=a.y;z<=b.y;++z) for (int x=a.x;x<=b.x;++x) {
      Crossing c{0,0,0,facing,solid->building};
      if (start[z*side+x]==start[z*side+x+1] || !HeightsAt(t,glm::vec2(x,z)*cellSide,c.low,c.high,c.away) || c.away>beside) continue;
      bodies.push_back({z*side+x,c});
    }
  }
  std::sort(bodies.begin(),bodies.end(),[](const auto& a,const auto& b) {return a.first<b.first;});
  std::sort(ceilings.begin(),ceilings.end());
  std::vector<float> built(hits.size(),1),near(hits.size(),beside);
  size_t body=0,ceiling=0;
  for (size_t k=0;k<hits.size();++k) {
    auto& h=hits[k];
    while (body<bodies.size() && bodies[body].first<h.column) ++body;
    while (ceiling<ceilings.size() && ceilings[ceiling].first<h.column) ++ceiling;
    float above=1e30f,roof=1e30f;
    int facing=0;
    bool building=false;
    for (size_t c=body;c<bodies.size() && bodies[c].first==h.column;++c) {
      const auto& b=bodies[c].second;
      if (b.low<h.y+.6f && b.high>h.y-.1f) near[k]=std::min(near[k],b.away);
      if (b.away>0 || b.facing==0 || b.low<h.y+.005f) continue;
      if (b.low<above) {above=b.low; facing=b.facing; building=b.building;}
      if (b.building && b.facing<0) roof=std::min(roof,b.low);
    }
    for (size_t c=ceiling;c<ceilings.size() && ceilings[c].first==h.column;++c) if (ceilings[c].second>h.y+.05f) roof=std::min(roof,ceilings[c].second);
    const bool inside=facing>0 && (building || above<h.y+1.5f);
    built[k]=inside || std::min(above,roof)<h.y+.35f ? 0.f : Ramp(.10f,.32f,near[k]);
    if (roof<h.y+12) h.cover=roof-h.y;
    else h.shade=0;
  }
  Spread(hits,&Hit::shade,8,[&](const Hit& h) {return built[size_t(&h-hits.data())]>.3f;});

  // Whose ground is it? Asked every half metre, between them the answer blends.
  {
    Aabb box{{1e30f,lowest-1,1e30f},{-1e30f,highest+1,-1e30f}};
    for (int k:{0,side-1,side*(side-1),side*side-1}) {
      const auto p=plan.World(local(k));
      box.Expand({p.x,lowest-1,p.y});
      box.Expand({p.x,highest+1,p.y});
    }
    struct Here {const Near* old=Near::current; ~Here() {Near::current=old;}} here;
    const auto list=field->NearBox(box.Inflated(1),4);
    Near::current=&list;
    const auto* lands0=field->Land();
    std::vector<TerrainField::Share> shares;
    std::vector<int8_t> asked(hits.size());
    const auto ask=[&](size_t k) {
      auto& h=hits[k];
      asked[k]=1;
      const auto xz=plan.World(local(h.column));
      const glm::vec3 p(xz.x,h.y,xz.y);
      uint32_t id=field->ElementAt(p);
      const auto kind=[&](uint32_t who) {
        const auto found=rules->elements.find(who);
        return found==rules->elements.end() ? Rules::Element{Rules::Rockwork,0} : found->second;
      };
      auto what=kind(id);
      if (what.what==Rules::Path) { // the road itself is measured below. Its banks belong to the land they were cut from
        id=0;
        lands0->Land(p,&id);
        what=kind(id);
      }
      if (what.what==Rules::Cut || what.what==Rules::SolidPath || !rules->grows[what.land]) {h.own=0; h.stranger=0; return;}
      h.own=what.land==place ? 1.f : 0.f;
      if (what.what!=Rules::Landmass || !lands0 || !lands0->Joins()) return;
      shares.clear();
      lands0->Land(p,nullptr,{},&shares);
      float mine=0,all=0;
      for (const auto& s:shares) {
        all+=s.weight;
        if (kind(s.form->id).land==place) mine+=s.weight;
      }
      if (all>0) h.own=mine/all;
    };
    constexpr int first=apron-6,last=apron+cells+6;
    const auto wanted=[&](const Hit& h) {
      const int x=h.column%side,z=h.column/side;
      return x>=first && z>=first && x<=last && z<=last;
    };
    for (size_t k=0;k<hits.size();++k) if (wanted(hits[k]) && !(hits[k].column%side&1) && !(hits[k].column/side&1)) ask(k);
    for (int pass=0;pass<2;++pass) for (size_t k=0;k<hits.size();++k) {
      auto& h=hits[k];
      if (asked[k] || !wanted(h) || (pass==0 && (h.column/side&1))) continue;
      float sum=0;
      int n=0;
      const auto take=[&](int at) {if (at>=0 && asked[at]) {sum+=hits[at].own; ++n;}};
      if (pass==0) {take(h.link[0]); take(h.link[1]);} else {take(h.link[2]); take(h.link[3]);}
      if (n==2) {h.own=.5f*sum; asked[k]=1;} else ask(k);
    }
  }
  Spread(hits,&Hit::edge,3,[](const Hit&) {return true;});
  Spread(hits,&Hit::stranger,2,[](const Hit&) {return true;});

  // Roads near this square.
  struct Lane {glm::vec3 a,b; float half0,half1; bool solid;};
  std::vector<Lane> lanes;
  if (const auto* terrain=field->Land()) {
    const auto middle=plan.World(corner+.5f*(side-1)*cellSide);
    const float around=.5f*1.415f*(side-1)*cellSide;
    for (const auto& form:terrain->Forms()) for (const auto& s:form.spans) {
      const auto a=Flat(s.a),b=Flat(s.b);
      const float half=.5f*std::max(s.start.width,s.end.width);
      if (glm::distance(middle,glm::mix(a,b,Along(middle,a,b)))<around+half) lanes.push_back({s.a,s.b,.5f*s.start.width,.5f*s.end.width,form.settings.solidPath});
    }
  }
  const auto toRoad=[&](const Hit& h) {
    const auto p=plan.World(local(h.column));
    float away=endless;
    for (const auto& l:lanes) {
      const float t=Along(p,Flat(l.a),Flat(l.b));
      if (std::abs(glm::mix(l.a.y,l.b.y,t)-h.y)>(l.solid ? 1.f : 3.f)) continue;
      away=std::min(away,glm::distance(p,glm::mix(Flat(l.a),Flat(l.b),t))-glm::mix(l.half0,l.half1,t));
    }
    return away;
  };

  for (size_t k=0;k<hits.size();++k) {
    auto& h=hits[k];
    const int x=h.column%side,z=h.column/side;
    if (h.own<=0 || x<apron || z<apron || x>apron+cells || z>apron+cells) continue;
    const auto p=local(h.column),xz=plan.World(p);
    // A crest is as steep as its gentler side: grass grows up to the edge and hangs over it.
    glm::vec2 fall(0);
    bool measured=true;
    for (int axis=0;axis<2;++axis) {
      float least=1e30f;
      for (int d=2*axis;d<2*axis+2;++d) if (const int n=h.link[d];n>=0) {
        const int m=hits[n].link[d];
        least=std::min(least,m>=0 ? std::abs(hits[m].y-h.y)/(2*cellSide) : std::abs(hits[n].y-h.y)/cellSide);
      }
      if (least<1e29f) fall[axis]=least; else measured=false;
    }
    const float up=measured ? std::max(h.n.y,1/std::sqrt(1+glm::dot(fall,fall))) : h.n.y;
    const float steep=1-Ramp(look.slope.x,look.slope.y,glm::degrees(std::acos(glm::clamp(up,0.f,1.f))));
    float share=h.own*(1-h.foreign)*built[k]*steep;
    float growth=(.72f+.28f*steep)*glm::mix(.55f,1.f,Ramp(.15f,beside,near[k]))*glm::mix(.38f,1.f,Ramp(0,1.1f,h.stranger))*glm::mix(.38f,1.f,1-h.foreign);
    if (look.edge>0) growth*=glm::mix(.5f,1.f,Ramp(0,2*look.edge,h.edge));
    // Feet and wheels wear a ragged border.
    if (!lanes.empty()) {
      const float road=toRoad(h)+(PlantNoise(p/.8f,item.land.seed+301u)-.5f)*.5f;
      share*=Ramp(.0f,.55f,road);
      growth*=glm::mix(.32f,1.f,Ramp(.1f,1.7f,road));
    }
    if (h.cover>0) {
      const float light=1-Ramp(.5f,std::max(1.9f,.6f*h.cover),h.shade);
      share*=light;
      growth*=.6f+.4f*light;
    }
    if (rules->cliff.Enabled() || rules->snow.Enabled()) {
      const auto over=TerrainWeights(rules->cliff,rules->snow,{xz.x,h.y,xz.y},up);
      share*=(1-over.x)*(1-over.y);
    }
    if (const auto* form=item.land.id ? field->Land()->Find(item.land.id) : nullptr;form && form->mountain.land) {
      const auto ground=form->mountain.land->Ground(form->Domain(xz)-form->mountain.origin); // grass, loose stone
      share*=form->settings.relief.turf.empty() ? 1-ground.y : Ramp(.12f,.5f,ground.x)*(1-ground.y);
    }
    share*=Ramp(item.heights.x-.5f,item.heights.x+.5f,h.y)*(1-Ramp(item.heights.y-.5f,item.heights.y+.5f,h.y));
    for (const auto& w:rules->water) {
      const auto to=xz-Flat(w.at);
      const glm::vec2 q(glm::dot(to,w.axis),glm::dot(to,glm::vec2(-w.axis.y,w.axis.x)));
      if (!w.open && glm::any(glm::greaterThan(glm::abs(q),w.half+2.f))) continue;
      const float over=h.y-w.at.y;
      if (w.open || glm::all(glm::lessThanEqual(glm::abs(q),w.half))) share*=Ramp(.03f,.16f,over);
      h.wet=std::max(h.wet,1-Ramp(.1f,1.f,over));
    }
    // Grass ends within a step. A wide band of single blades looks like litter.
    h.share=Ramp(.2f,.75f,share);
    h.growth=glm::clamp(growth*(1+.3f*h.wet),0.f,1.5f);
  }

  // Tiles of nine samples a side, one per storey: start anywhere and follow the surface.
  std::vector<int> stamp(hits.size(),-1);
  int tile=0;
  for (int tz=0;tz<pieceTiles;++tz) for (int tx=0;tx<pieceTiles;++tx,++tile) {
    const int x0=apron+tx*int(PlantCells),z0=apron+tz*int(PlantCells);
    for (int sz=0;sz<tileSide;++sz) for (int sx=0;sx<tileSide;++sx) for (int seed=start[(z0+sz)*side+x0+sx];seed<start[(z0+sz)*side+x0+sx+1];++seed) {
      if (stamp[seed]==tile) continue;
      int at[PlantSamples];
      std::fill(std::begin(at),std::end(at),-1);
      std::vector<int> queue{seed};
      stamp[seed]=tile;
      at[sz*tileSide+sx]=seed;
      for (size_t q=0;q<queue.size();++q) {
        const auto& h=hits[queue[q]];
        for (int d=0;d<4;++d) {
          const int n=h.link[d];
          if (n<0 || stamp[n]==tile) continue;
          const int x=hits[n].column%side-x0,z=hits[n].column/side-z0;
          if (x<0 || z<0 || x>=tileSide || z>=tileSide || at[z*tileSide+x]>=0) continue;
          stamp[n]=tile;
          at[z*tileSide+x]=n;
          queue.push_back(n);
        }
      }
      float height[PlantSamples];
      glm::vec3 normal[PlantSamples];
      bool known[PlantSamples];
      float low=1e30f,high=-1e30f,most=0,total=0;
      glm::vec3 mean(0);
      for (uint32_t k=0;k<PlantSamples;++k) {
        known[k]=at[k]>=0;
        if (!known[k]) continue;
        const auto& h=hits[at[k]];
        height[k]=h.y;
        normal[k]=h.n;
        low=std::min(low,h.y);
        high=std::max(high,h.y);
        most=std::max(most,h.share);
        total+=h.share;
        mean+=h.n*std::max(h.share,.01f);
      }
      if (most<.03f || queue.size()<4) continue;
      // Past the edge of a ledge the ground goes on at the same height, but nothing grows there.
      for (bool again=true;again;) {
        again=false;
        bool next[PlantSamples];
        std::copy(std::begin(known),std::end(known),next);
        for (int z=0;z<tileSide;++z) for (int x=0;x<tileSide;++x) {
          const int k=z*tileSide+x;
          if (known[k]) continue;
          float sum=0;
          glm::vec3 slope(0);
          int from=0;
          for (int d=0;d<4;++d) {
            const int nx=x+stepX[d],nz=z+stepZ[d];
            if (nx<0 || nz<0 || nx>=tileSide || nz>=tileSide || !known[nz*tileSide+nx]) continue;
            sum+=height[nz*tileSide+nx];
            slope+=normal[nz*tileSide+nx];
            ++from;
          }
          if (!from) {again=true; continue;}
          height[k]=sum/float(from);
          normal[k]=glm::normalize(slope);
          next[k]=true;
          low=std::min(low,height[k]);
          high=std::max(high,height[k]);
        }
        std::copy(std::begin(next),std::end(next),known);
      }
      const float range=std::max(high-low,.001f);
      const glm::ivec2 where=piece->at*pieceTiles+glm::ivec2(tx,tz);
      bool flowers=false;
      const auto byte=[](float v) {return uint32_t(glm::clamp(v,0.f,1.f)*255.f+.5f);};
      for (int z=0;z<tileSide;++z) for (int x=0;x<tileSide;++x) {
        const int k=z*tileSide+x;
        const Hit* h=at[k]>=0 ? &hits[at[k]] : nullptr;
        Sample s;
        s.ground=uint32_t(glm::clamp((height[k]-low)/range,0.f,1.f)*65535.f+.5f)|byte(h ? h->share : 0)<<16|byte(h ? h->growth/1.5f : .33f)<<24;
        s.normal=byte(normal[k].x*.5f+.5f)|byte(normal[k].z*.5f+.5f)<<8|byte(h ? h->wet : 0)<<16;
        piece->samples.push_back(s);
        if (!(x&1) && !(z&1)) {
          piece->coarse.push_back({height[k],uint8_t(byte(h ? h->share : 0))});
          flowers|=h && h->share>.05f && PlantDrift((glm::vec2(where)+glm::vec2(x,z)/float(PlantCells))*PlantTile,item.land.seed).x>.06f;
        }
      }
      Tile t;
      t.at=where;
      t.land=place;
      t.low=low;
      t.range=range;
      piece->tiles.push_back(t);
      Box box{glm::vec3(1e30f),glm::vec3(-1e30f),glm::normalize(mean),most,flowers};
      for (int c=0;c<4;++c) {
        const auto p=plan.World(glm::vec2(where+glm::ivec2(c&1,c>>1))*PlantTile);
        box.lo=glm::min(box.lo,glm::vec3(p.x-.1f,low-.05f,p.y-.1f));
        box.hi=glm::max(box.hi,glm::vec3(p.x+.1f,high,p.y+.1f));
      }
      piece->lo=glm::min(piece->lo,box.lo);
      piece->hi=glm::max(piece->hi,box.hi);
      piece->boxes.push_back(box);
      piece->area+=total/PlantSamples*PlantTile*PlantTile;
    }
  }

  if (look.trees>0 && !piece->tiles.empty()) for (int number=0;number<treesASquare;++number) {
    const auto spot=SpotOf(piece->at,number,item.land.seed);
    const auto chosen=[&](uint32_t hash) {return PlantUnit(PlantHash(hash+2u))<look.trees;};
    if (!chosen(spot.hash)) continue;
    bool free=true;
    for (int z=-1;z<=1 && free;++z) for (int x=-1;x<=1 && free;++x) for (int n=0;n<=number && free;++n) {
      if (!x && !z && n==number) continue;
      const auto other=SpotOf(piece->at+glm::ivec2(x,z),n,item.land.seed);
      free=other.rank>spot.rank || !chosen(other.hash) || glm::distance(other.at,spot.at)>.9f*(other.radius+spot.radius);
    }
    if (!free) continue;
    const auto cell=glm::ivec2(glm::round((spot.at-corner)/cellSide));
    const int column=cell.y*side+cell.x;
    for (int k=start[column+1]-1;k>=start[column];--k) {
      const auto& h=hits[k];
      if (h.share<.6f || h.edge<1.5f || h.stranger<1 || h.cover>0 || near[k]<beside || h.n.y<.866f || (!lanes.empty() && toRoad(h)<1.5f)) continue;
      const auto p=plan.World(spot.at);
      piece->trees.push_back({{p.x,h.y,p.y},spot.radius,PlantUnit(PlantHash(spot.hash+3u))});
      break;
    }
  }
  return piece;
}

// ---------------------------------------------------------------------------
// The picture for the distance
// ---------------------------------------------------------------------------
std::shared_ptr<const CoverPage> PlantPlaces::Job::Draw(std::pair<int,int> at,std::span<const std::shared_ptr<const Piece>> pieces) const {
  struct Layer {float height=-1e30f,share=0,most=0; uint32_t land=0;};
  constexpr int side0=CoverPage::side,layers=4;
  std::vector<Layer> stack(size_t(side0)*side0*layers);
  const glm::vec2 lo=glm::vec2(at.first,at.second)*CoverPage::metres,hi=lo+CoverPage::metres;
  float base=1e30f;
  bool any=false;
  for (const auto& piece:pieces) {
    if (piece->hi.x<lo.x || piece->hi.z<lo.y || piece->lo.x>hi.x || piece->lo.z>hi.y) continue;
    const auto& plan=lands[piece->land].plan;
    for (size_t k=0;k<piece->tiles.size();++k) {
      const auto& box=piece->boxes[k];
      const auto corner=glm::vec2(piece->tiles[k].at)*PlantTile;
      const glm::ivec2 a=glm::max(glm::ivec2(glm::floor((Flat(box.lo)-lo)/CoverPage::texel)),0),
                       b=glm::min(glm::ivec2(glm::ceil((Flat(box.hi)-lo)/CoverPage::texel)),side0-1);
      for (int z=a.y;z<=b.y;++z) for (int x=a.x;x<=b.x;++x) {
        const auto q=(plan.Local(lo+(glm::vec2(x,z)+.5f)*CoverPage::texel)-corner)/(2*cellSide);
        if (q.x<0 || q.y<0 || q.x>=coarseSide-1 || q.y>=coarseSide-1) continue;
        const int cx=int(q.x),cz=int(q.y);
        const auto* c=&piece->coarse[k*coarseSide*coarseSide+size_t(cz*coarseSide+cx)];
        const float u=q.x-cx,v=q.y-cz,w[4]={(1-u)*(1-v),u*(1-v),(1-u)*v,u*v};
        const Piece::Coarse s[4]={c[0],c[1],c[coarseSide],c[coarseSide+1]};
        float height=0,share=0;
        for (int n=0;n<4;++n) {height+=w[n]*s[n].height; share+=w[n]*s[n].share/255.f;}
        if (share<.01f) continue;
        for (int l=0;l<layers;++l) {
          auto& layer=stack[size_t(z*side0+x)*layers+l];
          if (layer.share>0 && std::abs(layer.height-height)>.7f) continue;
          if (share>layer.most) {layer.most=share; layer.land=piece->land; layer.height=height;}
          layer.share=std::min(1.f,layer.share+share);
          base=std::min(base,height);
          any=true;
          break;
        }
      }
    }
  }
  if (!any) return nullptr;
  auto page=std::make_shared<CoverPage>();
  page->at={at.first,at.second};
  page->base=std::floor(base)-1;
  for (size_t k=0;k<stack.size();k+=layers) {
    const Layer *top=nullptr,*low=nullptr;
    for (int l=0;l<layers;++l) if (const auto& s=stack[k+l];s.share>0) {
      if (!top || s.height>top->height) top=&s;
      if (!low || s.height<low->height) low=&s;
    }
    if (low==top) low=nullptr;
    const auto pack=[&](const Layer* s) {
      if (!s) return 0u;
      return std::min(s->land,2047u)|uint32_t(glm::clamp((s->height-page->base)/CoverPage::quantum,0.f,16383.f))<<11|uint32_t(s->share*127+.5f)<<25;
    };
    const size_t texel=k/layers;
    page->texels[2*texel]=pack(top);
    page->texels[2*texel+1]=pack(low);
  }
  return page;
}

// ---------------------------------------------------------------------------
// What to do next
// ---------------------------------------------------------------------------
PlantPlaces::PlantPlaces():ground_(std::make_shared<plant::Ground>()) {}
PlantPlaces::~PlantPlaces() {if (job_.valid()) job_.wait();}

namespace {
Plan PlanOf(const ShapeFrame& frame) {
  Plan plan;
  plan.origin=Flat(frame.origin);
  // A land on its side has no x in the plan. Its z is as good.
  const auto x=Flat(frame.rot[0]),z=Flat(frame.rot[2]);
  if (glm::length(x)>.2f) plan.axis=glm::normalize(x);
  else if (glm::length(z)>.2f) plan.axis=glm::normalize(glm::vec2(z.y,-z.x));
  return plan;
}
std::pair<int,int> ColumnOf(const ChunkKey& key) {return {key.x,key.z};}
} // namespace

void PlantPlaces::Look(const World& world) {
  const auto& layout=*world.layout;
  const auto& scene=*world.scene;
  const auto* terrain=world.field->Land();
  auto rules=std::make_shared<Rules>();

  // The lands as built. A land that says nothing follows the level.
  std::vector<glm::vec2> heights(lands_.size(),glm::vec2(0));
  std::vector<const TerrainField::Form*> forms(lands_.size());
  rules->grows.assign(lands_.size(),false);
  const auto level=scene.render.plants.cover;
  const auto add=[&](uint32_t id,const PlantCover& cover,const Plan& plan,const TerrainField::Form* form) {
    if (!place_.contains(id)) {
      if (lands_.size()>=2047) return;
      place_[id]=uint32_t(lands_.size());
      lands_.push_back({id});
      heights.emplace_back(0);
      forms.push_back(nullptr);
      rules->grows.push_back(false);
    }
    const auto at=place_[id];
    rules->grows[at]=cover.Grows();
    lands_[at]={id,plan,cover.Look(),PlantHash(id*0x9e3779b1u+uint32_t(cover.seed))&0xffffffu};
    heights[at]=cover.heights;
    forms[at]=form;
  };
  add(0,level,{},nullptr);
  if (terrain) for (const auto& form:terrain->Forms()) {
    if (form.settings.kind!=TerrainKind::Landmass) {
      rules->elements[form.id]={form.settings.solidPath ? Rules::SolidPath : Rules::Path,0};
      continue;
    }
    const auto shape=std::find_if(layout.shapes.begin(),layout.shapes.end(),[&](const auto& s) {return s.id==form.id;});
    if (shape==layout.shapes.end()) continue;
    const auto& own=shape->terrain.plants;
    add(form.id,own.preset.empty() ? level : own,PlanOf(form.frame),&form);
    rules->elements[form.id]={Rules::Landmass,place_.contains(form.id) ? place_[form.id] : 0};
    for (const auto* name:{&form.settings.material,&form.settings.relief.turf}) rules->carries.insert(*name);
  }
  for (const auto& s:layout.shapes) if (s.mode==ShapeMode::Carve && !s.IsTerrain()) rules->elements[s.id]={Rules::Cut,0};
  for (const auto& c:layout.chambers) rules->elements[c.id]={Rules::Cut,0};
  for (const auto& p:layout.passages) rules->elements[p.id]={Rules::Cut,0};
  rules->base=scene.materials.rock;
  rules->carries.insert(rules->base);
  rules->carries.insert("");
  const TexturePages none;
  rules->cliff=scene.materials.ResolveCliff(none);
  rules->snow=scene.materials.ResolveSnow(none);
  Hash water;
  for (const auto& w:scene.render.water.bodies) if (w.enabled) {
    const float turn=glm::radians(w.turnDeg);
    rules->water.push_back({w.position,.5f*w.size,{std::cos(turn),-std::sin(turn)},w.Endless()});
    water.Add(w.position).Add(w.size).Add(w.turnDeg);
  }

  // Bodies that stand still. What can be pushed around bends plants instead.
  std::map<uint32_t,std::shared_ptr<const Solid>> solids;
  const bool grows=std::find(rules->grows.begin(),rules->grows.end(),true)!=rules->grows.end();
  if (grows) {
    const auto geometry=scene.Geometry();
    for (const auto& o:scene.objects) {
      if (!o.collides || o.mobility==Mobility::Movable) continue;
      const bool standalone=o.brushType==BrushType::Standalone,model=standalone && !o.model.empty();
      std::shared_ptr<const MeshData> mesh;
      if (!standalone) {
        const auto found=geometry->surfaces.find(o.id);
        if (found==geometry->surfaces.end()) continue;
        mesh=found->second;
      }
      Hash key;
      key.Add(uint64_t(reinterpret_cast<uintptr_t>(mesh.get()))).Add(uint64_t(o.shape)).Add(o.model).Add(o.modelId);
      if (standalone) key.Add(o.transform.position).Add(o.transform.rotationDeg).Add(o.transform.scale);
      if (const auto old=solids_.find(o.id);old!=solids_.end() && old->second->key==key.value) {solids[o.id]=old->second; continue;}
      auto solid=std::make_shared<Solid>();
      solid->key=key.value;
      solid->building=!model;
      solid->mesh=mesh;
      if (model) {
        StaticMesh found;
        if (!ModelCollision(scene,o,found)) continue;
        solid->positions=std::move(found.positions);
        solid->indices=std::move(found.indices);
      } else {
        const auto& data=standalone ? UnitMesh(o.shape) : *mesh;
        const auto m=standalone ? ToMatrix(o.transform) : glm::mat4(1);
        for (const auto& v:data.vertices) solid->positions.push_back(glm::vec3(m*glm::vec4(v.position,1)));
        solid->indices=data.indices;
      }
      for (const auto& p:solid->positions) solid->box.Expand(p);
      if (solid->box.Valid()) solids[o.id]=std::move(solid);
    }
  }
  solids_=std::move(solids);

  // Everything one square depends on. Only squares whose number differs are made again.
  Hash all;
  for (const auto& name:rules->carries) all.Add(name);
  all.Add(glm::vec3(rules->cliff.limits)).Add(glm::vec3(rules->snow.limits)).Add(rules->snow.limits.w).Add(water.value);
  std::map<std::pair<int,int>,uint64_t> columns;
  const float chunk=layout.params.voxelSize*kChunkCells;
  glm::vec2 lo(1e30f),hi(-1e30f);
  for (const auto& [at,list]:columns_) {
    // The order of chunks in a map says nothing, so the sum counts.
    uint64_t sum=0;
    for (const auto& rock:list) sum+=Hash().Add(uint64_t(rock.key.y)).Add(rock.revision).value;
    columns[at]=sum;
    lo=glm::min(lo,glm::vec2(at.first,at.second)*chunk);
    hi=glm::max(hi,glm::vec2(at.first+1,at.second+1)*chunk);
  }
  std::map<Key,Square> squares;
  if (!columns.empty()) for (uint32_t place=0;place<lands_.size();++place) {
    if (!rules->grows[place]) continue;
    const auto& land=lands_[place];
    const auto* form=forms[place];
    if (place && !form) continue;
    auto from=lo,to=hi;
    if (form) {from=glm::max(from,Flat(form->bounds.min)); to=glm::min(to,Flat(form->bounds.max));}
    if (from.x>=to.x || from.y>=to.y) continue;
    glm::vec2 a(1e30f),b(-1e30f);
    for (int c=0;c<4;++c) {
      const auto p=land.plan.Local({c&1 ? to.x : from.x,c&2 ? to.y : from.y});
      a=glm::min(a,p);
      b=glm::max(b,p);
    }
    Hash own;
    own.Add(all.value).Add(land.plan.origin).Add(land.plan.axis).Add(land.look.slope).Add(land.look.edge).Add(land.look.trees).Add(heights[place]).Add(uint64_t(land.seed));
    const glm::ivec2 first(glm::floor(a/pieceSide)),last(glm::floor((b-.001f)/pieceSide));
    for (int z=first.y;z<=last.y;++z) for (int x=first.x;x<=last.x;++x) {
      Aabb box;
      for (int c=0;c<4;++c) {
        const auto p=land.plan.World(glm::vec2(x+(c&1),z+(c>>1))*pieceSide);
        box.Expand({p.x,0,p.y});
      }
      if (box.max.x<from.x || box.max.z<from.y || box.min.x>to.x || box.min.z>to.y) continue;
      box=box.Inflated(reach*1.42f);
      Hash h=own;
      bool rock=false;
      for (int cz=int(std::floor(box.min.z/chunk));cz<=int(std::floor(box.max.z/chunk));++cz)
        for (int cx=int(std::floor(box.min.x/chunk));cx<=int(std::floor(box.max.x/chunk));++cx)
          if (const auto found=columns.find({cx,cz});found!=columns.end()) {h.Add(found->second); rock=true;}
      if (!rock) continue;
      const auto touches=[&](const Aabb& o) {return o.min.x<=box.max.x && o.max.x>=box.min.x && o.min.z<=box.max.z && o.max.z>=box.min.z;};
      for (const auto& [id,solid]:solids_) if (touches(solid->box)) h.Add(uint64_t(id)).Add(solid->key);
      if (terrain) for (const auto& f:terrain->Forms()) if (touches(f.bounds)) {
        if (!f.spans.empty()) h.Add(f.key);
        else if (const auto found=place_.find(f.id);found!=place_.end()) h.Add(uint64_t(f.id)).Add(uint64_t(rules->grows[found->second]));
      }
      const Key key{place,x,z};
      auto& s=squares[key];
      if (const auto old=squares_.find(key);old!=squares_.end()) s=old->second;
      s.wanted=h.value|1;
    }
  }
  // Ground of the level itself and of lands that went away.
  std::set<std::pair<int,int>> gone;
  for (const auto& [key,s]:squares_) if (s.piece && !squares.contains(key)) for (const auto& [at,page]:pages_) {
    const auto low=glm::vec2(at.first,at.second)*CoverPage::metres;
    if (s.piece->lo.x<=low.x+CoverPage::metres && s.piece->hi.x>=low.x && s.piece->lo.z<=low.y+CoverPage::metres && s.piece->hi.z>=low.y) gone.insert(at);
  }
  squares_=std::move(squares);
  if (!gone.empty()) {
    Job job;
    job.lands=lands_;
    for (const auto& [key,s]:squares_) if (s.piece && !s.piece->tiles.empty()) job.around.push_back(s.piece);
    for (const auto& at:gone) if (auto page=job.Draw(at,job.around)) pages_[at]=page; else pages_.erase(at);
  }
  rules_=rules;
}

std::shared_ptr<const PlantPlaces::Faces> PlantPlaces::FacesOf(const Rock& rock) {
  auto& kept=faces_[rock.key];
  kept.used=turn_;
  if (kept.faces && kept.revision==rock.revision) return kept.faces;
  auto out=std::make_shared<Faces>();
  const auto& chunk=*rock.mesh;
  const auto& v=chunk.mesh.vertices;
  const auto& at=chunk.mesh.indices;
  const auto foreign=[&](const std::string& name) {return rules_->carries.contains(name) ? 0.f : 1.f;};
  const bool coats=chunk.palette.Active();
  const float coat[2]={coats ? foreign(chunk.palette.names[0]) : 0.f,coats ? foreign(chunk.palette.names[1]) : 0.f};
  const auto add=[&](size_t first,size_t end,float base) {
    for (size_t k=first;k+2<end;k+=3) {
      const Vertex* t[3]={&v[at[k]],&v[at[k+1]],&v[at[k+2]]};
      const auto up=glm::cross(t[1]->position-t[0]->position,t[2]->position-t[0]->position);
      const float size=glm::length(up);
      if (up.y<-.1f*size) out->down.push_back({t[0]->position,t[1]->position,t[2]->position});
      if (!(up.y>.3f*size)) continue; // walls hold no ground
      Faces::Face f;
      for (int c=0;c<3;++c) {
        f.p[c]=t[c]->position;
        f.n[c]=t[c]->normal;
        const auto paint=coats ? glm::clamp(glm::unpackHalf2x16(t[c]->texcoord),0.f,1.f) : glm::vec2(0);
        f.foreign[c]=paint.x*coat[0]+paint.y*coat[1]+std::max(0.f,1-paint.x-paint.y)*base;
      }
      out->up.push_back(f);
    }
  };
  if (chunk.terrainSlots.empty()) add(0,at.size(),0);
  else for (const auto& run:chunk.terrainSlots) add(run.first,std::min(at.size(),size_t(run.first)+run.count),coats ? 0.f : foreign(run.slot));
  kept.revision=rock.revision;
  kept.faces=out;
  return out;
}

void PlantPlaces::Start(const World& world) {
  struct Next {float away; Key key; bool fine;};
  std::vector<Next> next;
  const bool all=squares_.size()<=mostFine;
  for (auto& [key,s]:squares_) {
    const auto [place,x,z]=key;
    const float away=glm::distance(lands_[place].plan.World((glm::vec2(x,z)+.5f)*pieceSide),Flat(world.eye));
    const bool fine=all || away<fineReach;
    if (s.built!=s.wanted || (fine && !s.fine)) next.push_back({away,key,fine});
    else if (!fine && s.fine && away>fineReach+40 && s.piece && !s.piece->samples.empty()) {
      auto lean=std::make_shared<Piece>(*s.piece);
      lean->samples={};
      s.piece=lean;
      s.fine=false;
    }
  }
  waiting_=next.size();
  if (next.empty()) {
    if (++turn_-worked_>120) faces_.clear(); // the next drag wants them again, a finished level does not
    return;
  }
  worked_=turn_;
  std::sort(next.begin(),next.end(),[](const Next& a,const Next& b) {return a.away!=b.away ? a.away<b.away : a.key<b.key;});
  auto job=std::make_unique<Job>();
  job->field=world.field;
  job->rules=rules_;
  job->lands=lands_;
  const float chunk=world.layout->params.voxelSize*kChunkCells;
  const auto begin=std::chrono::steady_clock::now();
  ++turn_;
  for (const auto& n:next) {
    // Reading the rock takes this thread's time, so there is a limit a frame.
    if (job->items.size()>=64 || (!job->items.empty() && std::chrono::steady_clock::now()-begin>std::chrono::microseconds(2500))) break;
    auto& item=job->items.emplace_back();
    const auto [place,x,z]=n.key;
    const auto& s=squares_.at(n.key);
    item.key=n.key;
    item.wanted=s.wanted;
    item.fine=n.fine;
    item.land=lands_[place];
    item.old=s.piece;
    const auto* shape=[&]()->const PlantCover* {
      if (place) for (const auto& c:world.layout->shapes) if (c.id==item.land.id && !c.terrain.plants.preset.empty()) return &c.terrain.plants;
      return &world.scene->render.plants.cover;
    }();
    item.heights=shape->heights;
    Aabb box;
    for (int c=0;c<4;++c) {
      const auto p=item.land.plan.World(glm::vec2(x+(c&1),z+(c>>1))*pieceSide);
      box.Expand({p.x,0,p.y});
    }
    box=box.Inflated(reach*1.42f);
    for (int cz=int(std::floor(box.min.z/chunk));cz<=int(std::floor(box.max.z/chunk));++cz)
      for (int cx=int(std::floor(box.min.x/chunk));cx<=int(std::floor(box.max.x/chunk));++cx)
        if (const auto found=columns_.find({cx,cz});found!=columns_.end()) for (const auto& rock:found->second) item.faces.push_back(FacesOf(rock));
    for (const auto& [id,solid]:solids_)
      if (solid->box.min.x<=box.max.x && solid->box.max.x>=box.min.x && solid->box.min.z<=box.max.z && solid->box.max.z>=box.min.z) item.solids.push_back(solid);
  }
  if (faces_.size()>192) std::erase_if(faces_,[&](const auto& e) {return e.second.used!=turn_;});
  std::set<Key> mine;
  for (const auto& item:job->items) mine.insert(item.key);
  for (const auto& [key,s]:squares_) if (s.piece && !s.piece->tiles.empty() && !mine.contains(key)) job->around.push_back(s.piece);

  job_=std::async(std::launch::async,[job=std::move(job)]() mutable {
    std::atomic<size_t> at{0};
    std::atomic<int64_t> spent{0};
    const auto work=[&] {
      for (size_t k;(k=at++)<job->items.size();) {
        const auto from=std::chrono::steady_clock::now();
        auto& item=job->items[k];
        auto made=job->Make(item);
        // The same as before: keep the old one, so nobody has to send it again.
        const auto same=[](const auto& a,const auto& b) {return a.size()==b.size() && (a.empty() || !std::memcmp(a.data(),b.data(),a.size()*sizeof(a[0])));};
        const bool kept=item.old && item.old->land==made->land && same(item.old->tiles,made->tiles) && same(item.old->samples,made->samples) &&
                        item.old->boxes==made->boxes && item.old->trees==made->trees; // these two are in the world and move with the land
        item.made=kept ? item.old : made;
        spent+=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-from).count();
      }
    };
    {
      const auto count=std::clamp(std::thread::hardware_concurrency()/2,1u,8u);
      std::vector<std::jthread> helpers;
      for (unsigned k=1;k<count && k<job->items.size();++k) helpers.emplace_back(work);
      work();
    }
    job->ms=double(spent)*1e-3;
    for (const auto& item:job->items) {
      if (item.made!=item.old) for (const auto* piece:{item.old.get(),item.made.get()}) if (piece && !piece->tiles.empty())
        for (int z=int(std::floor(piece->lo.z/CoverPage::metres));z<=int(std::floor(piece->hi.z/CoverPage::metres));++z)
          for (int x=int(std::floor(piece->lo.x/CoverPage::metres));x<=int(std::floor(piece->hi.x/CoverPage::metres));++x) job->pages.insert({x,z});
      if (!item.made->tiles.empty()) job->around.push_back(item.made);
    }
    for (const auto& page:job->pages) job->drawn.push_back({page,job->Draw(page,job->around)});
    return std::move(job);
  });
}

bool PlantPlaces::Collect() {
  if (!job_.valid() || job_.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return false;
  const auto job=job_.get();
  for (auto& item:job->items) {
    const auto s=squares_.find(item.key);
    if (s==squares_.end()) continue; // its land went away meanwhile
    s->second.built=item.wanted;
    s->second.piece=item.made;
    s->second.fine=true;
  }
  for (auto& [at,page]:job->drawn) if (page) pages_[at]=page; else pages_.erase(at);
  made_+=job->items.size();
  if (!job->items.empty()) ms_=job->ms/double(job->items.size());
  return true;
}

void PlantPlaces::Publish() {
  auto next=std::make_shared<plant::Ground>();
  next->lands=lands_;
  for (const auto& [key,s]:squares_) if (s.piece && !s.piece->tiles.empty()) {
    next->pieces.push_back(s.piece);
    next->area+=s.piece->area;
  }
  for (const auto& [at,page]:pages_) next->pages.push_back(page);
  next->version=++version_;
  ground_=std::move(next);
}

bool PlantPlaces::Update(const World& world) {
  if (!world.layout || !world.scene || !world.field) return false;
  bool changed=Collect();
  if (!known_ || world.revision!=rock_) {
    std::vector<Rock> rock;
    world.rock(rock);
    columns_.clear();
    for (const auto& r:rock) if (!r.mesh->mesh.indices.empty()) columns_[ColumnOf(r.key)].push_back(r);
    for (auto& [at,list]:columns_) std::sort(list.begin(),list.end(),[](const Rock& a,const Rock& b) {return a.key.y<b.key.y;});
    rock_=world.revision;
    inputs_=0;
    known_=true;
  }
  // Anything a square could depend on, or its colours.
  Hash h;
  h.Add(json(world.scene->render.plants.cover).dump());
  for (const auto& s:world.layout->shapes) if (s.terrain.kind==TerrainKind::Landmass) {
    const auto& p=s.terrain.plants;
    h.Add(uint64_t(s.id)).Add(p.preset).Add(p.amount).Add(p.height).Add(p.flowers).Add(p.wild).Add(p.dry).Add(p.steepest).Add(p.heights).Add(uint64_t(p.seed));
  }
  const auto& scene=*world.scene;
  for (const auto& o:scene.objects) if (o.collides)
    h.Add(uint64_t(o.id)).Add(uint64_t(o.brushType)).Add(uint64_t(o.mobility)).Add(o.transform.position).Add(o.transform.rotationDeg).Add(o.transform.scale).Add(o.model);
  h.Add(uint64_t(reinterpret_cast<uintptr_t>(scene.geometry.get())));
  for (const auto& w:scene.render.water.bodies) h.Add(uint64_t(w.enabled)).Add(w.position).Add(w.size).Add(w.turnDeg);
  h.Add(scene.materials.rock).Add(uint64_t(scene.materials.cliff.enabled)).Add(scene.materials.cliff.slope).Add(scene.materials.cliff.slopeFade).Add(scene.materials.cliff.weathering);
  h.Add(uint64_t(scene.materials.snow.enabled)).Add(scene.materials.snow.elevation).Add(scene.materials.snow.transition).Add(scene.materials.snow.slope).Add(scene.materials.snow.slopeFade);
  if (h.value!=inputs_) {
    const auto before=lands_;
    const size_t had=squares_.size();
    const auto carried=rules_ ? rules_->carries : std::set<std::string>{};
    Look(world);
    if (rules_->carries!=carried) faces_.clear();
    inputs_=h.value;
    changed|=before!=lands_ || had!=squares_.size();
  }
  if (!job_.valid()) Start(world);
  if (changed) Publish();
  return changed;
}

void PlantPlaces::Finish(const World& world) {
  for (Update(world);job_.valid();Update(world)) job_.wait();
  faces_.clear();
}
} // namespace cave::carver
