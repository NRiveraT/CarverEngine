#include "States.h"

#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace cave {
// Animation Boards as they were saved until December 2026.
struct OldState { std::string name,clip; float x=240,y=40; bool loop=true; float speed=1; };
BOOST_DESCRIBE_STRUCT(OldState,(),(name,clip,x,y,loop,speed))
struct OldEdge { int from=0,to=0,input=0; bool less=false; float threshold=.5f,seconds=.15f; };
BOOST_DESCRIBE_STRUCT(OldEdge,(),(from,to,input,less,threshold,seconds))
struct OldBoard {
  std::vector<OldState> states;
  std::vector<OldEdge> edges;
  float baseX=15,baseY=40;
  std::string name,modelId,modelName;
  JointPose output;
  std::string run,layerClip,layerBone,aimBone,ikTip,socket;
  float walkAt=2,runAt=5,transition=.15f,marker=.5f;
  bool locomotion=false,driveRoot=false;
};
BOOST_DESCRIBE_STRUCT(OldBoard,(),(name,modelId,modelName,output,locomotion,run,walkAt,runAt,transition,marker,layerClip,layerBone,aimBone,ikTip,socket,driveRoot,states,edges,baseX,baseY))

namespace {

std::string Lower(std::string s) { for (auto& c:s) c=char(std::tolower(static_cast<unsigned char>(c))); return s; }
bool Has(const std::string& s,std::initializer_list<const char*> words)
{
  return std::any_of(words.begin(),words.end(),[&](auto* w){return s.find(w)!=std::string::npos;});
}

// --- files -----------------------------------------------------------------
// Members that are as usual stay out of the file, so that people can read and write it.
template<class T> json Short(const T& v)
{
  if constexpr (kDescribedStruct<T>) {
    static const T usual{};
    json out=json::object();
    boost::mp11::mp_for_each<boost::describe::describe_members<T,boost::describe::mod_public>>([&](auto d) {
      const auto& m=v.*d.pointer;
      if (std::string_view(d.name)=="name" || !inspect::Same(m,usual.*d.pointer)) out[d.name]=Short(m);
    });
    return out;
  } else if constexpr (inspect::kIsVector<T>) {
    json out=json::array();
    for (const auto& x:v) out.push_back(Short(x));
    return out;
  } else if constexpr (std::is_same_v<T,float>) return std::round(double(v)*1e5)/1e5;
  else return json(v);
}

StateSet Converted(const OldBoard& old)
{
  StateSet set;
  set.name=old.name;
  set.modelId=old.modelId;
  set.modelName=old.modelName;
  set.smooth=old.transition;
  set.lockedRoot=old.output.lockedRoot;
  set.driveRoot=old.driveRoot;
  set.marker=old.marker;
  set.aimBone=old.aimBone;
  set.ikTip=old.ikTip;
  set.socket=old.socket;
  BodyLayer body;
  std::vector<std::string> names;
  const auto unique=[&](std::string name) {
    if (name.empty() || name=="any") name="State";
    const auto stem=name;
    for (int i=2;std::find(names.begin(),names.end(),name)!=names.end();++i) name=stem+" "+std::to_string(i);
    names.push_back(name);
    return name;
  };
  BodyState base;
  base.name="Move";
  for (const auto& s:old.states) if (s.name==base.name) base.name="Base";
  unique(base.name);
  base.moves.push_back({old.output.clip});
  base.loop=old.output.loop;
  base.speed=old.output.speed;
  base.x=old.baseX;base.y=old.baseY;
  if (old.locomotion) {
    base.by="speed";
    base.steps=base.loop;
    base.moves.push_back({old.output.blendClip,old.walkAt});
    base.moves.push_back({old.run,old.runAt});
  } else if (!old.output.blendClip.empty()) {
    base.by="blend";
    base.moves.push_back({old.output.blendClip,1});
    set.values.push_back({"blend","number",old.output.blend,0,1});
  }
  body.states.push_back(base);
  for (const auto& s:old.states) {
    BodyState n;
    n.name=unique(s.name);
    n.moves.push_back({s.clip});
    n.loop=s.loop;
    n.speed=s.speed;
    n.x=s.x;n.y=s.y;
    body.states.push_back(n);
  }
  for (const auto& e:old.edges) {
    if (e.from<0 || e.to<0 || e.from>=int(names.size()) || e.to>=int(names.size())) continue;
    StateArrow a;
    a.from=names[e.from];
    a.to=names[e.to];
    a.seconds=e.seconds;
    const char* compare=e.less?"below":"atleast";
    switch (e.input) {
      case 0:a.when={{"speed",compare,e.threshold}};break;
      case 1:a.when={{"signal",compare,e.threshold}};break;
      case 2:a.when={{"falling",e.less?"no":"yes"}};break;
      case 3:a.when={{"rise",compare,e.threshold}};break;
      default:a.when={{"finished","atmost",e.threshold}};break;
    }
    body.arrows.push_back(a);
  }
  if (std::any_of(old.edges.begin(),old.edges.end(),[](auto& e){return e.input==1;})) set.values.push_back({"signal","number",0,0,1});
  set.layers.push_back(body);
  if (!old.layerClip.empty() && !old.layerBone.empty()) {
    BodyLayer layer;
    layer.name="Layer";
    layer.mask=old.layerBone;
    layer.weightBy="layer";
    BodyState s;
    s.name=old.layerClip;
    s.moves.push_back({old.layerClip});
    layer.states.push_back(s);
    set.layers.push_back(layer);
    set.values.push_back({"layer","number",0,0,1});
  }
  return set;
}

} // namespace

const std::string& AutoRoot(const Skeleton& rig)
{
  if (!rig.topKnown) {
    rig.topKnown=true;
    Skeleton::Leg legs[2];
    if (rig.Legs(legs)) if (const int hips=rig.nodes[legs[0].thigh].parent;hips>=0 && rig.nodes[hips].parent>=0)
      rig.topBone=rig.nodes[rig.nodes[hips].parent].name;
  }
  return rig.topBone;
}

const std::vector<BodyValue>& BodyValues()
{
  static const std::vector<BodyValue> list={
    {"speed","number",0,8,"How fast the body goes over the ground, metres per second"},
    {"forward","number",-4,8,"Speed to where the body looks, metres per second, below 0 backwards"},
    {"side","number",-4,4,"Speed to the right of the body, metres per second"},
    {"falling","switch",0,1,"In the air after a jump or over an edge"},
    {"rise","number",-10,10,"Metres per second upwards"},
    {"hard","switch",0,1,"The last landing was a hard one, see Movement: Hard landing from"},
    {"ground","switch",0,1,"Stands on something"},
    {"crouch","switch",0,1,"Wants to be small"},
    {"swim","switch",0,1,"The water carries the body"},
    {"water","number",0,3,"Metres of water above the feet, 0 on dry land"},
    {"turn","number",-360,360,"How fast the body turns, degrees per second"},
    {"look","number",-90,90,"How far the head looks to the side, degrees"}};
  return list;
}

StateValue ValueOf(const StateSet& set,const std::string& name)
{
  for (const auto& v:set.values) if (v.name==name) return v;
  for (const auto& v:BodyValues()) if (name==v.name) return {name,v.kind,name=="ground"?1.f:0.f,v.least,v.most};
  return {name};
}

const std::vector<std::string>& MaskNames()
{
  static const std::vector<std::string> names={"whole body","upper body","right arm","left arm","head"};
  return names;
}

const std::vector<float>& MaskOf(const Skeleton& rig,const std::string& name)
{
  if (const auto it=rig.masks.find(name);it!=rig.masks.end()) return it->second;
  const auto& nodes=rig.nodes;
  std::vector<float> out(nodes.size(),0);
  const auto below=[&](int top,float weight) {
    std::vector<bool> in(nodes.size());
    for (size_t i=0;i<nodes.size();++i) {
      in[i]=int(i)==top || (nodes[i].parent>=0 && in[nodes[i].parent]);
      if (in[i]) out[i]=weight;
    }
  };
  const auto find=[&](std::initializer_list<const char*> words,int side=-1) {
    for (size_t i=0;i<nodes.size();++i) {
      const auto n=Lower(nodes[i].name);
      if (Has(n,words) && !Has(n,{"ik_","fore","lower"}) && (side<0 || Skeleton::SideOf(n)==side)) return int(i);
    }
    return -1;
  };
  if (name=="whole body" || name.empty()) std::fill(out.begin(),out.end(),1.f);
  else if (name=="upper body") {
    // The back turns more and more, so that the hips keep walking and nothing breaks in the middle.
    int spine=find({"spine","chest","torso"});
    if (spine<0) spine=find({"clavicle","shoulder","arm"});
    if (spine>=0) below(spine,1.f/3);
    for (size_t i=0;i<nodes.size();++i) if (int(i)!=spine && nodes[i].parent>=0 && out[nodes[i].parent]>0) {
      const bool back=Has(Lower(nodes[i].name),{"spine","chest"});
      out[i]=back?std::min(1.f,out[nodes[i].parent]+1.f/3):1.f;
    }
  } else if (name=="right arm" || name=="left arm") {
    const int side=name[0]=='r';
    int arm=find({"clavicle","shoulder"},side);
    if (arm<0) arm=find({"arm"},side);
    if (arm>=0) below(arm,1);
  } else if (name=="head") {
    int head=find({"neck"});
    if (head<0) head=find({"head"});
    if (head>=0) below(head,1);
  } else for (size_t i=0;i<nodes.size();++i) if (nodes[i].name==name) {below(int(i),1);break;}
  return rig.masks.emplace(name,std::move(out)).first->second;
}

const Skeleton::Clip* NearestMove(const Skeleton& rig,const std::string& name,bool* exact)
{
  const auto* clip=name.empty()?nullptr:rig.FindClip(name);
  if (exact) *exact=clip && (rig.OwnClip(name) || HasMove(name));
  if (clip || name.empty()) return clip;
  static const std::map<std::string,std::vector<const char*>> near={
    {"sprint",{"run"}},{"leap",{"jump"}},{"land_hard",{"land"}},{"crouch_walk",{"crouch_idle","walk"}},{"crouch_idle",{"idle"}},
    {"walk_back",{"walk"}},{"strafe_left",{"walk"}},{"strafe_right",{"walk"}},{"carry_walk",{"walk"}},{"push",{"walk"}},
    {"kick",{"punch"}},{"punch",{"wave"}},{"talk",{"wave"}},{"point",{"wave"}},{"swim",{"swim_idle","walk"}},{"swim_idle",{"fall","idle"}},{"climb",{"walk"}},
    {"fall_down",{"land"}},{"get_up",{"land"}},{"sit_down",{"land"}},{"jump",{"leap"}},{"fall",{"leap"}},{"run",{"walk"}}};
  if (const auto it=near.find(name);it!=near.end()) for (auto* other:it->second) if (auto* found=NearestMove(rig,other)) return found;
  for (const char* usual:{"idle","Idle"}) if (auto* found=rig.FindClip(usual)) return found;
  return rig.clips.empty()?nullptr:&rig.clips.front();
}

bool Asks(const StateSet& set,const std::string& value)
{
  for (const auto& l:set.layers) {
    for (const auto& s:l.states) if (s.by==value || s.byY==value || s.time==value) return true;
    for (const auto& a:l.arrows) for (const auto& c:a.when) if (c.value==value) return true;
  }
  return false;
}

int StateAt(const BodyLayer& layer,const std::string& name)
{
  for (size_t i=0;i<layer.states.size();++i) if (layer.states[i].name==name) return int(i);
  return -1;
}
void RenameState(BodyLayer& layer,int state,const std::string& name)
{
  if (state<0 || state>=int(layer.states.size()) || name.empty() || name=="any" || StateAt(layer,name)>=0) return;
  const auto old=layer.states[state].name;
  layer.states[state].name=name;
  for (auto& a:layer.arrows) {
    if (a.from==old) a.from=name;
    if (a.to==old) a.to=name;
  }
}
void EraseState(BodyLayer& layer,int state)
{
  if (state<0 || state>=int(layer.states.size())) return;
  const auto name=layer.states[state].name;
  layer.states.erase(layer.states.begin()+state);
  std::erase_if(layer.arrows,[&](const StateArrow& a){return a.from==name || a.to==name;});
}

std::string Sentence(const StateSet& set,const Condition& c)
{
  char number[32];
  std::snprintf(number,sizeof(number),"%.4g",c.number);
  if (c.value=="finished") return c.number>0?std::string(number)+" s before the move is over":"the move is over";
  const auto name=c.value=="time"?std::string("time in this state"):c.value;
  if (c.is=="sent") return c.value+" is sent";
  if (c.is=="yes") return c.value;
  if (c.is=="no") return "not "+c.value;
  const char* word=c.is=="above"?"above":c.is=="atleast"?"at least":c.is=="below"?"below":c.is=="atmost"?"at most":"exactly";
  (void)set;
  return name+" "+word+" "+number;
}
std::string Sentence(const StateSet& set,const StateArrow& a)
{
  if (a.when.empty()) return "at once";
  std::string out="when ";
  for (size_t i=0;i<a.when.size();++i) out+=(i?(a.any?" or ":" and "):"")+Sentence(set,a.when[i]);
  return out;
}

std::vector<std::string> Problems(const StateSet& set,const Skeleton* rig)
{
  std::vector<std::string> out;
  if (set.name.empty()) out.push_back("The set needs a name.");
  if (set.layers.empty() || set.layers[0].states.empty()) out.push_back("The body has no state yet. Add one.");
  std::vector<std::string> told;
  for (size_t l=0;l<set.layers.size();++l) {
    const auto& layer=set.layers[l];
    for (size_t i=0;i<layer.states.size();++i) {
      const auto& s=layer.states[i];
      if (s.name.empty()) out.push_back("A state in "+layer.name+" has no name.");
      if (StateAt(layer,s.name)!=int(i)) out.push_back("Two states in "+layer.name+" are called "+s.name+".");
      if (!l && s.moves.empty()) out.push_back(s.name+" has no move.");
      if (s.moves.size()>1 && s.by.empty()) out.push_back(s.name+" has several moves. Choose the value that mixes them.");
      if (rig) for (const auto& m:s.moves) {
        bool exact=true;
        const auto* clip=NearestMove(*rig,m.clip,&exact);
        if (exact || std::find(told.begin(),told.end(),m.clip)!=told.end()) continue;
        told.push_back(m.clip);
        out.push_back("There is no move \""+m.clip+"\" yet"+(clip?", "+clip->name+" is shown instead.":"."));
      }
    }
    for (const auto& a:layer.arrows) {
      if (a.from!="any" && StateAt(layer,a.from)<0) out.push_back("An arrow in "+layer.name+" starts at "+a.from+", which is not there.");
      if (StateAt(layer,a.to)<0) out.push_back("An arrow in "+layer.name+" goes to "+a.to+", which is not there.");
    }
    if (rig) {
      const auto& mask=MaskOf(*rig,layer.mask);
      if (std::none_of(mask.begin(),mask.end(),[](float w){return w>0;})) out.push_back("This body has no part \""+layer.mask+"\".");
    }
  }
  return out;
}

// --- mixing ----------------------------------------------------------------
namespace {
// Mixing by two values, from the older GameEngine: Bowyer-Watson triangles, each point added in turn.
using Triangle=std::array<int,3>;
double Cross(glm::dvec2 a,glm::dvec2 b,glm::dvec2 c) { return (b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x); }
bool InCircle(glm::dvec2 a,glm::dvec2 b,glm::dvec2 c,glm::dvec2 p)
{
  const auto da=a-p,db=b-p,dc=c-p;
  return glm::dot(da,da)*(db.x*dc.y-dc.x*db.y)-glm::dot(db,db)*(da.x*dc.y-dc.x*da.y)+glm::dot(dc,dc)*(da.x*db.y-db.x*da.y)>0;
}
std::vector<Triangle> Triangulate(std::vector<glm::dvec2> at)
{
  const int count=int(at.size());
  auto lo=at[0],hi=at[0];
  for (const auto& p:at) {lo=glm::min(lo,p);hi=glm::max(hi,p);}
  const double size=std::max(hi.x-lo.x,hi.y-lo.y)+1;
  const auto mid=(lo+hi)*.5;
  at.push_back(mid+glm::dvec2(-200*size,-100*size));
  at.push_back(mid+glm::dvec2(200*size,-100*size));
  at.push_back(mid+glm::dvec2(0,200*size));
  std::vector<Triangle> all={{count,count+1,count+2}};
  for (int p=0;p<count;++p) {
    std::vector<std::array<int,2>> edges;
    std::erase_if(all,[&](const Triangle& t) {
      if (!InCircle(at[t[0]],at[t[1]],at[t[2]],at[p])) return false;
      for (int e=0;e<3;++e) edges.push_back({t[e],t[(e+1)%3]});
      return true;
    });
    for (const auto& e:edges)
      if (std::none_of(edges.begin(),edges.end(),[&](auto& o){return o[0]==e[1] && o[1]==e[0];})) all.push_back({e[0],e[1],p});
  }
  std::erase_if(all,[&](const Triangle& t){return t[0]>=count || t[1]>=count || t[2]>=count;});
  return all;
}
} // namespace

std::vector<float> MixWeights(const std::vector<MixPoint>& points,bool two,float x,float y)
{
  std::vector<float> out(points.size(),0);
  if (points.empty()) return out;
  // Each place once: a second point on the same spot has nothing to mix.
  std::vector<glm::dvec2> at;
  std::vector<int> from;
  for (size_t i=0;i<points.size();++i) {
    const glm::dvec2 here(points[i].x,two?points[i].y:0);
    if (std::any_of(at.begin(),at.end(),[&](auto& p){return glm::distance(p,here)<1e-6;})) continue;
    at.push_back(here);
    from.push_back(int(i));
  }
  const glm::dvec2 p(x,two?y:0);
  const auto along=[&](int a,int b,double& t) {
    const auto d=at[b]-at[a];
    const double l=glm::dot(d,d);
    t=l>0?std::clamp(glm::dot(p-at[a],d)/l,0.,1.):0;
    return glm::distance(p,at[a]+d*t);
  };
  if (at.size()==1) {out[from[0]]=1;return out;}
  if (two) for (const auto& t:Triangulate(at)) {
    const double area=Cross(at[t[0]],at[t[1]],at[t[2]]);
    const double w[3]={Cross(p,at[t[1]],at[t[2]])/area,Cross(at[t[0]],p,at[t[2]])/area,Cross(at[t[0]],at[t[1]],p)/area};
    if (w[0]<-1e-9 || w[1]<-1e-9 || w[2]<-1e-9) continue;
    for (int k=0;k<3;++k) out[from[t[k]]]=float(std::max(0.,w[k]));
    return out;
  }
  // Outside of all triangles, or on a line: the nearest place between two neighbours.
  int ba=0,bb=0;
  double best=1e300,bestT=0;
  for (int a=0;a<int(at.size());++a) for (int b=a+1;b<int(at.size());++b) {
    bool between=false;
    for (int c=0;c<int(at.size());++c) if (c!=a && c!=b) {
      const auto d=at[b]-at[a];
      const double t=glm::dot(at[c]-at[a],d)/glm::dot(d,d);
      between|=t>0 && t<1 && glm::distance(at[a]+d*t,at[c])<1e-6*glm::length(d);
    }
    double t;
    const double far=along(a,b,t);
    if (between || far>=best) continue;
    best=far;bestT=t;ba=a;bb=b;
  }
  out[from[ba]]+=float(1-bestT);
  out[from[bb]]+=float(bestT);
  return out;
}

// --- running ---------------------------------------------------------------
void StateRun::Set(std::string_view name,float value)
{
  const auto it=values.find(name);
  if (it!=values.end()) it->second=value;
  else values.emplace(std::string(name),value);
}
float StateRun::Get(std::string_view name) const
{
  const auto it=values.find(name);
  return it==values.end()?0.f:it->second;
}
void StateRun::Send(const std::string& signal)
{
  if (!signal.empty() && std::find(signals.begin(),signals.end(),signal)==signals.end()) signals.push_back(signal);
}
int StateRun::Play(const std::string& move,const std::string& layer,float fade,float speed,bool loop,std::vector<MoveMark> marks)
{
  asked_.push_back({move,layer,fade,speed,-1,loop,false,++tickets_,std::move(marks)});
  return tickets_;
}
void StateRun::Stop(const std::string& layer,float fade) { asked_.push_back({{},layer,fade,1,-1,false,true,0,{}}); }
void StateRun::Hold(const std::string& move,const std::string& layer,float time)
{
  asked_.push_back({move,layer,.1f,1,std::clamp(time,0.f,1.f),false,false,0,{}});
}

StateRun::Layer& StateRun::Find(const StateSet* set,const std::string& name)
{
  if (set) for (size_t i=0;i<set->layers.size();++i) if (set->layers[i].name==name) return layers[i];
  if (name.empty() || name=="whole body" || Lower(name)=="body") return layers[0];
  if (set) for (size_t i=1;i<set->layers.size();++i) if (!set->layers[i].add && set->layers[i].mask==Lower(name)) return layers[i];
  for (auto& l:layers) if (l.own && l.mask==name) return l;
  auto& l=layers.emplace_back();
  l.own=true;
  l.mask=std::find(MaskNames().begin(),MaskNames().end(),Lower(name))!=MaskNames().end()?Lower(name):name;
  l.weight=0;
  return l;
}

bool StateRun::Holds(const StateSet* set,const Condition& c,const Layer& run,float left) const
{
  (void)set;
  if (c.value=="finished") return left<=c.number || run.wrapped;
  if (c.is=="sent") return std::find(signals.begin(),signals.end(),c.value)!=signals.end();
  const float v=c.value=="time"?run.since:Get(c.value);
  if (c.is=="yes") return v>.5f;
  if (c.is=="no") return v<=.5f;
  if (c.is=="above") return v>c.number;
  if (c.is=="atleast") return v>=c.number;
  if (c.is=="below") return v<c.number;
  if (c.is=="atmost") return v<=c.number;
  return std::abs(v-c.number)<.001f;
}

// The name that gives exactly this clip, whatever the person plays for that word.
static std::string Called(const Skeleton& rig,const Skeleton::Clip& clip) { return rig.OwnClip(clip.name)==&clip?clip.name:"="+clip.name; }

void StateRun::Advance(const Skeleton& rig,const StateSet* set,JointPose& pose,const Step& step)
{
  marks.clear();
  finished.clear();
  const size_t count=set?set->layers.size():1;
  // The set was edited or chosen anew.
  const size_t mine=size_t(std::count_if(layers.begin(),layers.end(),[](auto& l){return !l.own;}));
  if (mine<count) layers.insert(layers.begin()+mine,count-mine,Layer{});
  else if (mine>count) layers.erase(layers.begin()+count,layers.begin()+mine);
  for (size_t i=1;i<count;++i) if (mine<=i) layers[i].weight=0;
  if (set) for (const auto& v:set->values) if (v.kind!="signal" && !values.contains(v.name)) values.emplace(v.name,v.start);
  int changed=0;
  float changeTime=0;
  const auto change=[&](float seconds) {changeTime=std::max(changeTime,seconds);++changed;};
  if (restart || pose.cursor<0) {
    if (pose.cursor>=0) change(set?set->smooth:.15f);
    for (auto& l:layers) {l.state=0;l.previous=-1;l.since=0;l.seconds=l.cycle=0;l.fresh=true;l.arrow=-1;l.hand.on=false;}
    pose.cursor=0;
    restart=false;
  }
  for (int s=0;s<2;++s) if (landed>>s&1) marks.push_back({"step",{},0,s});
  landed=0;
  for (const auto& a:asked_) {
    auto& l=Find(set,a.layer);
    if (a.stop) {
      if (l.hand.on && (&l==&layers[0] || !l.own)) change(a.fade);
      if (l.hand.on && l.hand.ticket) finished.push_back(l.hand.ticket);
      l.hand.on=false;
      l.fade=a.fade;
      continue;
    }
    if (a.time>=0 && l.hand.on && l.hand.time>=0 && l.hand.move==a.move) {l.hand.time=a.time;continue;}
    if (&l==&layers[0] || l.weight>0) change(a.fade);
    if (l.hand.on && l.hand.ticket) finished.push_back(l.hand.ticket);
    l.hand={a.move,a.speed,a.fade,0,a.time,a.marks,a.loop,true,true,a.ticket};
    l.fade=a.fade;
  }
  asked_.clear();
  pose.travel=step.speed;
  std::vector<PoseLayer> mix;
  for (size_t i=0;i<layers.size();++i) {
    auto& l=layers[i];
    const BodyLayer* def=set && i<count?&set->layers[i]:nullptr;
    const BodyState* s=nullptr;
    std::vector<MovePlay> plays;
    if (def && !def->states.empty()) {
      if (l.state<0 || l.state>=int(def->states.size())) {l.state=0;l.fresh=true;l.seconds=0;change(.15f);}
      s=&def->states[l.state];
      // --- which state
      float left=1e9f;
      const auto heaviest=[](const std::vector<MovePlay>& all) {
        const MovePlay* best=nullptr;
        for (const auto& p:all) if (!best || p.weight>best->weight) best=&p;
        return best;
      };
      if (!l.fresh && !s->moves.empty() && !l.hand.on) if (const auto* p=heaviest(l.plays)) if (const auto* clip=rig.FindClip(p->clip)) {
        const float t=p->loop && clip->duration>0?std::fmod(p->time,clip->duration):p->time;
        left=(clip->duration-t)/std::max(.01f,s->speed);
      }
      if (s->moves.empty()) left=0;
      if (step.dt>0) l.since+=step.dt;
      bool taken=false;
      for (size_t k=0;k<def->arrows.size() && step.dt>0;++k) {
        const auto& a=def->arrows[k];
        const bool any=a.from=="any";
        if (!any && a.from!=s->name) continue;
        const int to=StateAt(*def,a.to);
        if (to<0 || (to==l.state && !(any?a.again:true))) continue;
        // Two arrows that are both true would flicker. A signal or an end is true only once and needs no guard.
        const bool once=std::any_of(a.when.begin(),a.when.end(),[](auto& c){return c.is=="sent" || c.value=="finished";});
        if (!once && to==l.previous && l.since<l.fade) continue;
        const auto holds=[&](const Condition& c){return Holds(set,c,l,left);};
        if (!(a.when.empty() || (a.any?std::any_of(a.when.begin(),a.when.end(),holds):std::all_of(a.when.begin(),a.when.end(),holds)))) continue;
        taken=true;
        l.previous=l.state;
        l.state=to;
        l.since=0;
        l.fade=a.seconds;
        l.arrow=int(k);
        const bool walked=s->steps;
        s=&def->states[to];
        l.seconds=0;
        l.fresh=true;
        if (!(walked && s->steps)) l.cycle=-1;  // finds its step below
        break;
      }
      if (taken) {
        // On a layer that shows nothing yet, or nothing any more, the weight does it.
        if (!i || (l.weight>0 && !s->moves.empty())) change(l.fade);
      }
      l.wrapped=false;
      // --- which moves, and how much of each
      std::vector<MixPoint> points;
      std::vector<const Skeleton::Clip*> clips;
      const bool two=!s->byY.empty();
      for (const auto& m:s->moves) {
        const auto* clip=NearestMove(rig,m.clip);
        MixPoint p{m.x,m.y};
        const float far=std::hypot(m.x,two?m.y:0.f);
        if (s->own && clip && far>1e-4f) if (const float own=rig.GaitOf(*clip).speed;own>.2f) {
          p.x*=own/far;
          p.y*=own/far;
        }
        points.push_back(p);
        clips.push_back(clip);
      }
      const auto weights=s->by.empty()?std::vector<float>(points.size(),points.empty()?0.f:1.f/points.size()):
        MixWeights(points,two,Get(s->by),two?Get(s->byY):0.f);
      std::vector<int> order;
      for (int k=0;k<int(clips.size());++k) if (weights[k]>0 && clips[k] && clips[k]->duration>0) order.push_back(k);
      std::stable_sort(order.begin(),order.end(),[&](int a,int b){return points[a].x<points[b].x;});
      const float elapsed=step.dt*glm::clamp(step.rate,0.f,4.f)*glm::clamp(s->speed,0.f,4.f);
      float from=0,to=0;  // of the round, for the marks
      bool rounds=s->loop;
      if (!s->time.empty()) {
        const float t=glm::clamp(Get(s->time),0.f,1.f);
        from=l.fresh?t:l.seconds;
        for (int k:order) plays.push_back({Called(rig,*clips[k]),t*clips[k]->duration,(t-from)*clips[k]->duration,weights[k],false});
        l.seconds=to=t;
        rounds=false;
      } else if (s->steps && !order.empty()) {
        // One round of the mixed moves goes this far, so the feet decide how fast they turn.
        float period=0,round=0,natural=0,moving=0;
        bool feet=false;
        for (int k:order) {
          const auto& gait=rig.GaitOf(*clips[k]);
          period+=weights[k]*clips[k]->duration;
          round+=step.size*weights[k]*gait.speed*clips[k]->duration;
          // The steps of moves that walk set the limits: standing moves are long and have none.
          if (gait.Moves()) {natural+=weights[k]*clips[k]->duration;moving+=weights[k];}
          feet|=gait.feet;
        }
        float turned=elapsed/std::max(.001f,period);
        const auto shift=[&](int k) {
          if (!two) return 0.f;
          // Moves in other directions begin with another foot: count from where the left one is put down.
          const auto& down=rig.GaitOf(*clips[k]).down;
          for (size_t n=0;n<down.size();++n) if ((down[n]&1) && !(down[(n+down.size()-1)%down.size()]&1)) return float(n)/down.size();
          return 0.f;
        };
        if (feet && moving>0) {
          natural/=moving;
          if (round>.005f && step.speed>.05f) turned=elapsed*glm::clamp(step.speed/round*natural,.4f,2.2f)/natural;
          else {
            // Who stands starts with the legs together, not with half a step.
            l.cycle=.2f;
            turned=0;
          }
        }
        const auto fill=[&] {
          plays.clear();
          for (int k:order) {
            const bool walks=!feet || rig.GaitOf(*clips[k]).Moves();
            const float d=clips[k]->duration,at=shift(k);
            plays.push_back({Called(rig,*clips[k]),walks?(l.cycle+at)*d:l.seconds,walks?turned*d:elapsed,weights[k],s->loop,walks,walks?at:0.f});
          }
        };
        if (l.cycle<0) {
          // Back from the air or from another move: the walk goes on where its legs are most alike.
          l.cycle=0;
          fill();
          if (!i && pose.solved) {
            JointPose walk;
            walk.lockedRoot=pose.lockedRoot;
            walk.mix.push_back({plays});
            l.cycle=rig.NearestStride(walk,*pose.solved,0);
          }
        }
        if (step.backwards) turned=-turned;
        from=l.cycle;
        l.cycle+=turned;
        l.seconds+=elapsed;
        to=l.cycle;
        fill();
        l.wrapped=l.cycle>=1;
        l.cycle-=std::floor(l.cycle);
        // Meanwhile the clock of what stays in place runs on in seconds.
        for (int k:order) if (!rig.GaitOf(*clips[k]).Moves()) {l.seconds=std::fmod(l.seconds,clips[k]->duration);break;}
      } else if (!order.empty()) {
        const auto* p=clips[*std::max_element(order.begin(),order.end(),[&](int a,int b){return weights[a]<weights[b];})];
        from=l.seconds/p->duration;
        l.seconds+=elapsed;
        to=l.seconds/p->duration;
        for (int k:order) plays.push_back({Called(rig,*clips[k]),l.seconds,elapsed,weights[k],s->loop});
        if (s->loop && order.size()==1 && l.seconds>=p->duration) {l.seconds=std::fmod(l.seconds,p->duration);l.wrapped=true;}
      }
      if (to<from) std::swap(from,to);
      const auto passed=[&](float at) {
        if (l.fresh) return at<=to && (at>=from || !rounds);
        return rounds?std::floor(to-at)>std::floor(from-at):from<at && to>=at;
      };
      if (!order.empty() && step.dt>0 && !l.hand.on) {
        for (const auto& m:s->marks) if (passed(m.at)) marks.push_back({m.name,s->name,int(i)});
        // Marks that belong to the move itself. Steps come from the feet that land.
        if (order.size()==1) if (const auto* info=FindMove(clips[order[0]]->name)) for (const auto& m:info->marks)
          if (m.name!="step" && std::none_of(s->marks.begin(),s->marks.end(),[&](auto& o){return o.name==m.name;}) && passed(m.at))
            marks.push_back({m.name,s->name,int(i)});
        if (!i && set->marker>=0 && passed(set->marker)) marks.push_back({"marker",s->name,0});
      }
      l.fresh=false;
    } else if (!i) {
      // No set: the clip of the pose.
      const float elapsed=step.dt*glm::clamp(step.rate,0.f,4.f)*glm::clamp(pose.speed,0.f,4.f);
      l.seconds+=elapsed;
      const float blend=pose.blendClip.empty()?0.f:glm::clamp(pose.blend,0.f,1.f);
      if (blend<1) plays.push_back({pose.clip,l.seconds,elapsed,1-blend,pose.loop});
      if (blend>0) plays.push_back({pose.blendClip,l.seconds,elapsed,blend,pose.loop});
      if (!rig.FindClip(pose.clip) && !rig.FindClip(pose.blendClip)) plays.clear();
      if (pose.loop && blend<=0) if (const auto* clip=rig.FindClip(pose.clip);clip && clip->duration>0) l.seconds=std::fmod(l.seconds,clip->duration);
    }
    if (l.hand.on) {
      const auto* clip=NearestMove(rig,l.hand.move);
      if (!clip || clip->duration<=0) {l.hand.on=false;if (l.hand.ticket) finished.push_back(l.hand.ticket);}
      else {
        auto& h=l.hand;
        const float elapsed=h.time>=0?0:step.dt*glm::clamp(step.rate,0.f,4.f)*glm::clamp(h.speed,0.f,8.f);
        const float before=h.seconds/clip->duration;
        h.seconds=h.time>=0?h.time*clip->duration:h.seconds+elapsed;
        const float after=h.seconds/clip->duration;
        auto known=h.marks;
        if (const auto* info=FindMove(clip->name)) for (const auto& m:info->marks)
          if (m.name!="step" && std::none_of(known.begin(),known.end(),[&](auto& o){return o.name==m.name;})) known.push_back(m);
        if (h.time<0 && elapsed>0) for (const auto& m:known)
          if (h.loop?std::floor(after-m.at)>std::floor(before-m.at) || (h.fresh && m.at<=before):(h.fresh?m.at>=before:m.at>before) && m.at<=after)
            marks.push_back({m.name,{},int(i),-1,h.ticket});
        h.fresh=false;
        plays.assign(1,{Called(rig,*clip),h.seconds,elapsed,1,h.loop});
        if (h.loop) h.seconds=std::fmod(h.seconds,clip->duration);
        else if (h.time<0 && h.seconds>=clip->duration) {
          h.on=false;
          l.fade=h.fade;
          finished.push_back(h.ticket);
          // The states go on in the next picture, or the layer fades.
          if (!i) change(h.fade);
          else if (def && s && !s->moves.empty()) change(h.fade);
        }
      }
    }
    const bool shows=!plays.empty();
    if (!i) l.weight=1;
    else {
      const float way=l.fade>0?step.dt/l.fade:1.f;
      l.weight=glm::clamp(l.weight+(shows?way:-way),0.f,1.f);
      if (!shows && l.weight>0) {
        // What fades out goes on moving.
        plays=l.plays;
        for (auto& p:plays) {p.step=step.dt;p.time+=step.dt;}
      }
    }
    l.plays=plays;
    const float soft=l.weight*l.weight*(3-2*l.weight);
    const float wanted=def?glm::clamp(def->weight,0.f,1.f)*(def->weightBy.empty()?1.f:glm::clamp(Get(def->weightBy),0.f,1.f)):1.f;
    if (!i || l.weight>0) mix.push_back({std::move(plays),i?def?def->mask:l.mask:std::string(),i?soft*wanted:1.f,i && def && def->add});
  }
  std::erase_if(layers,[](const Layer& l){return l.own && !l.hand.on && l.weight<=0;});
  signals.clear();
  if (!mix.empty() && mix[0].plays.empty()) mix.erase(mix.begin()+1,mix.end());
  pose.mix=std::move(mix);
  pose.state=layers[0].state;
  pose.cursor=layers[0].seconds;
  if (changed) {++pose.changes;pose.fadeSeconds=changeTime;}
  if (set) {
    pose.lockedRoot=set->lockedRoot=="auto"?AutoRoot(rig):set->lockedRoot;
    pose.aimBone=set->aimBone;
    pose.ikTip=set->ikTip;
  }
}

JointPose StillPose(const Skeleton& rig,const StateSet& set,JointPose pose,float seconds)
{
  StateRun run;
  run.values=std::map<std::string,float,std::less<>>{{"speed",pose.travel},{"forward",pose.travel},{"layer",pose.layerWeight},{"ground",1.f}};
  pose.cursor=-1;
  pose.solved.reset();
  run.Advance(rig,&set,pose,{0,1,1,pose.travel});
  for (auto& l:run.layers) l.weight=1;
  // The clocks alone: no arrow is taken.
  auto calm=set;
  for (auto& l:calm.layers) l.arrows.clear();
  run.Advance(rig,&calm,pose,{std::max(seconds,0.f),1,1,pose.travel});
  return pose;
}

// --- ready sets ------------------------------------------------------------
json SaveStates(const StateSet& set) { return Short(set); }
StateSet LoadStates(const json& file)
{
  if (file.contains("layers")) return file.get<StateSet>();
  return Converted(file.get<OldBoard>());
}

const std::vector<ReadyStates>& ReadySets()
{
  static const std::vector<ReadyStates> all={
    {"walker","Walker","Stands, walks, runs, jumps, falls and lands. Waves with the arms while walking."},
    {"walker_crouch","Walker with crouch and strafe","Also walks sideways and backwards, and crouches."},
    {"fighter","Fighter","Punches, kicks, blocks, takes hits, falls down and gets up."},
    {"worker","Worker who carries","Picks up, carries and pushes things."},
    {"sitter","Sitter","Sits down, talks while sitting and stands up."}};
  return all;
}

bool IsReady(const std::string& file)
{
  return std::any_of(ReadySets().begin(),ReadySets().end(),[&](auto& r){return file==r.file;});
}
StateSet MakeReady(const std::string& file)
{
  const auto ready=std::find_if(ReadySets().begin(),ReadySets().end(),[&](auto& r){return file==r.file;});
  StateSet set;
  set.name=ready==ReadySets().end()?"New states":ready->label;
  set.lockedRoot="auto";
  set.smooth=.06f;
  const auto once=[](const char* name,const char* clip,float x,float y) {
    BodyState s;s.name=name;s.moves.push_back({clip});s.loop=false;s.x=x;s.y=y;return s;
  };
  const auto loop=[&](const char* name,const char* clip,float x,float y) {auto s=once(name,clip,x,y);s.loop=true;return s;};
  using C=Condition;
  const C over{"finished","atmost",0},falls{"falling","yes"},stands{"falling","no"};
  BodyLayer body;
  BodyState move;
  move.name="move";
  move.by="speed";
  move.own=move.steps=true;
  move.moves={{"idle",0},{"walk",1.4f},{"run",3},{"sprint",5.8f}};
  move.x=40;move.y=150;
  const bool strafe=file=="walker_crouch" || file=="fighter";
  if (strafe) {
    move.by="side";
    move.byY="forward";
    move.moves={{"idle",0,0},{"walk",0,1.4f},{"run",0,3},{"sprint",0,5.8f},{"walk_back",0,-1.2f},{"strafe_left",-1.2f,0},{"strafe_right",1.2f,0}};
  }
  body.states.push_back(move);
  if (ready==ReadySets().end()) {
    set.layers.push_back(body);
    return set;
  }
  body.states.push_back(once("jump","jump",330,20));
  body.states.push_back(loop("leap","leap",600,20));
  body.states.push_back(loop("fall","fall",600,220));
  body.states.push_back(once("land","land",330,220));
  body.states.push_back(once("land hard","land_hard",870,20));
  const C hard{"hard","yes"};
  body.arrows={
    {"jump","land hard",{stands,hard},false,false,.08f},
    {"leap","land hard",{stands,hard},false,false,.08f},
    {"fall","land hard",{stands,hard},false,false,.08f},
    {"land hard","move",{{"speed","atleast",.8f},{"time","atleast",.25f}},false,false,.25f},
    {"land hard","move",{{"finished","atmost",.15f}},false,false,.25f},
    {"land hard","fall",{falls},false,false,.2f},
    {"move","jump",{{"rise","atleast",1.5f}},false,false,.16f},
    {"move","fall",{falls},false,false,.25f},
    {"jump","leap",{{"speed","atleast",2.4f}},false,false,.2f},
    {"jump","land",{stands},false,false,.08f},
    {"jump","fall",{{"finished","atmost",.2f}},false,false,.25f},
    {"leap","move",{stands},false,false,.14f},
    {"leap","fall",{{"rise","below",-5}},false,false,.35f},
    {"fall","land",{stands},false,false,.08f},
    {"land","jump",{{"rise","atleast",1.5f}},false,false,.1f},
    {"land","move",{{"speed","atleast",.5f},{"finished","atmost",.1f}},true,false,.16f},
    {"land","fall",{falls},false,false,.2f}};
  // First in the list: water ends a jump and a fall as well.
  auto swim=loop("swim","swim_idle",870,470);
  swim.by="speed";
  swim.moves.push_back({"swim",.9f});
  body.states.push_back(swim);
  body.arrows.insert(body.arrows.begin(),{"any","swim",{{"swim","yes"}},false,false,.3f});
  body.arrows.push_back({"swim","fall",{falls},false,false,.25f});
  body.arrows.push_back({"swim","move",{{"swim","no"}},false,false,.35f});
  BodyLayer upper;
  upper.name="Upper body";
  upper.mask="upper body";
  BodyState nothing;
  nothing.name="nothing";
  nothing.x=40;nothing.y=150;
  upper.states.push_back(nothing);
  const auto gesture=[&](const char* name,const char* clip,float x,float y,const char* signal,std::vector<C> also={}) {
    upper.states.push_back(once(name,clip,x,y));
    StateArrow in{"any",name,{{signal,"sent"}},false,true,.15f};
    in.when.insert(in.when.end(),also.begin(),also.end());
    upper.arrows.push_back(in);
    upper.arrows.push_back({name,"nothing",{{"finished","atmost",.2f}},false,false,.25f});
    if (std::none_of(set.values.begin(),set.values.end(),[&](auto& v){return v.name==signal;})) set.values.push_back({signal,"signal"});
  };
  const auto act=[&](const char* name,const char* clip,float x,float y,const char* signal,std::vector<C> also={}) {
    body.states.push_back(once(name,clip,x,y));
    StateArrow in{"any",name,{{signal,"sent"}},false,true,.12f};
    in.when.insert(in.when.end(),also.begin(),also.end());
    body.arrows.insert(body.arrows.begin(),in);
    body.arrows.push_back({name,"move",{over},false,false,.2f});
    if (std::none_of(set.values.begin(),set.values.end(),[&](auto& v){return v.name==signal;})) set.values.push_back({signal,"signal"});
  };
  const auto crouch=[&](float x,float y) {
    auto s=loop("crouch","crouch_idle",x,y);
    s.moves.push_back({"crouch_walk",1});
    s.by="speed";
    s.own=s.steps=true;
    body.states.push_back(s);
    body.arrows.push_back({"move","crouch",{{"crouch","yes"}},false,false,.25f});
    body.arrows.push_back({"crouch","move",{{"crouch","no"}},false,false,.25f});
    body.arrows.push_back({"crouch","fall",{falls},false,false,.2f});
  };
  const C slow{"speed","below",.4f},quick{"speed","atleast",.4f};
  if (file=="walker" || file=="walker_crouch") {
    if (file=="walker_crouch") crouch(40,360);
    gesture("wave","wave",330,40,"wave");
    gesture("punch","punch",330,240,"attack");
    set.values.push_back({"hit","signal"});
    gesture("hit","hit",600,140,"hit");
  } else if (file=="fighter") {
    crouch(40,360);
    // Standing it takes the whole body, while walking only the upper one.
    act("punch","punch",330,420,"attack",{slow});
    act("kick","kick",600,420,"kick");
    body.states.push_back(once("down","fall_down",870,120));
    body.states.push_back(once("get up","get_up",870,320));
    body.arrows.insert(body.arrows.begin(),{"any","down",{{"knocked","sent"}},false,false,.12f});
    body.arrows.push_back({"down","get up",{over,{"time","atleast",1.5f}},false,false,.2f});
    body.arrows.push_back({"get up","move",{over},false,false,.25f});
    set.values.push_back({"knocked","signal"});
    gesture("punch","punch",330,40,"attack",{quick});
    gesture("hit","hit",600,140,"hit");
    upper.states.push_back(loop("block","block",330,260));
    upper.arrows.push_back({"any","block",{{"block","yes"}},false,false,.12f});
    upper.arrows.push_back({"block","nothing",{{"block","no"}},false,false,.2f});
    set.values.push_back({"block","switch"});
  } else if (file=="worker") {
    act("pick up","pick_up",330,420,"use");
    auto push=loop("push","push",40,360);
    push.steps=true;
    body.states.push_back(push);
    body.arrows.push_back({"move","push",{{"push","yes"}},false,false,.25f});
    body.arrows.push_back({"push","move",{{"push","no"}},false,false,.25f});
    upper.states.push_back(loop("carry","carry_walk",330,40));
    upper.arrows.push_back({"nothing","carry",{{"carry","yes"}},false,false,.3f});
    upper.arrows.push_back({"carry","nothing",{{"carry","no"}},false,false,.3f});
    gesture("wave","wave",330,240,"wave",{{"carry","no"}});
    set.values.push_back({"carry","switch"});
    set.values.push_back({"push","switch"});
  } else {
    body.states.push_back(once("sit down","sit_down",40,360));
    body.states.push_back(loop("sit","sit",330,420));
    body.states.push_back(once("stand up","stand_up",600,420));
    body.arrows.push_back({"move","sit down",{{"sit","yes"}},false,false,.25f});
    body.arrows.push_back({"sit down","sit",{over},false,false,.2f});
    body.arrows.push_back({"sit","stand up",{{"sit","no"}},false,false,.2f});
    body.arrows.push_back({"stand up","move",{over},false,false,.25f});
    gesture("wave","wave",330,20,"wave");
    gesture("talk","talk",330,200,"talk");
    gesture("point","point",600,110,"point");
    set.values.push_back({"sit","switch"});
  }
  set.layers.push_back(body);
  set.layers.push_back(upper);
  return set;
}

} // namespace cave
