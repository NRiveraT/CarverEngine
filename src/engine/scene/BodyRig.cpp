#include "BodyRig.h"

#include <engine/scene/Skeleton.h>

#include <glm/gtc/matrix_transform.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <queue>
#include <set>
#include <stdexcept>
#include <tuple>
#include <unordered_map>

namespace cave {
namespace {
void Require(bool ok,const char* message) { if (!ok) throw std::runtime_error(message); }

// The free person "builder" at rest.
const BodyBone kBones[]={
  {"Root",-1,{0.0000f,0.0274f,0.0077f},{0.70711f,-0.70711f,0.00000f,0.00000f}},
  {"pelvis",0,{-0.0000f,0.8952f,0.0000f},{0.98386f,-0.17894f,0.00000f,-0.00000f}},
  {"spine_01",1,{-0.0000f,1.0154f,-0.0016f},{0.99811f,0.06145f,0.00000f,0.00000f}},
  {"spine_02",2,{-0.0000f,1.1685f,-0.0086f},{0.99181f,-0.12772f,0.00000f,-0.00000f}},
  {"spine_03",3,{-0.0000f,1.3212f,-0.0197f},{0.99765f,-0.06857f,0.00000f,-0.00000f}},
  {"neck_01",4,{-0.0000f,1.5208f,-0.0122f},{0.98870f,0.14992f,0.00000f,0.00000f}},
  {"head",5,{-0.0000f,1.5871f,0.0081f},{0.99997f,0.00796f,0.00000f,0.00000f}},
  {"clavicle_l",4,{0.0728f,1.4594f,-0.0236f},{0.64822f,-0.05328f,0.00480f,-0.75957f}},
  {"upperarm_l",7,{0.2104f,1.4281f,-0.0254f},{0.39094f,-0.01626f,-0.01865f,-0.92008f}},
  {"lowerarm_l",8,{0.4161f,1.2299f,-0.0192f},{0.36014f,0.07234f,-0.17367f,-0.91373f}},
  {"hand_l",9,{0.5876f,1.0456f,0.0809f},{0.36065f,0.46849f,-0.04341f,-0.80533f}},
  {"thumb_01_l",10,{0.5886f,1.0267f,0.1186f},{0.35601f,0.90871f,0.05138f,0.21179f}},
  {"thumb_02_l",11,{0.5870f,1.0058f,0.1375f},{0.26035f,0.95858f,0.05455f,0.10187f}},
  {"thumb_03_l",12,{0.5886f,0.9792f,0.1533f},{0.10625f,0.97391f,0.13423f,0.14898f}},
  {"index_01_l",10,{0.6381f,0.9812f,0.1331f},{0.23882f,0.85308f,0.12262f,-0.44742f}},
  {"index_02_l",14,{0.6513f,0.9544f,0.1424f},{0.17127f,0.89643f,0.06704f,-0.40321f}},
  {"index_03_l",15,{0.6575f,0.9323f,0.1485f},{0.12312f,0.90682f,0.02826f,-0.40214f}},
  {"middle_01_l",10,{0.6464f,0.9765f,0.1112f},{0.20997f,0.82796f,0.08810f,-0.51248f}},
  {"middle_02_l",17,{0.6602f,0.9425f,0.1210f},{0.17430f,0.84726f,0.03526f,-0.50052f}},
  {"middle_03_l",18,{0.6668f,0.9158f,0.1284f},{0.12689f,0.86713f,0.01943f,-0.48126f}},
  {"ring_01_l",10,{0.6470f,0.9746f,0.0886f},{0.19414f,0.81737f,0.04452f,-0.54059f}},
  {"ring_02_l",20,{0.6566f,0.9436f,0.0977f},{0.16643f,0.84215f,0.00930f,-0.51284f}},
  {"ring_03_l",21,{0.6611f,0.9205f,0.1043f},{0.09823f,0.84607f,-0.00361f,-0.52393f}},
  {"pinky_01_l",10,{0.6395f,0.9727f,0.0684f},{0.13117f,0.78764f,-0.02792f,-0.60136f}},
  {"pinky_02_l",23,{0.6428f,0.9446f,0.0754f},{0.12093f,0.79364f,-0.04562f,-0.59451f}},
  {"pinky_03_l",24,{0.6439f,0.9298f,0.0792f},{0.10311f,0.78024f,-0.04213f,-0.61548f}},
  {"clavicle_r",4,{-0.0728f,1.4594f,-0.0236f},{0.64822f,-0.05328f,-0.00480f,0.75957f}},
  {"upperarm_r",26,{-0.2104f,1.4281f,-0.0254f},{0.39094f,-0.01626f,0.01865f,0.92008f}},
  {"lowerarm_r",27,{-0.4161f,1.2299f,-0.0192f},{0.36014f,0.07234f,0.17367f,0.91373f}},
  {"hand_r",28,{-0.5876f,1.0456f,0.0809f},{0.36065f,0.46849f,0.04341f,0.80533f}},
  {"thumb_01_r",29,{-0.5886f,1.0267f,0.1186f},{0.35601f,0.90871f,-0.05138f,-0.21179f}},
  {"thumb_02_r",30,{-0.5870f,1.0058f,0.1375f},{0.26035f,0.95858f,-0.05455f,-0.10187f}},
  {"thumb_03_r",31,{-0.5886f,0.9792f,0.1533f},{0.10625f,0.97391f,-0.13423f,-0.14898f}},
  {"index_01_r",29,{-0.6381f,0.9812f,0.1331f},{0.23882f,0.85308f,-0.12262f,0.44742f}},
  {"index_02_r",33,{-0.6513f,0.9544f,0.1424f},{0.17127f,0.89643f,-0.06704f,0.40321f}},
  {"index_03_r",34,{-0.6575f,0.9323f,0.1485f},{0.12312f,0.90682f,-0.02826f,0.40214f}},
  {"middle_01_r",29,{-0.6464f,0.9765f,0.1112f},{0.20997f,0.82796f,-0.08810f,0.51248f}},
  {"middle_02_r",36,{-0.6602f,0.9425f,0.1210f},{0.17430f,0.84726f,-0.03526f,0.50052f}},
  {"middle_03_r",37,{-0.6668f,0.9158f,0.1284f},{0.12689f,0.86713f,-0.01943f,0.48126f}},
  {"ring_01_r",29,{-0.6470f,0.9746f,0.0886f},{0.19414f,0.81737f,-0.04452f,0.54058f}},
  {"ring_02_r",39,{-0.6566f,0.9436f,0.0977f},{0.16643f,0.84215f,-0.00930f,0.51284f}},
  {"ring_03_r",40,{-0.6611f,0.9205f,0.1043f},{0.09823f,0.84607f,0.00361f,0.52393f}},
  {"pinky_01_r",29,{-0.6395f,0.9727f,0.0684f},{0.13117f,0.78764f,0.02792f,0.60136f}},
  {"pinky_02_r",42,{-0.6428f,0.9446f,0.0754f},{0.12093f,0.79364f,0.04562f,0.59451f}},
  {"pinky_03_r",43,{-0.6439f,0.9298f,0.0792f},{0.10311f,0.78024f,0.04213f,0.61548f}},
  {"thigh_l",1,{0.0884f,0.8952f,-0.0000f},{-0.02615f,-0.97071f,-0.02085f,0.23791f}},
  {"calf_l",45,{0.1095f,0.4970f,0.0163f},{0.03882f,-0.99917f,-0.00973f,0.00734f}},
  {"foot_l",46,{0.1170f,0.1016f,-0.0145f},{-0.53162f,-0.84692f,-0.00485f,0.00889f}},
  {"ball_l",47,{0.1511f,0.0024f,0.1193f},{-0.70689f,-0.66851f,0.18583f,0.13735f}},
  {"thigh_r",1,{-0.0884f,0.8952f,0.0000f},{-0.02615f,-0.97071f,0.02085f,-0.23791f}},
  {"calf_r",49,{-0.1095f,0.4970f,0.0163f},{0.03882f,-0.99917f,0.00973f,-0.00734f}},
  {"foot_r",50,{-0.1170f,0.1016f,-0.0145f},{-0.53162f,-0.84692f,0.00486f,-0.00889f}},
  {"ball_r",51,{-0.1511f,0.0024f,0.1193f},{-0.70689f,-0.66851f,-0.18583f,-0.13735f}},
};
constexpr int kCount=int(std::size(kBones));
constexpr const char* kFingers[]={"thumb","index","middle","ring","pinky"};
constexpr const char* kPoints[]={"chin","hips","elbow_l","elbow_r","wrist_l","wrist_r","knee_l","knee_r","ankle_l","ankle_r"};

int B(const std::string& name) { return BodyBoneOf(name); }
std::string Side(const char* part,int side) { return std::string(part)+(side?"_r":"_l"); }

// ---- names -------------------------------------------------------------------------------------------------------
enum Part { None,Pelvis,Spine,Neck,Head,Clavicle,UpperArm,LowerArm,Hand,Thigh,Calf,Foot,Ball,Finger };
struct Word { Part part=None; int side=-1,finger=-1; bool weak=false; };

// "mixamorig:LeftForeArm", "Bip01 L Forearm", "lowerarm_l", "DEF-forearm.L", "J_Bip_L_LowerArm" say the same.
Word Read(std::string name,bool zero)
{
  if (const auto colon=name.rfind(':');colon!=std::string::npos) name=name.substr(colon+1);
  std::vector<std::string> tokens;
  const auto kind=[](char c){return std::isdigit((unsigned char)c)?1:std::isupper((unsigned char)c)?2:std::islower((unsigned char)c)?3:0;};
  for (size_t i=0;i<name.size();++i) {
    const int k=kind(name[i]),before=i?kind(name[i-1]):0,after=i+1<name.size()?kind(name[i+1]):0;
    if (!k) continue;
    const bool fresh=!before || (k==1)!=(before==1) || (k==2 && before==3) || (k==2 && before==2 && after==3);
    if (fresh || tokens.empty()) tokens.emplace_back();
    tokens.back()+=char(std::tolower((unsigned char)name[i]));
  }
  Word out;
  std::string word,digits;
  for (size_t i=0;i<tokens.size();++i) {
    const auto& t=tokens[i];
    if (t=="bip" || t=="biped") {if (i+1<tokens.size() && std::isdigit((unsigned char)tokens[i+1][0])) ++i;continue;}
    if (t=="l" || t=="left" || t=="lft") {out.side=0;continue;}
    if (t=="r" || t=="right" || t=="rgt") {out.side=1;continue;}
    if (t=="def" || t=="j" || t=="cc" || t=="base" || t=="jnt" || t=="joint" || t=="bone" || t=="bn" || t=="b" || t=="c" || t=="character" || t=="valve") continue;
    if (std::isdigit((unsigned char)t[0])) digits+=t; else word+=t;
  }
  const auto has=[&](std::initializer_list<const char*> list) {
    return std::any_of(list.begin(),list.end(),[&](auto* w){return word.find(w)!=std::string::npos;});
  };
  if (out.side<0) for (const auto& [text,side]:{std::pair("left",0),{"right",1}}) if (word.starts_with(text)) {out.side=side;word=word.substr(std::strlen(text));break;}
  if (has({"twist","roll","leaf","nub","ik","pole","target","ctrl","control","helper","weapon","prop","socket","attach","metacarp","muscle","pec","breast","bust",
           "hair","eye","jaw","cloth","skirt","corrective","org","mch","scale","adjust","share","virtual","heel","tongue","teeth","ear","cape","bag"}) ||
      word.ends_with("end") || word.ends_with("tip")) return {};
  const auto say=[&](Part p){out.part=p;return out;};
  const bool toe=has({"toe","ball"}) && !has({"finger"});
  if (toe) return say(out.side<0?None:Ball);
  if (out.side>=0) {
    static const std::initializer_list<const char*> fingers[]={{"thumb"},{"index","pointer","forefinger"},{"middle","mid"},{"ring"},{"pinky","little","pink"}};
    for (int f=0;f<5;++f) if (has(fingers[f])) {out.finger=f;return say(Finger);}
    if (has({"finger"}) && !digits.empty()) {
      out.finger=digits[0]-'0'-(zero?0:1);
      return say(out.finger>=0 && out.finger<5?Finger:None);
    }
    if (has({"forearm","lowerarm","lowarm","armlower","elbow"})) return say(LowerArm);
    if (has({"upperarm","uparm","armupper","shldr","bicep","humerus"}) || word=="arm") return say(UpperArm);
    if (has({"clavicle","collar","shoulder"})) return say(Clavicle);
    if (has({"hand","wrist","fist"}) || word=="palm") return say(Hand);
    if (has({"thigh","upleg","upperleg","legupper","femur"})) return say(Thigh);
    if (word=="hip" || word=="hips") {out.weak=true;return say(Thigh);} // some have a hip joint before the thigh
    if (has({"calf","shin","lowerleg","lowleg","leglower","knee"}) || word=="leg") return say(Calf);
    if (has({"foot","ankle"})) return say(Foot);
    return {};
  }
  if (has({"hips","pelvis"}) || word=="hip") return say(Pelvis);
  if (has({"spine","chest","abdomen","torso","waist","stomach"})) return say(Spine);
  if (has({"neck"})) return say(Neck);
  if (word=="head" || word=="skull") return say(Head);
  return {};
}

struct Tree {
  const SourceBones& s;
  std::vector<int> depth;
  explicit Tree(const SourceBones& bones):s(bones),depth(bones.name.size(),0) {
    for (size_t i=0;i<depth.size();++i) if (s.parent[i]>=0) depth[i]=depth[s.parent[i]]+1;
  }
  bool Above(int up,int down) const { for (int n=down;n>=0;n=s.parent[n]) if (n==up) return true; return false; }
  int Common(int a,int b) const { for (int n=a;n>=0;n=s.parent[n]) if (Above(n,b)) return n; return -1; }
  // From below `top` down to `end`.
  std::vector<int> Way(int top,int end) const {
    std::vector<int> out;
    for (int n=end;n>=0 && n!=top;n=s.parent[n]) out.push_back(n);
    std::reverse(out.begin(),out.end());
    return out;
  }
};

// The joint in the middle of a limb is the one that cuts it into two parts of about the same length.
int Middle(const Tree& t,const std::vector<int>& way,size_t first,size_t last)
{
  int best=-1;
  float most=-1;
  for (size_t i=first+1;i<last;++i) {
    const float a=glm::distance(t.s.at[way[first]],t.s.at[way[i]]),b=glm::distance(t.s.at[way[i]],t.s.at[way[last]]);
    if (const float even=std::min(a,b);even>most) {most=even;best=int(i);}
  }
  return best;
}

// Legs end lowest, arms end farthest to the sides, the head is on top. Y is up.
void ByShape(const Tree& t,std::vector<int>& out)
{
  const auto& s=t.s;
  const int n=int(s.name.size());
  std::vector<int> kids(n,0);
  for (int i=0;i<n;++i) if (s.parent[i]>=0) ++kids[s.parent[i]];
  float lo=1e9f,hi=-1e9f;
  for (int i=0;i<n;++i) if (s.used[i]) {lo=std::min(lo,s.at[i].y);hi=std::max(hi,s.at[i].y);}
  const float tall=hi-lo;
  if (!(tall>1e-6f)) return;
  float centre=0;
  int count=0;
  for (int i=0;i<n;++i) if (s.used[i] && s.at[i].y>lo+.5f*tall) {centre+=s.at[i].x;++count;}
  centre/=float(std::max(count,1));
  int feet[2]={-1,-1},hands[2]={-1,-1},top=-1;
  for (int i=0;i<n;++i) if (s.used[i] && !kids[i]) {
    const float x=s.at[i].x-centre,y=s.at[i].y;
    const int side=x>0?0:1;
    if (y<lo+.12f*tall && std::abs(x)>.01f*tall && (feet[side]<0 || y<s.at[feet[side]].y)) feet[side]=i;
    if (y>lo+.3f*tall && std::abs(x)>.12f*tall && (hands[side]<0 || std::abs(x)>std::abs(s.at[hands[side]].x-centre))) hands[side]=i;
    if (std::abs(x)<.06f*tall && y>lo+.75f*tall && (top<0 || y>s.at[top].y)) top=i;
  }
  const auto put=[&](const std::string& name,int node){if (const int b=B(name);out[b]<0 && node>=0) out[b]=node;};
  if (feet[0]>=0 && feet[1]>=0) {
    const int hips=t.Common(feet[0],feet[1]);
    put("pelvis",hips);
    for (int side=0;side<2;++side) {
      const auto way=t.Way(hips,feet[side]);
      size_t foot=way.size()-1;
      for (size_t i=way.size();i-->1;) if (s.at[way[i]].y<lo+.15f*tall) foot=i;
      const int knee=foot>=2?Middle(t,way,0,foot):-1;
      if (knee<0) continue;
      put(Side("thigh",side),way[0]);
      put(Side("calf",side),way[knee]);
      put(Side("foot",side),way[foot]);
      if (foot+1<way.size()) put(Side("ball",side),way[foot+1]);
    }
  }
  if (hands[0]>=0 && hands[1]>=0) {
    const int chest=t.Common(hands[0],hands[1]);
    for (int side=0;side<2;++side) {
      const auto way=t.Way(chest,hands[side]);
      // The hand is where the fingers part, or the end.
      size_t hand=way.size()-1;
      for (size_t i=1;i<way.size();++i) if (kids[way[i]]>=3) {hand=i;break;}
      if (hand+1==way.size() && way.size()>4) hand=std::min(way.size()-1,size_t(4));
      if (hand<2) continue;
      // With a collar bone in front the arm starts one bone later.
      size_t arm=0;
      int elbow=Middle(t,way,0,hand);
      if (hand>=3) {
        const float first=glm::distance(s.at[way[0]],s.at[way[1]]),rest=glm::distance(s.at[way[1]],s.at[way[hand]]);
        if (first<.45f*rest) {arm=1;elbow=Middle(t,way,1,hand);}
      }
      if (elbow<0) continue;
      if (arm) put(Side("clavicle",side),way[0]);
      put(Side("upperarm",side),way[arm]);
      put(Side("lowerarm",side),way[elbow]);
      put(Side("hand",side),way[hand]);
    }
  }
  if (top>=0 && hands[0]>=0 && hands[1]>=0) {
    const auto way=t.Way(t.Common(hands[0],hands[1]),top);
    // The last bone may be only the tip of the head.
    if (!way.empty()) {
      size_t head=way.size()-1;
      if (way.size()>=3) head=way.size()-2;
      put("head",way[head]);
      if (head>0) put("neck_01",way[0]);
    }
  }
}

struct Shape {
  const std::vector<glm::vec3>& p;
  float tall;
  // The middle of the body, front to back, at this height and side.
  float Depth(float x,float y) const {
    for (float r=.02f*tall;r<.2f*tall;r*=1.6f) {
      float lo=1e9f,hi=-1e9f;
      for (const auto& v:p) if (std::abs(v.x-x)<r && std::abs(v.y-y)<r) {lo=std::min(lo,v.z);hi=std::max(hi,v.z);}
      if (hi>lo) return .5f*(lo+hi);
    }
    return 0;
  }
  float Mean(float y,float r,int side) const {
    float lo=1e9f,hi=-1e9f;
    for (const auto& v:p) if (std::abs(v.y-y)<r && (side?v.x<0:v.x>0) && std::abs(v.x)<.2f*tall) {lo=std::min(lo,v.x);hi=std::max(hi,v.x);}
    return hi>lo?.5f*(lo+hi):(side?-1:1)*.06f*tall;
  }
};
} // namespace

std::span<const BodyBone> BodyBones() { return kBones; }
int BodyBoneOf(std::string_view name)
{
  for (int i=0;i<kCount;++i) if (name==kBones[i].name) return i;
  return -1;
}
std::span<const char* const> BodyPoints() { return kPoints; }

int FaceShapeOf(std::string name)
{
  std::string s;
  for (char c:name) if (std::isalnum((unsigned char)c)) s+=char(std::tolower((unsigned char)c));
  const auto has=[&](const char* w){return s.find(w)!=std::string::npos;};
  if (has("blink") || (has("eye") && (has("close") || has("shut")))) return 1;
  if (has("jawopen") || has("mouthopen") || has("visemeaa") || has("mtha") || s=="a" || s=="aa") return 2;
  return 0;
}

glm::vec3 InsideBody(const MeshData& mesh,glm::vec3 at,float tall)
{
  std::vector<glm::vec3> p;
  for (const auto& v:mesh.vertices) p.push_back(v.position);
  at.z=Shape{p,tall}.Depth(at.x,at.y);
  return at;
}

std::vector<int> FindBodyBones(const SourceBones& s,bool& named)
{
  const Tree t(s);
  const int n=int(s.name.size());
  std::vector<int> out(kCount,-1);
  // "Finger0" is a thumb where fingers are counted from 0, otherwise "finger1" is.
  bool zero=false;
  for (const auto& name:s.name) for (const char* first:{"Finger0","finger0","finger_0","Finger_0"}) zero|=name.find(first)!=std::string::npos;
  std::vector<Word> words;
  for (const auto& name:s.name) words.push_back(Read(name,zero));
  // The skin follows a parent of the control bones, so a bone that moves skin goes first, then the one nearest to the root.
  const auto best=[&](Part part,int side) {
    int found=-1;
    for (int i=0;i<n;++i) if (words[i].part==part && words[i].side==side) {
      const auto rank=[&](int k){return std::tuple(words[k].weak,!s.used[k],t.depth[k]);};
      if (found<0 || rank(i)<rank(found)) found=i;
    }
    return found;
  };
  const std::pair<Part,const char*> limbs[]={{Clavicle,"clavicle"},{UpperArm,"upperarm"},{LowerArm,"lowerarm"},{Hand,"hand"},
                                             {Thigh,"thigh"},{Calf,"calf"},{Foot,"foot"},{Ball,"ball"}};
  int known=0;
  for (int side=0;side<2;++side) {
    for (const auto& [part,name]:limbs) {
      out[B(Side(name,side))]=best(part,side);
      known+=out[B(Side(name,side))]>=0 && part!=Clavicle && part!=Ball;
    }
    // Some call the upper arm a shoulder.
    int &collar=out[B(Side("clavicle",side))],&arm=out[B(Side("upperarm",side))];
    if (arm<0 && collar>=0) std::swap(arm,collar);
    for (int f=0;f<5;++f) {
      std::vector<int> chain;
      for (int i=0;i<n;++i) if (words[i].part==Finger && words[i].side==side && words[i].finger==f) chain.push_back(i);
      std::stable_sort(chain.begin(),chain.end(),[&](int a,int b){return t.depth[a]<t.depth[b];});
      for (size_t k=0;k<chain.size() && k<3;++k) out[B(std::string(kFingers[f])+"_0"+std::to_string(k+1)+(side?"_r":"_l"))]=chain[k];
    }
  }
  named=known>=8;
  if (!named) std::fill(out.begin(),out.end(),-1);
  out[B("pelvis")]=named?best(Pelvis,-1):-1;
  out[B("neck_01")]=named?best(Neck,-1):-1;
  out[B("head")]=named?best(Head,-1):-1;
  ByShape(t,out);

  // The back: what lies between the hips and the shoulders, from below.
  const auto y=[&](const char* a,const char* b)->float {
    const int i=out[B(a)],j=out[B(b)];
    return i<0 || j<0 ? NAN : .5f*(s.at[i].y+s.at[j].y);
  };
  const float legs=y("thigh_l","thigh_r"),arms=y("upperarm_l","upperarm_r");
  if (!(arms>legs)) return out;
  std::vector<int> back;
  if (named) {
    for (int i=0;i<n;++i) if (words[i].part==Spine) back.push_back(i);
    std::stable_sort(back.begin(),back.end(),[&](int a,int b){return s.at[a].y<s.at[b].y;});
  }
  int& pelvis=out[B("pelvis")];
  if (pelvis<0) {
    const int common=t.Common(out[B("thigh_l")],out[B("thigh_r")]);
    if (!back.empty() && s.at[back[0]].y<legs+.12f*(arms-legs)) pelvis=back[0]; // Rigify: the first spine is the hips
    else pelvis=common;
  }
  const int chest=t.Common(out[B("upperarm_l")],out[B("upperarm_r")]);
  if (back.empty() && pelvis>=0 && t.Above(pelvis,chest)) back=t.Way(pelvis,chest);
  // Rigify calls neck and head spines, too.
  for (const int i:back) if (s.at[i].y>arms+.12f*(arms-legs) && i!=out[B("neck_01")]) {
    if (out[B("neck_01")]<0) out[B("neck_01")]=i; else if (out[B("head")]<0 || words[out[B("head")]].part!=Head) out[B("head")]=i;
  }
  std::erase_if(back,[&](int i){return i==pelvis || i==out[B("neck_01")] || i==out[B("head")] || s.at[i].y>arms+.12f*(arms-legs);});
  if (!back.empty()) {
    out[B("spine_03")]=back.back();
    if (back.size()>1) out[B("spine_01")]=back.front();
    if (back.size()>2) out[B("spine_02")]=back[back.size()/2];
  }
  return out;
}

namespace {
constexpr const char* kNext[][2]={{"upperarm","lowerarm"},{"lowerarm","hand"},{"hand","middle_01"},{"thigh","calf"},{"calf","foot"}};
// The bone at the other end of an arm, a leg or a finger, or -1.
int Next(int bone)
{
  const std::string name=kBones[bone].name;
  if (name.size()<3 || (name[name.size()-2]!='_')) return -1;
  const auto base=name.substr(0,name.size()-2),side=name.substr(name.size()-2);
  for (const auto& [a,b]:kNext) if (base==a) return B(b+side);
  if (base.ends_with("_01")) return B(base.substr(0,base.size()-1)+"2"+side);
  if (base.ends_with("_02")) return B(base.substr(0,base.size()-1)+"3"+side);
  return -1;
}
glm::quat Arc(glm::vec3 a,glm::vec3 b)
{
  const float la=glm::length(a),lb=glm::length(b);
  return la<1e-7f || lb<1e-7f ? glm::quat(1,0,0,0) : glm::rotation(a/la,b/lb);
}
bool IsFinger(int bone) { return std::any_of(std::begin(kFingers),std::end(kFingers),[&](auto* f){return std::string_view(kBones[bone].name).starts_with(f);}); }

struct Skin { // up to four bones a vertex, while bones are put together
  std::vector<std::vector<std::pair<int,float>>> of;
};
Skeleton::Influence Pack(std::vector<std::pair<int,float>> w)
{
  std::map<int,float> sum;
  for (auto [b,v]:w) sum[b]+=v;
  w.assign(sum.begin(),sum.end());
  std::stable_sort(w.begin(),w.end(),[](auto& a,auto& b){return a.second>b.second;});
  if (w.size()>4) w.resize(4);
  float all=0;
  for (auto& [_,v]:w) all+=v;
  Skeleton::Influence out;
  if (!(all>0)) return out;
  for (size_t k=0;k<w.size();++k) {out.joint[k]=uint16_t(w[k].first);out.weight[k]=uint16_t(std::lround(w[k].second/all*65535));}
  return out;
}

// ---- a model without bones -----------------------------------------------------------------------------------------
std::map<std::string,glm::vec3> GuessPoints(const Shape& s)
{
  std::map<std::string,glm::vec3> out;
  const float h=s.tall;
  out["chin"]={0,.87f*h,0};
  out["hips"]={0,.50f*h,0};
  for (int side=0;side<2;++side) {
    const float to=side?-1.f:1.f;
    glm::vec3 tip(0);
    for (const auto& v:s.p) if (v.y>.3f*h && v.x*to>tip.x*to) tip=v;
    const glm::vec3 shoulder(to*.115f*h,.81f*h,0),arm=tip-shoulder;
    out[Side("elbow",side)]=shoulder+.38f*arm;
    out[Side("wrist",side)]=shoulder+.74f*arm;
    out[Side("ankle",side)]={s.Mean(.05f*h,.02f*h,side),.055f*h,0};
    out[Side("knee",side)]={s.Mean(.28f*h,.02f*h,side),.28f*h,0};
  }
  for (auto& [_,v]:out) v.z=s.Depth(v.x,v.y);
  return out;
}

// Weights by the way through the body, not through the air between two legs: "Geodesic Voxel Binding for Production
// Character Meshes", Dionne and de Lasa 2013. Every bone spreads through the filled voxels of the body, a vertex follows
// the bones that are near on that way.
Skin BindVoxels(const MeshData& mesh,const std::vector<glm::vec3>& p,const std::vector<std::pair<int,std::pair<glm::vec3,glm::vec3>>>& bones,float tall)
{
  glm::vec3 low(1e9f),high(-1e9f);
  for (const auto& v:p) {low=glm::min(low,v);high=glm::max(high,v);}
  float size=tall/130;
  glm::vec3 lo;
  glm::ivec3 n;
  std::vector<int> number;
  std::vector<glm::ivec3> cells;
  const auto cell=[&](glm::vec3 v){return glm::clamp(glm::ivec3((v-lo)/size),glm::ivec3(0),n-1);};
  const auto index=[&](glm::ivec3 c){return size_t(c.x)+size_t(n.x)*(size_t(c.y)+size_t(n.y)*c.z);};
  // A person fills about 30,000 voxels of 1.3 cm. A round figure or a box fills a million: larger voxels then, so that
  // the time stays the same.
  constexpr size_t enough=150000;
  for (;;size*=std::max(1.1f,std::cbrt(float(cells.size())/enough))) {
    lo=low-glm::vec3(2*size);
    n=glm::ivec3((high-lo)/size)+glm::ivec3(3);
    Require(size_t(n.x)*n.y*n.z<40000000,"The model is too wide for a person. Is something else in the file?");
    std::vector<uint8_t> full(size_t(n.x)*n.y*n.z,0); // 1 skin, 2 air outside
    for (size_t i=0;i+2<mesh.indices.size();i+=3) {
      const auto a=p[mesh.indices[i]],b=p[mesh.indices[i+1]]-a,c=p[mesh.indices[i+2]]-a;
      const int steps=std::clamp(int(std::max({glm::length(b),glm::length(c),glm::length(b-c)})/size*2)+1,1,400);
      for (int u=0;u<=steps;++u) for (int v=0;u+v<=steps;++v) full[index(cell(a+b*(float(u)/steps)+c*(float(v)/steps)))]=1;
    }
    std::vector<size_t> open{0};
    full[0]=2;
    const std::ptrdiff_t step[6]={1,-1,n.x,-n.x,std::ptrdiff_t(n.x)*n.y,-std::ptrdiff_t(n.x)*n.y};
    while (!open.empty()) {
      const size_t at=open.back();
      open.pop_back();
      const glm::ivec3 c(int(at%n.x),int(at/n.x%n.y),int(at/n.x/n.y));
      for (int k=0;k<6;++k) {
        if (c[k/2]+(k%2?-1:1)<0 || c[k/2]+(k%2?-1:1)>=n[k/2]) continue;
        if (auto& f=full[at+step[k]];!f) {f=2;open.push_back(at+step[k]);}
      }
    }
    // The filled voxels as a list, so that a bone needs only as much room as the body has.
    number.assign(full.size(),-1);
    cells.clear();
    for (int z=0;z<n.z;++z) for (int y=0;y<n.y;++y) for (int x=0;x<n.x;++x)
      if (full[index({x,y,z})]!=2) {number[index({x,y,z})]=int(cells.size());cells.push_back({x,y,z});}
    if (cells.size()<=enough) break;
  }
  const auto near=[&](glm::vec3 at) {
    const auto c=cell(at);
    if (number[index(c)]>=0) return number[index(c)];
    int best=0;
    int64_t least=INT64_MAX;
    for (size_t i=0;i<cells.size();++i) {const auto d=cells[i]-c;if (const int64_t l=int64_t(d.x)*d.x+int64_t(d.y)*d.y+int64_t(d.z)*d.z;l<least) {least=l;best=int(i);}}
    return best;
  };
  std::vector<std::vector<float>> weight(p.size(),std::vector<float>(bones.size(),0));
  std::vector<int> home(p.size());
  for (size_t i=0;i<p.size();++i) home[i]=near(p[i]);
  for (size_t b=0;b<bones.size();++b) {
    std::vector<float> far(cells.size(),1e9f);
    using Entry=std::pair<float,int>;
    std::priority_queue<Entry,std::vector<Entry>,std::greater<>> queue;
    const auto [from,to]=bones[b].second;
    const int pieces=std::max(1,int(glm::distance(from,to)/size));
    for (int k=0;k<=pieces;++k) {
      const auto at=glm::mix(from,to,float(k)/pieces);
      const int c=near(at);
      const float d=glm::distance(at,lo+(glm::vec3(cells[c])+.5f)*size);
      if (const float start=d>size?d:0;start<far[c]) {far[c]=start;queue.push({start,c});}
    }
    while (!queue.empty()) {
      const auto [d,c]=queue.top();
      queue.pop();
      if (d>far[c]) continue;
      for (int z=-1;z<=1;++z) for (int y=-1;y<=1;++y) for (int x=-1;x<=1;++x) {
        const auto next=cells[c]+glm::ivec3(x,y,z);
        if (glm::any(glm::lessThan(next,glm::ivec3(0))) || glm::any(glm::greaterThanEqual(next,n))) continue;
        const int i=number[index(next)];
        const float further=d+size*std::sqrt(float(x*x+y*y+z*z));
        if (i>=0 && further<far[i]-1e-6f) {far[i]=further;queue.push({further,i});}
      }
    }
    for (size_t i=0;i<p.size();++i) {
      // Parts that touch nothing, a button or an eye, take the straight way.
      const auto line=to-from;
      const float u=glm::dot(line,line)>0?std::clamp(glm::dot(p[i]-from,line)/glm::dot(line,line),0.f,1.f):0.f;
      const float straight=glm::distance(p[i],from+u*line);
      const float d=(std::max(straight,far[home[i]]<1e8f?far[home[i]]:3*straight)+.25f*size)/tall;
      weight[i][b]=1/std::pow(.3f*d+.7f*d*d*12,3.f); // the paper squares it, a head then nods into its chin
    }
  }
  // Points at the same place belong together, also where the texture has a seam. A few rounds over the neighbours take
  // the steps of the voxels out.
  std::unordered_map<uint64_t,int> places;
  std::vector<int> group(p.size());
  for (size_t i=0;i<p.size();++i) {
    const auto q=glm::ivec3(glm::round((p[i]-lo)/(tall*2e-5f)));
    const uint64_t key=uint64_t(uint32_t(q.x)&0x1fffff)|uint64_t(uint32_t(q.y)&0x1fffff)<<21|uint64_t(uint32_t(q.z)&0x1fffff)<<42;
    group[i]=places.try_emplace(key,int(places.size())).first->second;
  }
  std::vector<std::vector<float>> w(places.size());
  for (size_t i=0;i<p.size();++i) if (auto& g=w[group[i]];g.empty()) {
    g=std::move(weight[i]);
    float all=0;
    for (float v:g) all+=v;
    for (float& v:g) v/=all;
  }
  std::vector<std::set<int>> beside(w.size());
  for (size_t i=0;i+2<mesh.indices.size();i+=3) for (int k=0;k<3;++k) {
    const int a=group[mesh.indices[i+k]],b=group[mesh.indices[i+(k+1)%3]];
    if (a!=b) {beside[a].insert(b);beside[b].insert(a);}
  }
  for (int round=0;round<4;++round) {
    const auto old=w;
    for (size_t i=0;i<w.size();++i) if (!beside[i].empty())
      for (size_t b=0;b<bones.size();++b) {
        float sum=0;
        for (int j:beside[i]) sum+=old[j][b];
        w[i][b]=.5f*old[i][b]+.5f*sum/float(beside[i].size());
      }
  }
  Skin out;
  out.of.resize(p.size());
  for (size_t i=0;i<p.size();++i) for (size_t b=0;b<bones.size();++b) if (w[group[i]][b]>.004f) out.of[i].push_back({bones[b].first,w[group[i]][b]});
  return out;
}

glm::mat4 Placed(glm::quat q,glm::vec3 at) { auto m=glm::mat4_cast(q); m[3]=glm::vec4(at,1); return m; }
} // namespace

std::vector<glm::quat> BodyTurns(const std::vector<glm::vec3>& at,const std::vector<bool>& have)
{
  std::vector<glm::quat> turn(kCount);
  const auto is=[&](int i){return have.empty() || have[i];};
  for (int i=0;i<kCount;++i) {
    turn[i]=glm::normalize(kBones[i].turn);
    if (!is(i)) continue;
    const int next=Next(i),up=kBones[i].parent;
    if (next>=0 && is(next)) turn[i]=Arc(kBones[next].at-kBones[i].at,at[next]-at[i])*turn[i];
    else if (IsFinger(i) && up>=0) turn[i]=turn[up]*glm::inverse(glm::normalize(kBones[up].turn))*turn[i];
    turn[i]=glm::normalize(turn[i]);
  }
  return turn;
}

void FitBody(MeshData& mesh,std::shared_ptr<Skeleton>& rig,const RigSettings& settings,BodyReport& report,const FaceShapes* face)
{
  report={};
  bool skinned=rig && !rig->joints.empty();
  const size_t count=mesh.vertices.size();
  Require(count>0,"There is nothing to see in this file.");
  Require(count<=Skeleton::maxVertices,"The model has more than 500,000 points. Make it simpler in the program it comes from.");
  report.skeleton=skinned;

  // Everything into the space of the file, as it stands there.
  std::vector<glm::vec3> p(count),normal(count);
  std::vector<glm::vec3> shapes[2];
  if (face) {shapes[0]=face->blink;shapes[1]=face->mouth;}
  std::vector<glm::mat4> old;
  SourceBones source;
  if (skinned) {
    std::vector<bool> joint(rig->nodes.size());
    for (const auto& j:rig->joints) joint[j.node]=true;
    for (size_t i=0;i<rig->nodes.size();++i) {
      const auto& n=rig->nodes[i];
      old.push_back(n.parent<0?n.local:old[n.parent]*n.local);
      source.name.push_back(n.name);
      source.parent.push_back(n.parent);
      source.at.push_back(glm::vec3(old.back()[3]));
      source.used.push_back(joint[i]);
    }
    std::vector<glm::mat4> palette;
    for (const auto& j:rig->joints) palette.push_back(old[j.node]*j.inverseBind);
    rig->influences.resize(count);
    for (size_t i=0;i<count;++i) {
      const auto& f=rig->influences[i];
      glm::mat4 m(0);
      float sum=0;
      for (int k=0;k<4;++k) if (f.weight[k]) {m+=palette[f.joint[k]]*float(f.weight[k]);sum+=f.weight[k];}
      if (sum>0) m/=sum; else m=glm::mat4(1);
      p[i]=glm::vec3(m*glm::vec4(mesh.vertices[i].position,1));
      const auto linear=glm::mat3(m);
      for (auto& d:shapes) if (i<d.size()) d[i]=linear*d[i];
      normal[i]=std::abs(glm::determinant(linear))>1e-18f?glm::transpose(glm::inverse(linear))*mesh.vertices[i].normal:mesh.vertices[i].normal;
      Require(std::isfinite(glm::dot(p[i],p[i])),"The skin of this model does not fit its bones.");
    }
  } else for (size_t i=0;i<count;++i) {p[i]=mesh.vertices[i].position;normal[i]=mesh.vertices[i].normal;}
  const auto box=[&](const std::vector<glm::vec3>& v) {
    std::pair<glm::vec3,glm::vec3> b(glm::vec3(1e9f),glm::vec3(-1e9f));
    for (const auto& q:v) {b.first=glm::min(b.first,q);b.second=glm::max(b.second,q);}
    return b;
  };

  // Which way is up and which way she looks.
  std::vector<int> found(kCount,-1);
  glm::quat right(1,0,0,0);
  const auto shape=[&](const std::vector<glm::vec3>& v){const auto b=box(v);return b.second-b.first;};
  if (skinned) {
    found=FindBodyBones(source,report.named);
    for (const auto& [ours,theirs]:settings.bones) if (const int b=B(ours);b>=0) {
      if (theirs=="-") {found[b]=-1;continue;}
      const auto it=std::find(source.name.begin(),source.name.end(),theirs);
      if (it==source.name.end()) continue;
      const int now=int(it-source.name.begin());
      // One bone has one meaning: whoever had it takes what this one had.
      for (int& other:found) if (other==now) other=found[b];
      found[b]=now;
    }
    if (!settings.fingers) for (int b=0;b<kCount;++b) if (IsFinger(b)) found[b]=-1;
    found[0]=-1;
    static const char* needed[]={"thigh_l","calf_l","foot_l","thigh_r","calf_r","foot_r","upperarm_l","lowerarm_l","hand_l","upperarm_r","lowerarm_r","hand_r"};
    for (auto* name:needed) if (found[B(name)]<0) report.lacks.push_back(name);
    for (size_t i=0;i<source.name.size();++i) report.bones.push_back({source.name[i],source.parent[i],source.at[i],""});
    skinned=report.lacks.empty();
  }
  if (skinned) {
    const auto at=[&](const char* name){return source.at[found[B(name)]];};
    auto up=.5f*(at("upperarm_l")+at("upperarm_r"))-.5f*(at("foot_l")+at("foot_r"));
    auto left=at("thigh_l")-at("thigh_r");
    Require(glm::length(up)>1e-6f && glm::length(left)>1e-7f,"The bones of this model lie on one spot.");
    // Straight along an axis of the file: a lean of the body is her stance.
    const auto snap=[](glm::vec3 v){int k=0;for (int i=1;i<3;++i) if (std::abs(v[i])>std::abs(v[k])) k=i;glm::vec3 o(0);o[k]=v[k]<0?-1.f:1.f;return o;};
    up=snap(up);
    left-=up*glm::dot(up,left);
    const auto axis=snap(left);
    // A model may stand turned, but nobody turns it by a few degrees on purpose.
    left=glm::dot(axis,glm::normalize(left))>.94f?axis:glm::normalize(left);
    right=glm::conjugate(glm::quat_cast(glm::mat3(left,up,glm::cross(left,up))));
  } else {
    auto e=shape(p);
    if (e.z>1.6f*e.y) right=glm::angleAxis(glm::radians(-90.f),glm::vec3(1,0,0));
    auto turned=p;
    const auto turn=[&](glm::quat q){right=q*right;for (size_t i=0;i<count;++i) turned[i]=right*p[i];e=shape(turned);};
    turn(glm::quat(1,0,0,0));
    if (e.z>1.5f*e.x) turn(glm::angleAxis(glm::radians(90.f),glm::vec3(0,1,0)));
    // Toes point to the front.
    const auto b=box(turned);
    const auto middle=[&](float from,float to){float lo=1e9f,hi=-1e9f;for (const auto& v:turned) if (const float h=(v.y-b.first.y)/e.y;h>=from && h<=to) {lo=std::min(lo,v.z);hi=std::max(hi,v.z);}return .5f*(lo+hi);};
    if (middle(0,.03f)<middle(.07f,.12f)) turn(glm::angleAxis(glm::radians(180.f),glm::vec3(0,1,0)));
  }
  right=glm::angleAxis(glm::radians(settings.front),glm::vec3(0,1,0))*right;
  report.turned=right;
  for (size_t i=0;i<count;++i) {p[i]=right*p[i];normal[i]=right*normal[i];}

  // Size and ground.
  auto b=box(p);
  const float raw=b.second.y-b.first.y;
  Require(raw>1e-6f,"The model is flat.");
  float natural=1;
  if (raw<1.1f || raw>2.6f) natural=raw>110 && raw<260?.01f:1.75f/raw;
  report.made=raw*natural*100;
  const float scale=settings.height>0?settings.height/100/raw:natural;
  const float tall=raw*scale;
  report.height=tall*100;
  float ground=b.first.y;
  glm::vec3 middle=.5f*(b.first+b.second);
  if (skinned) {
    // The soles stand on the ground, not the tip of a coat or a sword.
    std::set<int> feet;
    for (const char* name:{"foot_l","foot_r","ball_l","ball_r"}) if (const int f=found[B(name)];f>=0) feet.insert(f);
    float sole=1e9f;
    for (size_t i=0;i<count;++i) {
      const auto& f=rig->influences[i];
      int most=0;
      for (int k=1;k<4;++k) if (f.weight[k]>f.weight[most]) most=k;
      if (f.weight[most] && feet.contains(int(rig->joints[f.joint[most]].node))) sole=std::min(sole,p[i].y);
    }
    if (sole<1e8f) ground=sole;
    middle=right*(.5f*(source.at[found[B("thigh_l")]]+source.at[found[B("thigh_r")]]));
  } else middle.z=Shape{p,raw}.Depth(middle.x,ground+.5f*raw);
  const glm::vec3 shift=glm::vec3(-middle.x,-ground,-middle.z)*scale+glm::vec3(0,settings.foot/100,0);
  for (auto& v:p) v=v*scale+shift;

  for (auto& bone:report.bones) bone.at=right*bone.at*scale+shift;

  // Where our bones are in her.
  std::vector<glm::vec3> at(kCount,glm::vec3(0));
  std::vector<bool> have(kCount,false);
  const auto put=[&](const std::string& name,glm::vec3 v){at[B(name)]=v;have[B(name)]=true;};
  const auto is=[&](const char* name){return bool(have[B(name)]);};
  const float same=tall/1.78f; // the size of the reference
  if (skinned) {
    for (int i=0;i<kCount;++i) if (found[i]>=0) {at[i]=right*source.at[found[i]]*scale+shift;have[i]=true;}
    for (int i=0;i<kCount;++i) if (found[i]>=0) report.bones[found[i]].ours=kBones[i].name;
  } else {
    report.points=GuessPoints({p,tall});
    for (const auto& [name,v]:settings.points) if (report.points.contains(name)) report.points[name]=v*tall;
    const auto& q=report.points;
    const auto hips=q.at("hips"),chin=q.at("chin");
    const auto side=[&](const char* part,int s){return q.at(Side(part,s));};
    const float trunk=chin.y-hips.y;
    const auto spine=[&](float t){auto v=glm::mix(hips,chin,t);v.z=Shape{p,tall}.Depth(0,v.y);v.z-=.01f*tall;return v;};
    put("pelvis",hips);
    put("spine_01",spine(.18f));put("spine_02",spine(.40f));put("spine_03",spine(.63f));
    put("neck_01",spine(.90f));put("head",spine(1.02f));
    for (int s=0;s<2;++s) {
      const float to=s?-1.f:1.f;
      const auto elbow=side("elbow",s),wrist=side("wrist",s),knee=side("knee",s),ankle=side("ankle",s);
      // The shoulder lies on the line of the upper arm, a little inside of the body.
      glm::vec3 shoulder(hips.x+to*.105f*tall,hips.y+.80f*trunk,0);
      shoulder.z=Shape{p,tall}.Depth(shoulder.x,shoulder.y);
      put(Side("clavicle",s),{hips.x+to*.03f*tall,shoulder.y+.01f*tall,shoulder.z});
      put(Side("upperarm",s),shoulder);
      put(Side("lowerarm",s),elbow);
      put(Side("hand",s),wrist);
      put(Side("thigh",s),{hips.x+to*std::min(.052f*tall,.9f*std::abs(knee.x-hips.x)+.01f*tall),hips.y,hips.z});
      put(Side("calf",s),knee);
      put(Side("foot",s),ankle);
      float toe=ankle.z;
      for (const auto& v:p) if (v.y<.05f*tall && v.x*to>0) toe=std::max(toe,v.z);
      put(Side("ball",s),{ankle.x,.012f*tall,glm::mix(ankle.z,toe,.62f)});
    }
  }
  const auto missing=[&](const std::string& name,glm::vec3 v){if (!have[B(name)]) {put(name,v);report.missing.push_back(name);}};
  const auto ref=[&](const char* a,const char* c){return (kBones[B(c)].at-kBones[B(a)].at)*same;};
  const auto arms=.5f*(at[B("upperarm_l")]+at[B("upperarm_r")]),legs=.5f*(at[B("thigh_l")]+at[B("thigh_r")]);
  put("Root",glm::vec3(0));
  missing("pelvis",legs);
  missing("neck_01",arms+glm::vec3(0,.05f*tall,0));
  missing("head",at[B("neck_01")]+ref("neck_01","head"));
  missing("spine_03",glm::mix(at[B("pelvis")],at[B("neck_01")],.68f));
  missing("spine_01",glm::mix(at[B("pelvis")],at[B("spine_03")],.28f));
  missing("spine_02",glm::mix(at[B("spine_01")],at[B("spine_03")],.5f));
  for (int s=0;s<2;++s) {
    const auto name=[&](const char* part){return Side(part,s);};
    missing(name("clavicle"),glm::mix(glm::vec3(arms.x,arms.y,at[B(name("upperarm"))].z),at[B(name("upperarm"))],.3f));
    missing(name("ball"),glm::vec3(at[B(name("foot"))].x,.01f*tall,at[B(name("foot"))].z+.075f*tall));
    // Without fingers one point still says where the hand points.
    if (!is(name("middle_01").c_str())) {
      const auto along=at[B(name("hand"))]-at[B(name("lowerarm"))];
      put(name("middle_01"),at[B(name("hand"))]+glm::normalize(along)*.055f*tall);
    }
  }

  // The axes of our bones, turned with the arms, legs and fingers of this body.
  std::vector<glm::quat> turn=BodyTurns(at,have),stand(kCount);
  const auto arm=glm::normalize(at[B("hand_l")]-at[B("upperarm_l")]);
  const float down=glm::degrees(std::asin(std::clamp(-arm.y,-1.f,1.f)));
  report.stance=std::abs(down)<20?"T":down>=20 && down<70?"A":"own";

  // Her resting stance: as made, or arms and legs along the ones of the reference, then what was corrected by hand.
  std::vector<glm::vec3> rest=at;
  std::vector<glm::quat> bent(kCount,glm::quat(1,0,0,0)),hand(kCount,glm::quat(1,0,0,0));
  for (int i=0;i<kCount;++i) if (have[i]) {
    int up=kBones[i].parent;
    while (up>=0 && !have[up]) up=kBones[up].parent;
    const std::string_view name=kBones[i].name;
    const int next=Next(i);
    glm::quat now(1,0,0,0);
    if (IsFinger(i)) now=bent[up]*glm::inverse(hand[up]);
    else if (!settings.stance.empty() && next>=0 && have[next]) {
      auto to=kBones[next].at-kBones[i].at;
      if (settings.stance=="T" && !name.starts_with("thigh") && !name.starts_with("calf")) to={name.ends_with("_l")?1.f:-1.f,0,0};
      now=Arc(at[next]-at[i],to);
    }
    hand[i]=up>=0?hand[up]:glm::quat(1,0,0,0);
    if (const auto it=settings.turns.find(std::string(name));it!=settings.turns.end()) hand[i]=glm::quat(glm::radians(it->second))*hand[i];
    bent[i]=glm::normalize(hand[i]*now);
    if (up>=0) rest[i]=rest[up]+bent[up]*(at[i]-at[up]);
    stand[i]=glm::normalize(bent[i]*turn[i]);
  }
  // Straight legs may be longer than bent ones.
  const float lift=.5f*(at[B("foot_l")].y+at[B("foot_r")].y-rest[B("foot_l")].y-rest[B("foot_r")].y);
  for (int i=1;i<kCount;++i) rest[i].y+=lift;

  // The new skeleton.
  auto fresh=std::make_shared<Skeleton>();
  std::vector<int> node(kCount,-1);
  std::vector<glm::mat4> bind;
  const auto add=[&](std::string name,int parent,const glm::mat4& local,const glm::mat4& bound) {
    Skeleton::Node n;
    n.name=std::move(name);
    n.parent=parent;
    n.local=local;
    n.translation=glm::vec3(local[3]);
    const auto q=glm::normalize(glm::quat_cast(glm::mat3(local)));
    n.rotation={q.x,q.y,q.z,q.w};
    fresh->nodes.push_back(std::move(n));
    fresh->joints.push_back({uint32_t(fresh->nodes.size()-1),glm::inverse(bound)});
    bind.push_back(bound);
    return int(fresh->nodes.size())-1;
  };
  for (int i=0;i<kCount;++i) if (have[i]) {
    int up=kBones[i].parent;
    while (up>=0 && !have[up]) up=kBones[up].parent;
    const auto world=Placed(stand[i],rest[i]);
    node[i]=add(kBones[i].name,up<0?-1:node[up],up<0?world:glm::inverse(Placed(stand[up],rest[up]))*world,Placed(turn[i],at[i]));
  }

  std::vector<std::pair<int,std::pair<glm::vec3,glm::vec3>>> lines; // every bone as a line, for skin that has no bone
  for (int i=1;i<kCount;++i) if (have[i]) {
    const std::string name=kBones[i].name;
    if (IsFinger(i)) continue;
    glm::vec3 to=at[i];
    if (const int next=Next(i);next>=0) to=at[next];
    else if (name=="pelvis") to=at[B("spine_01")];
    else if (name=="spine_01") to=at[B("spine_02")];
    else if (name=="spine_02") to=at[B("spine_03")];
    else if (name=="spine_03") to=at[B("neck_01")];
    else if (name=="neck_01") to=at[B("head")];
    else if (name=="head") to={at[i].x,.97f*tall,at[i].z};
    else if (name.starts_with("clavicle")) to=at[B("upperarm"+name.substr(8))];
    else if (name.starts_with("foot")) to=at[B("ball"+name.substr(4))];
    else if (name.starts_with("ball")) to=at[i]+glm::vec3(0,0,.03f*tall);
    if (name.starts_with("hand") && !skinned) to=at[i]+1.7f*(to-at[i]);
    lines.push_back({node[i],{at[i],to}});
  }
  fresh->influences.resize(count);
  if (!skinned) {
    const auto skin=BindVoxels(mesh,p,lines,tall);
    for (size_t i=0;i<count;++i) fresh->influences[i]=Pack(skin.of[i]);
  } else {
    const auto nearest=[&](glm::vec3 v) {
      int best=lines[0].first;
      float least=1e9f;
      for (const auto& [n,l]:lines) {
        const auto line=l.second-l.first;
        const float u=glm::dot(line,line)>0?std::clamp(glm::dot(v-l.first,line)/glm::dot(line,line),0.f,1.f):0.f;
        if (const float d=glm::distance(v,l.first+u*line);d<least) {least=d;best=n;}
      }
      return best;
    };
    // Bones that are not ours stay when they move skin: eyes, jaw, twist bones, hair. They hang on the nearest of ours above.
    std::vector<int> goes(source.name.size(),-1);
    for (int i=0;i<kCount;++i) if (found[i]>=0) goes[found[i]]=node[i];
    std::vector<bool> moves(source.name.size());
    for (const auto& f:rig->influences) for (int k=0;k<4;++k) if (f.weight[k]>600) moves[rig->joints[f.joint[k]].node]=true;
    size_t extra=0;
    for (size_t i=0;i<goes.size();++i) extra+=goes[i]<0 && moves[i];
    const bool keep=fresh->nodes.size()+extra<=Skeleton::maxJoints;
    std::vector<int> above(source.name.size(),-1);
    for (size_t i=0;i<goes.size();++i) above[i]=goes[i]>=0?goes[i]:source.parent[i]>=0?above[source.parent[i]]:-1;
    for (size_t i=0;i<goes.size();++i) if (goes[i]<0) {
      const auto place=right*source.at[i]*scale+shift;
      const int up=above[i]>=0?above[i]:nearest(place);
      goes[i]=up;
      if (!keep || !moves[i]) continue;
      auto axes=glm::mat3(old[i]);
      for (int k=0;k<3;++k) axes[k]=glm::normalize(axes[k]);
      if (glm::determinant(axes)<0) axes[0]*=-1.f;
      const auto bound=Placed(glm::normalize(right*glm::quat_cast(axes)),place);
      auto name=source.name[i];
      while (std::any_of(fresh->nodes.begin(),fresh->nodes.end(),[&](const auto& n){return n.name==name;})) name="own_"+name;
      goes[i]=add(name,up,glm::inverse(bind[up])*bound,bound);
    }
    for (size_t i=0;i<count;++i) {
      const auto& f=rig->influences[i];
      std::vector<std::pair<int,float>> w;
      for (int k=0;k<4;++k) if (f.weight[k]) w.push_back({goes[rig->joints[f.joint[k]].node],f.weight[k]/65535.f});
      if (w.empty()) w.push_back({nearest(p[i]),1.f}); // eyes and buttons that only hung on a bone
      fresh->influences[i]=Pack(std::move(w));
    }
  }
  for (size_t i=0;i<count;++i) {mesh.vertices[i].position=p[i];mesh.vertices[i].normal=glm::length(normal[i])>1e-12f?glm::normalize(normal[i]):glm::vec3(0,1,0);}
  // A shape key moves its points nearly along one line: a bone that goes that way, with the share of each point as weight.
  const char* clips[]={"face_blink","face_mouth"};
  for (int k=0;k<2;++k) if (shapes[k].size()==count) {
    size_t most=0;
    for (size_t i=0;i<count;++i) if (glm::length(shapes[k][i])>glm::length(shapes[k][most])) most=i;
    const auto way=right*shapes[k][most]*scale;
    if (glm::length(way)<.0005f*tall || fresh->nodes.size()>=Skeleton::maxJoints) continue;
    const int head=node[B("head")];
    const auto bound=Placed(glm::quat(1,0,0,0),p[most]);
    const auto local=glm::inverse(bind[head])*bound;
    const int bone=add(clips[k],head,local,bound);
    for (size_t i=0;i<count;++i) {
      const float share=std::clamp(glm::dot(right*shapes[k][i]*scale,way)/glm::dot(way,way),0.f,1.f);
      if (share<.02f) continue;
      std::vector<std::pair<int,float>> w{{bone,share}};
      for (int j=0;j<4;++j) if (fresh->influences[i].weight[j]) w.push_back({fresh->influences[i].joint[j],(1-share)*fresh->influences[i].weight[j]/65535.f});
      fresh->influences[i]=Pack(std::move(w));
    }
    Skeleton::Clip clip;
    clip.name=clips[k];
    clip.duration=1;
    Skeleton::Track track;
    track.node=uint32_t(bone);
    track.path=Skeleton::Track::Translation;
    track.times={0,1};
    const auto moved=local*glm::vec4(way,1);
    track.values={glm::vec4(glm::vec3(local[3]),0),glm::vec4(glm::vec3(moved),0)};
    clip.tracks.push_back(std::move(track));
    fresh->clips.push_back(std::move(clip));
    report.face.push_back(clips[k]);
  }
  fresh->scale=1;
  rig=std::move(fresh);
}
} // namespace cave
