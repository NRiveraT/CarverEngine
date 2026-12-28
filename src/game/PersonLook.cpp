#include <game/LookParts.h>
#include <game/PersonWear.h>

#include <engine/Paths.h>
#include <engine/core/Files.h>
#include <engine/scene/BodyRig.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <random>
#include <stdexcept>
#include <unordered_map>

namespace cave {
namespace {
namespace fs=std::filesystem;

fs::path Folder() { return ProjectRoot()/"assets"/"people"; }
void Require(bool ok,const std::string& message) { if (!ok) throw std::runtime_error(message); }

// ---- the sliders ---------------------------------------------------------------------------------------------------
// What a slider moves: shape changes of assets/people/base/base.json, each by a part of the slider.
struct Move { const char* shape; float by=1; };
struct Slider {
  LookValue value;
  std::vector<Move> moves;
};

const std::vector<Slider>& Sliders()
{
  static const std::vector<Slider> all=[] {
    std::vector<Slider> v;
    std::string tool,group;
    const auto big=[&](const char* id,const char* label,const char* tip,const char* unit,float low,float high,float usual) {
      v.push_back({{id,label,tool,group,tip,unit,low,high,usual},{}});
    };
    const auto both=[&](const char* id,const char* label,const char* tip,std::vector<Move> moves) {
      v.push_back({{id,label,tool,group,tip,"",-1,1,0},std::move(moves)});
    };
    const auto more=[&](const char* id,const char* label,const char* tip,std::vector<Move> moves) { // there is no opposite
      v.push_back({{id,label,tool,group,tip,"",0,1,0},std::move(moves)});
    };
    tool="Body";
    group="Whole body";
    big("female","Male to female","0 is a man, 1 is a woman","",0,1,.5f);
    big("age","Age","Skin, posture and shape of the body grow older","years",18,90,30);
    big("height","Height","Exact height without shoes and hair","cm",145,210,172);
    big("weight","Weight","Thin to heavy","",0,1,.5f);
    big("muscle","Muscle","Weak to very strong","",0,1,.5f);
    big("proportions","Proportions","Uneven to ideal build","",0,1,.5f);
    group="Skin";
    big("tone","Skin tone","Very light to very dark","",0,100,40);
    group="Ancestry";
    big("african","African","Share of this ancestry, the three are weighed against each other","",0,1,.34f);
    big("asian","Asian","Share of this ancestry, the three are weighed against each other","",0,1,.33f);
    big("european","European","Share of this ancestry, the three are weighed against each other","",0,1,.33f);
    group="Head and neck";
    both("head_size","Head size","The whole head smaller or larger",{{"head-scale-horiz"},{"head-scale-vert"},{"head-scale-depth"}});
    both("neck","Neck width","Slim to thick",{{"measure-neck-circ"}});
    both("neck_length","Neck length","Short to long",{{"measure-neck-height"}});
    group="Upper body";
    both("shoulders","Shoulders","Narrow to wide",{{"measure-shoulder-dist"}});
    both("chest","Chest","Flat to deep ribcage",{{"torso-scale-depth"},{"measure-bust-circ",.5f}});
    both("chest_muscle","Chest muscle","Soft to strong",{{"torso-muscle-pectoral"}});
    both("back","Back","Narrow to broad back muscles",{{"torso-muscle-dorsi"}});
    both("taper","Taper","Straight to V shape",{{"torso-vshape"}});
    both("bust","Bust size","Small to large, for women",{});
    both("bust_firm","Bust firmness","Low to high, for women",{});
    both("torso_length","Torso length","Short to long",{{"torso-scale-vert"}});
    group="Middle";
    both("waist","Waist","Slim to wide",{{"measure-waist-circ"}});
    both("belly","Belly","Flat to round",{{"stomach-pregnant"}});
    both("belly_firm","Belly firmness","Soft to trained",{{"stomach-tone"}});
    both("hips","Hips","Narrow to wide",{{"hip-scale-horiz"}});
    both("bottom","Bottom","Flat to full",{{"buttocks-volume"}});
    group="Arms";
    both("arm_length","Arm length","Short to long",{{"measure-upperarm-length"},{"measure-lowerarm-length"}});
    both("arms","Upper arms","Thin to thick",{{"measure-upperarm-circ"}});
    both("arm_muscle","Arm muscle","Weak to strong",{{"upperarm-muscle"},{"upperarm-shoulder-muscle",.7f},{"lowerarm-muscle",.7f}});
    both("forearms","Forearms","Thin to thick",{{"lowerarm-scale-horiz"},{"lowerarm-scale-depth"}});
    both("hands","Hands","Small to large",{{"hand-scale"}});
    both("fingers","Fingers","Slim to thick",{{"hand-fingers-diameter"}});
    both("finger_length","Finger length","Short to long",{{"hand-fingers-length"}});
    group="Legs";
    both("leg_length","Leg length","Short to long, the height stays",{{"upperlegs-height"},{"lowerlegs-height"}});
    both("legs","Thighs","Thin to thick",{{"measure-thigh-circ"}});
    both("leg_muscle","Leg muscle","Weak to strong",{{"upperleg-muscle"},{"lowerleg-muscle"}});
    both("calves","Calves","Thin to thick",{{"measure-calf-circ"}});
    both("ankles","Ankles","Thin to thick",{{"measure-ankle-circ"}});
    both("feet","Feet","Small to large",{{"foot-scale"}});

    tool="Face";
    group="Shape of the head";
    both("head_width","Head width","Narrow to wide",{{"head-scale-horiz"}});
    both("head_height","Head height","Short to long",{{"head-scale-vert"}});
    both("head_depth","Head depth","Flat to deep, seen from the side",{{"head-scale-depth"}});
    both("head_back","Back of the head","Flat to round",{{"head-back-scale-depth"}});
    both("face_full","Fullness","Lean to full face",{{"head-fat"}});
    both("face_age","Lines of age","Smooth to marked",{{"head-age"}});
    more("face_oval","Oval","More oval",{{"head-oval"}});
    more("face_round","Round","More round",{{"head-round"}});
    more("face_square","Square","More square",{{"head-square"}});
    more("face_long","Long","More rectangular",{{"head-rectangular"}});
    more("face_heart","Heart","Wide forehead, narrow chin",{{"head-invertedtriangular"}});
    more("face_pear","Pear","Narrow forehead, wide jaw",{{"head-triangular"}});
    more("face_diamond","Diamond","Wide cheekbones, narrow forehead and chin",{{"head-diamond"}});
    group="Forehead";
    both("forehead_height","Forehead height","Low to high",{{"forehead-scale-vert"}});
    both("forehead_slope","Forehead slope","Leaning back to upright",{{"forehead-trans-forward"}});
    both("forehead_round","Forehead curve","Flat to round",{{"forehead-nubian"}});
    both("temples","Temples","Hollow to full",{{"forehead-temple"}});
    group="Brows";
    both("brow_height","Brow height","Low to high",{{"eyebrows-trans-up"}});
    both("brow_angle","Brow angle","Outer ends down to up",{{"eyebrows-angle-up"}});
    both("brow_ridge","Brow ridge","Flat to strong",{{"eyebrows-trans-forward"}});
    group="Eyes";
    both("eye_size","Eye size","Small to large",{{"eye-scale"}});
    both("eye_open","Eye opening","Narrow to wide open",{{"eye-height2"},{"eye-height1",.5f},{"eye-height3",.5f}});
    both("eye_distance","Eye distance","Close together to far apart",{{"eye-trans-out"}});
    both("eye_height","Eye height","Low to high in the face",{{"eye-trans-up"}});
    both("eye_inner","Inner corners","Down to up",{{"eye-corner1-up"}});
    both("eye_outer","Outer corners","Down to up",{{"eye-corner2-up"}});
    both("eye_depth","Eye depth","Deep to flat",{{"eye-push1-out"},{"eye-push2-out"}});
    both("eye_lid","Lid fold","Low to high fold of the upper lid",{{"eye-eyefold-up"}});
    both("eye_fold","Inner fold","Fold over the inner corner",{{"eye-epicanthus-out",-1}});
    both("eye_bags","Eye bags","Smooth to heavy",{{"eye-bag"}});
    group="Nose";
    both("nose_size","Nose size","Small to large",{{"nose-volume"}});
    both("nose_length","Nose length","Short to long",{{"nose-scale-vert"}});
    both("nose_width","Nose width","Narrow to wide",{{"nose-scale-horiz"}});
    both("nose_depth","Nose depth","Flat to far out",{{"nose-scale-depth"}});
    both("nose_height","Nose height","Low to high in the face",{{"nose-trans-up"}});
    both("nose_bridge","Bridge width","Narrow to wide between the eyes",{{"nose-width1"},{"nose-width2"}});
    both("nose_hump","Hump","Hollow to humped bridge",{{"nose-hump"}});
    both("nose_curve","Curve","Hollow to arched, seen from the side",{{"nose-curve-convex"}});
    both("nose_straight","Straight bridge","Deep to straight between forehead and nose",{{"nose-greek"}});
    both("nose_tip","Tip height","Pointing down to up",{{"nose-point-up"}});
    both("nose_tip_width","Tip width","Pointed to broad",{{"nose-point-width"}});
    both("nostrils","Nostrils","Narrow to wide",{{"nose-nostrils-width"},{"nose-flaring",.5f}});
    group="Mouth";
    both("mouth_width","Mouth width","Narrow to wide",{{"mouth-scale-horiz"}});
    both("mouth_height","Mouth height","Low to high in the face",{{"mouth-trans-up"}});
    both("mouth_depth","Mouth depth","Back to front",{{"mouth-trans-forward"}});
    both("lip_upper","Upper lip","Thin to full",{{"mouth-upperlip-volume"},{"mouth-upperlip-height"}});
    both("lip_lower","Lower lip","Thin to full",{{"mouth-lowerlip-volume"},{"mouth-lowerlip-height"}});
    both("mouth_corners","Mouth corners","Down to up",{{"mouth-angles-up"}});
    both("lip_bow","Cupid's bow","Flat to curved upper lip",{{"mouth-cupidsbow"}});
    both("laugh_lines","Laugh lines","Smooth to deep",{{"mouth-laugh-lines-out",-1}});
    group="Cheeks";
    both("cheekbones","Cheekbones","Flat to strong",{{"cheek-bones"}});
    both("cheek_height","Cheek height","Low to high",{{"cheek-trans-up"}});
    both("cheeks","Cheeks","Hollow to full",{{"cheek-volume"},{"cheek-inner",.5f}});
    group="Chin and jaw";
    both("jaw","Jaw width","Narrow to wide",{{"chin-bones"}});
    both("jaw_drop","Jaw line","High to low",{{"chin-jaw-drop"}});
    both("chin_width","Chin width","Narrow to wide",{{"chin-width"}});
    both("chin_height","Chin height","Short to long",{{"chin-height"}});
    both("chin_out","Chin","Weak to strong, seen from the side",{{"chin-prominent"}});
    both("jaw_forward","Lower jaw","Back to front",{{"chin-prognathism"}});
    both("chin_cleft","Chin cleft","None to deep",{{"chin-cleft"}});
    both("chin_double","Double chin","Firm to soft below the chin",{{"neck-double"}});
    group="Ears";
    both("ear_size","Ear size","Small to large",{{"ear-scale"}});
    both("ear_out","Ears stand out","Close to the head to far out",{{"ear-wing"}});
    both("ear_height","Ear height","Low to high",{{"ear-trans-up"}});
    both("ear_lobe","Ear lobe","Small to large",{{"ear-lobe"}});
    more("ear_point","Pointed ears","Round to pointed",{{"ear-shape-pointed"}});
    return v;
  }();
  return all;
}
const Slider* SliderOf(const std::string& id)
{
  static const auto known=[] {
    std::unordered_map<std::string,const Slider*> m;
    for (const auto& s:Sliders()) m[s.value.id]=&s;
    return m;
  }();
  const auto it=known.find(id);
  return it==known.end()?nullptr:it->second;
}

float* Big(PersonLook& look,const std::string& id)
{
  if (id=="female") return &look.female;
  if (id=="age") return &look.age;
  if (id=="height") return &look.height;
  if (id=="weight") return &look.weight;
  if (id=="muscle") return &look.muscle;
  if (id=="proportions") return &look.proportions;
  if (id=="african") return &look.african;
  if (id=="asian") return &look.asian;
  if (id=="european") return &look.european;
  if (id=="tone") return &look.tone;
  return nullptr;
}
// A file written by hand may say anything. Nobody is younger than 18.
float Within(const LookValue& v,float value) { return std::isfinite(value)?std::clamp(value,v.low,v.high):v.usual; }

// ---- the base, made by tools/people/base.py ------------------------------------------------------------------------
struct Change { size_t at=0; uint32_t count=0; float scale=0; }; // count 0: every point
struct Base {
  std::string error;
  size_t points=0;
  std::vector<glm::vec3> at;
  std::vector<uint32_t> corner,triangle;                 // corner: its point
  std::vector<glm::vec2> uv;
  std::vector<glm::u8vec4> bones;
  std::vector<glm::vec4> weights;
  std::vector<uint8_t> region;                           // 1 top, 2 trousers, 3 shoes. Skin: only what they cover
  std::vector<std::vector<uint32_t>> joints;
  struct Part { uint32_t first=0,count=0; } skin,tights; // triangles
  std::vector<uint8_t> shape;                            // shapes.bin
  struct Big { std::vector<int> shares; Change change; };
  std::vector<Big> big;                                  // sums, height and proportions apart
  std::map<std::string,std::pair<Change,Change>> shapes; // less and more
  struct Picture { std::string name,age,sex,from; glm::vec3 colour; };
  std::vector<Picture> skins;
  std::vector<std::string> skinNames;
};
// The parts a name of the big shape changes is made of. A file counts with the product of its shares.
constexpr const char* kShares[]={"female","male","young","old","minmuscle","averagemuscle","maxmuscle","minweight","averageweight","maxweight",
  "african","asian","european","mincup","averagecup","maxcup","minfirmness","averagefirmness","maxfirmness",
  "uncommonproportions","idealproportions","minheight","maxheight"};
constexpr int kMinHeight=int(std::size(kShares))-2,kMaxHeight=kMinHeight+1;

const Base& TheBase()
{
  static const Base base=[] {
    Base b;
    try {
      const auto text=ReadTextFile((Folder()/"base"/"base.json").string());
      const auto bytes=ReadBinaryFile((Folder()/"base"/"base.bin").string());
      auto shape=ReadBinaryFile((Folder()/"base"/"shapes.bin").string());
      Require(text && bytes && shape,"The folder assets/people/base is not complete.");
      const auto info=json::parse(*text);
      b.points=info.at("points");
      const auto read=[&]<class T>(const char* name,std::vector<T>& out,size_t each=1) {
        const size_t at=info.at(name).at("at"),count=size_t(info.at(name).at("count"))*each;
        Require(at<=bytes->size() && count*sizeof(T)<=bytes->size()-at,"base.bin is damaged.");
        out.resize(count);
        std::memcpy(out.data(),bytes->data()+at,count*sizeof(T));
      };
      read("at",b.at);
      read("corners",b.corner);
      read("uv",b.uv);
      read("triangles",b.triangle,3);
      read("region",b.region);
      std::vector<glm::u8vec4> bone;
      std::vector<glm::u16vec4> weight;
      read("boneOf",bone);
      read("weightOf",weight);
      Require(b.at.size()==b.points && bone.size()==b.points && weight.size()==b.points && b.region.size()==b.points &&
              b.uv.size()==b.corner.size(),"base.bin is damaged.");
      for (const auto c:b.corner) Require(c<b.points,"base.bin is damaged.");
      for (const auto t:b.triangle) Require(t<b.corner.size(),"base.bin is damaged.");
      // Bones by name, so that both lists may have their own order.
      std::vector<int> ours;
      for (const auto& name:info.at("bones")) ours.push_back(BodyBoneOf(name.get<std::string>()));
      b.joints.resize(BodyBones().size());
      for (size_t i=0;i<ours.size();++i) {
        Require(ours[i]>=0,"base.json has a bone that Carver does not know.");
        b.joints[ours[i]]=info.at("joints").at(i).get<std::vector<uint32_t>>();
        for (const auto p:b.joints[ours[i]]) Require(p<b.points,"base.json is damaged.");
      }
      for (size_t i=0;i<b.points;++i) {
        for (int k=0;k<4;++k) {
          Require(bone[i][k]<ours.size(),"base.bin is damaged.");
          bone[i][k]=uint8_t(ours[bone[i][k]]);
        }
        b.weights.push_back(glm::vec4(weight[i])/65535.f);
      }
      b.bones=std::move(bone);
      for (const auto& p:info.at("parts")) {
        const Base::Part part{p.at("first"),p.at("count")};
        Require(3*(size_t(part.first)+part.count)<=b.triangle.size(),"base.json is damaged.");
        const std::string name=p.at("name");
        if (name=="body") b.skin=part;
        else if (name=="tights") b.tights=part;
      }
      b.shape=std::move(*shape);
      const auto change=[&](const json& j) {
        Change c{j.at("at"),j.at("count"),float(j.at("scale"))/10.f}; // decimetres
        const size_t size=c.count?size_t(c.count)*8:b.points*6;
        Require(c.at%2==0 && c.at<=b.shape.size() && size<=b.shape.size()-c.at,"shapes.bin is damaged.");
        for (size_t i=0;i<c.count;++i) {
          uint16_t p;
          std::memcpy(&p,b.shape.data()+c.at+2*i,2);
          Require(p<b.points,"shapes.bin is damaged.");
        }
        return c;
      };
      for (const auto& [name,entry]:info.at("big").items()) {
        Base::Big big;
        big.change=change(entry);
        for (size_t at=0;at<=name.size();) {
          const size_t end=std::min(name.find('-',at),name.size());
          const auto word=name.substr(at,end-at);
          const auto it=std::find_if(std::begin(kShares),std::end(kShares),[&](auto* s){return word==s;});
          Require(it!=std::end(kShares),"base.json has the unknown word "+word+".");
          big.shares.push_back(int(it-std::begin(kShares)));
          at=end+1;
        }
        b.big.push_back(std::move(big));
      }
      for (const auto& [name,entry]:info.at("shapes").items()) {
        auto& s=b.shapes[name];
        if (entry.contains("less")) s.first=change(entry.at("less"));
        if (entry.contains("more")) s.second=change(entry.at("more"));
      }
      for (const auto& s:info.at("skins")) {
        b.skins.push_back({s.at("name"),s.at("age"),s.at("sex"),s.at("from"),s.at("colour").get<glm::vec3>()});
        b.skinNames.push_back(b.skins.back().name);
      }
      Require(!b.skins.empty() && b.skin.count && b.tights.count,"base.json is not complete.");
      for (auto& p:b.at) p/=10.f;
    } catch (const std::exception& e) {b.error=std::string("The body data for people made in Carver cannot be read. ")+e.what();}
    return b;
  }();
  return base;
}

void AddChange(const Base& base,const Change& c,float by,std::vector<glm::vec3>& at)
{
  if (c.scale==0 || by==0) return;
  const float s=c.scale*by;
  const uint8_t* data=base.shape.data()+c.at;
  if (!c.count) {
    const auto* v=reinterpret_cast<const int16_t*>(data); // even places in the file, see Change
    auto* out=&at[0].x;
    for (size_t i=0;i<3*base.points;++i) out[i]+=s*v[i];
    return;
  }
  const auto* p=reinterpret_cast<const uint16_t*>(data);
  const auto* v=reinterpret_cast<const int16_t*>(data+2*size_t(c.count));
  for (size_t i=0;i<c.count;++i) at[p[i]]+=s*glm::vec3(v[3*i],v[3*i+1],v[3*i+2]);
}

std::array<float,std::size(kShares)> SharesOf(const PersonLook& look)
{
  const auto value=[&](const char* id){return Within(SliderOf(id)->value,LookGet(look,id));};
  std::array<float,std::size(kShares)> s{};
  const auto set=[&](const char* name,float v) {
    for (size_t i=0;i<s.size();++i) if (!std::strcmp(kShares[i],name)) s[i]=v;
  };
  const auto three=[&](const std::string& what,float v) { // 0 min, .5 average, 1 max
    set(("min"+what).c_str(),std::max(0.f,1-2*v));
    set(("average"+what).c_str(),1-std::abs(2*v-1));
    set(("max"+what).c_str(),std::max(0.f,2*v-1));
  };
  const float female=value("female"),old=std::clamp((value("age")-25)/65,0.f,1.f);
  set("female",female);set("male",1-female);
  set("young",1-old);set("old",old);
  three("muscle",value("muscle"));
  three("weight",value("weight"));
  three("cup",.5f+.5f*value("bust"));
  three("firmness",.5f+.5f*value("bust_firm"));
  const float ideal=value("proportions");
  set("uncommonproportions",std::max(0.f,1-2*ideal));
  set("idealproportions",std::max(0.f,2*ideal-1));
  float a=value("african"),b=value("asian"),c=value("european"),sum=a+b+c;
  if (sum<1e-4f) {a=b=c=1;sum=3;}
  set("african",a/sum);set("asian",b/sum);set("european",c/sum);
  return s;
}

// Lowest and highest point of the skin.
glm::vec2 Range(const Base& base,const std::vector<glm::vec3>& at)
{
  glm::vec2 r(1e9f,-1e9f);
  for (size_t i=3*size_t(base.skin.first);i<3*size_t(base.skin.first+base.skin.count);++i) {
    const float y=at[base.corner[base.triangle[i]]].y;
    r={std::min(r.x,y),std::max(r.y,y)};
  }
  return r;
}

// ---- skin ----------------------------------------------------------------------------------------------------------
constexpr float kDarkPictures=55; // from this tone on, as in tools/people/base.py
glm::vec3 ToneColour(float tone)  // linear
{
  static const std::pair<float,glm::vec3> steps[]={{0,{.80f,.52f,.40f}},{20,{.70f,.39f,.26f}},{40,{.52f,.26f,.155f}},{55,{.36f,.165f,.09f}},
                                                   {75,{.19f,.078f,.040f}},{100,{.06f,.024f,.014f}}};
  for (size_t i=1;i<std::size(steps);++i) if (tone<=steps[i].first)
    return glm::mix(steps[i-1].second,steps[i].second,(tone-steps[i-1].first)/(steps[i].first-steps[i-1].first));
  return std::end(steps)[-1].second;
}
const Base::Picture& SkinOf(const Base& base,const PersonLook& look)
{
  for (const auto& p:base.skins) if (p.name==look.skin) return p;
  const std::string from=look.tone>=kDarkPictures?"african":look.asian>look.european?"asian":"european";
  const std::string age=look.age<38?"young":look.age<60?"middle":"old",sex=look.female>=.5f?"female":"male";
  for (const auto& p:base.skins) if (p.from==from && p.age==age && p.sex==sex) return p;
  return base.skins.front();
}
} // namespace

const std::vector<LookValue>& LookValues()
{
  static const auto values=[] {
    std::vector<LookValue> v;
    for (const auto& s:Sliders()) v.push_back(s.value);
    return v;
  }();
  return values;
}

float LookGet(const PersonLook& look,const std::string& id)
{
  if (const float* big=Big(const_cast<PersonLook&>(look),id)) return *big;
  const auto found=look.shape.find(id);
  return found==look.shape.end()?0:found->second;
}

void LookSet(PersonLook& look,const std::string& id,float value)
{
  const auto* slider=SliderOf(id);
  if (!slider) return;
  value=Within(slider->value,value);
  if (float* big=Big(look,id)) {*big=value;return;}
  if (value==0) look.shape.erase(id);
  else look.shape[id]=value;
}

const std::vector<std::string>& LookSkins() { return TheBase().skinNames; }

bool ShapeBody(const PersonLook& look,LookBody& out,std::string& error)
{
  const auto& base=TheBase();
  if (!base.error.empty()) {error=base.error;return false;}
  const auto shares=SharesOf(look);
  out.at=base.at;
  std::vector<std::pair<const Base::Big*,float>> tall,small;
  for (const auto& big:base.big) {
    float by=1;
    int height=0;
    for (const int s:big.shares) if (s==kMinHeight || s==kMaxHeight) height=s; else by*=shares[s];
    if (by<=0) continue;
    if (height) (height==kMaxHeight?tall:small).push_back({&big,by});
    else AddChange(base,big.change,by,out.at);
  }
  for (const auto& [id,raw]:look.shape) {
    const auto* slider=SliderOf(id);
    if (!slider) continue; // of a newer Carver
    const float v=Within(slider->value,raw);
    for (const auto& move:slider->moves) {
      const auto found=base.shapes.find(move.shape);
      if (found==base.shapes.end()) {error="assets/people/base has no shape "+std::string(move.shape)+".";return false;}
      const float by=v*move.by;
      AddChange(base,by<0?found->second.first:found->second.second,std::abs(by),out.at);
    }
  }
  // Tall and short people are built differently: first the shape changes for height as far as they go, the rest is scale.
  const float wanted=Within(SliderOf("height")->value,look.height)/100;
  auto range=Range(base,out.at);
  const auto& toward=wanted>range.y-range.x?tall:small;
  if (!toward.empty()) {
    auto far=out.at;
    for (const auto& [big,by]:toward) AddChange(base,big->change,by,far);
    const auto end=Range(base,far);
    const float now=range.y-range.x,then=end.y-end.x;
    const float part=std::abs(then-now)>1e-4f?std::clamp((wanted-now)/(then-now),0.f,1.f):0.f;
    for (size_t i=0;i<far.size();++i) out.at[i]=glm::mix(out.at[i],far[i],part);
    range=Range(base,out.at);
  }
  const auto joint=[&](int bone) {
    glm::vec3 sum(0);
    for (const auto p:base.joints[bone]) sum+=out.at[p];
    return sum/float(std::max<size_t>(base.joints[bone].size(),1));
  };
  const float scale=wanted/std::max(range.y-range.x,.1f);
  const glm::vec3 shift(0,range.x,.5f*(joint(BodyBoneOf("thigh_l")).z+joint(BodyBoneOf("thigh_r")).z));
  for (auto& p:out.at) p=(p-shift)*scale;
  out.joints.resize(base.joints.size());
  for (size_t i=0;i<out.joints.size();++i) out.joints[i]=joint(int(i));
  out.joints[0]=glm::vec3(0); // the top bone stands on the ground
  out.normal.assign(base.points,glm::vec3(0));
  for (size_t i=0;i<base.triangle.size();i+=3) {
    const auto a=base.corner[base.triangle[i]],b=base.corner[base.triangle[i+1]],c=base.corner[base.triangle[i+2]];
    const auto n=glm::cross(out.at[b]-out.at[a],out.at[c]-out.at[a]);
    out.normal[a]+=n;out.normal[b]+=n;out.normal[c]+=n;
  }
  for (auto& n:out.normal) {const float l=glm::length(n);n=l>1e-12f?n/l:glm::vec3(0,1,0);}
  out.bones=base.bones;
  out.weights=base.weights;
  return true;
}

bool LookParts(const PersonLook& look,const LookBody& body,std::vector<LookPart>& out,std::string& error,bool quick)
{
  const auto& base=TheBase();
  if (!base.error.empty()) {error=base.error;return false;}
  if (body.at.size()!=base.points) {error="This is not a body of assets/people/base.";return false;}
  out.clear();
  // One piece of the base: `take` says which triangles, `place` says where a point is.
  const auto piece=[&](const std::string& name,Base::Part part,auto take,auto place) {
    LookPart p;
    p.name=name;
    std::unordered_map<uint32_t,uint32_t> seen;
    for (size_t t=3*size_t(part.first);t<3*size_t(part.first+part.count);t+=3) {
      const uint32_t* c=&base.triangle[t];
      if (!take(base.corner[c[0]],base.corner[c[1]],base.corner[c[2]])) continue;
      for (int k=0;k<3;++k) {
        const auto [it,fresh]=seen.try_emplace(c[k],uint32_t(p.at.size()));
        if (fresh) {
          const auto q=base.corner[c[k]];
          p.at.push_back(place(q));
          p.normal.push_back(body.normal[q]);
          p.uv.push_back(base.uv[c[k]]);
          p.bones.push_back(body.bones[q]);
          p.weights.push_back(body.weights[q]);
        }
        p.index.push_back(it->second);
      }
    }
    return p;
  };
  const auto stay=[&](uint32_t q){return body.at[q];};

  bool plain[4]={false,true,true,true};
  for (const auto& worn:look.worn) if (const auto* item=FindWear(worn.item)) {
    if (item->place=="top" || item->place=="outfit") plain[1]=false;
    if (item->place=="trousers" || item->place=="outfit") plain[2]=false;
    if (item->place=="shoes") plain[3]=false;
  }
  auto covered=CoveredPoints(look,base.points);
  covered.resize(base.points,false);
  for (size_t i=0;i<base.points;++i) if (base.region[i] && plain[base.region[i]]) covered[i]=true;

  const auto& picture=SkinOf(base,look);
  // The skin still drawn at the edge of a piece must not come through it: three rings around what is left out.
  auto rim=covered;
  for (int ring=0;ring<3 && !quick;++ring) {
    const auto before=rim;
    for (size_t t=3*size_t(base.skin.first);t<3*size_t(base.skin.first+base.skin.count);t+=3) {
      const uint32_t a=base.corner[base.triangle[t]],b=base.corner[base.triangle[t+1]],c=base.corner[base.triangle[t+2]];
      if (before[a] || before[b] || before[c]) rim[a]=rim[b]=rim[c]=true;
    }
  }
  auto under=body.at;
  if (!quick && !SkinUnder(look,body,rim,under,error)) return false;
  auto skin=piece("Skin",base.skin,[&](uint32_t a,uint32_t b,uint32_t c){return !(covered[a] && covered[b] && covered[c]);},
                  [&](uint32_t q){return under[q];});
  skin.colourPicture="base/skins/"+picture.name+".jpg";
  skin.colour=glm::clamp(ToneColour(Within(SliderOf("tone")->value,look.tone))/picture.colour,0.f,1.f);
  skin.rough=.55f;
  if (!skin.index.empty()) out.push_back(std::move(skin));

  // The smooth cover of the base lies closely around the body: cloth a little outside of it.
  static constexpr const char* names[]={"","Plain top","Plain trousers","Plain shoes"};
  static const glm::vec3 colours[]={{},{.045f,.050f,.060f},{.030f,.032f,.038f},{.012f,.011f,.010f}};
  static constexpr float thick[]={0,.004f,.004f,.007f};
  for (int place=1;place<4;++place) if (plain[place]) {
    auto cloth=piece(names[place],base.tights,[&](uint32_t a,uint32_t b,uint32_t c){
      return std::max({base.region[a],base.region[b],base.region[c]})==place;
    },[&](uint32_t q){auto at=body.at[q]+thick[place]*body.normal[q];at.y=std::max(at.y,0.f);return at;});
    cloth.colour=colours[place];
    cloth.rough=place==3?.5f:.9f;
    if (!cloth.index.empty()) out.push_back(std::move(cloth));
  }

  for (const auto& worn:look.worn) {
    if (!FindWear(worn.item)) continue; // a piece this computer does not have: the plain cloth is there
    WornMesh mesh;
    if (!WearOn(body,worn,mesh,error,quick?nullptr:&look)) return false;
    if (mesh.index.empty()) continue;
    LookPart p;
    p.name=worn.item;
    p.at=std::move(mesh.at);p.normal=std::move(mesh.normal);p.uv=std::move(mesh.uv);
    p.bones=std::move(mesh.bones);p.weights=std::move(mesh.weights);p.index=std::move(mesh.index);
    if (!mesh.colourPicture.empty()) p.colourPicture="wear/"+mesh.colourPicture;
    if (!mesh.normalPicture.empty()) p.normalPicture="wear/"+mesh.normalPicture;
    p.colour=mesh.colour;p.rough=mesh.rough;p.cutOut=mesh.cutOut;p.twoSided=mesh.twoSided;
    out.push_back(std::move(p));
  }
  return true;
}

bool WriteLook(const PersonLook& wanted,const std::string& path,std::string& error)
{
  auto look=wanted;
  Dress(look);
  LookBody body;
  std::vector<LookPart> parts;
  if (!ShapeBody(look,body,error) || !LookParts(look,body,parts,error)) return false;

  std::vector<uint8_t> bin;
  json views=json::array(),accessors=json::array(),images=json::array(),textures=json::array(),materials=json::array(),primitives=json::array();
  const auto view=[&](const void* data,size_t size) {
    while (bin.size()%4) bin.push_back(0);
    views.push_back({{"buffer",0},{"byteOffset",bin.size()},{"byteLength",size}});
    const auto* p=static_cast<const uint8_t*>(data);
    bin.insert(bin.end(),p,p+size);
    return views.size()-1;
  };
  const auto stream=[&](const auto& v,int component,const char* type) {
    accessors.push_back({{"bufferView",view(v.data(),v.size()*sizeof(v[0]))},{"componentType",component},{"count",v.size()},{"type",type}});
    return accessors.size()-1;
  };
  std::map<std::string,size_t> known;
  const auto texture=[&](const std::string& file) {
    if (const auto it=known.find(file);it!=known.end()) return it->second;
    const auto bytes=ReadBinaryFile((Folder()/file).string());
    Require(bytes && bytes->size()>4,"Missing picture assets/people/"+file+".");
    images.push_back({{"bufferView",view(bytes->data(),bytes->size())},{"mimeType",(*bytes)[0]==137?"image/png":"image/jpeg"}});
    textures.push_back({{"source",images.size()-1}});
    return known[file]=textures.size()-1;
  };
  try {
    for (const auto& p:parts) {
      json surface={{"baseColorFactor",{p.colour.r,p.colour.g,p.colour.b,1}},{"metallicFactor",0},{"roughnessFactor",p.rough}};
      if (!p.colourPicture.empty()) surface["baseColorTexture"]={{"index",texture(p.colourPicture)}};
      json material={{"name",p.name},{"pbrMetallicRoughness",surface},{"doubleSided",p.twoSided}};
      if (!p.normalPicture.empty()) material["normalTexture"]={{"index",texture(p.normalPicture)}};
      if (p.cutOut) {material["alphaMode"]="MASK";material["alphaCutoff"]=.5;}
      materials.push_back(material);
      const size_t at=stream(p.at,5126,"VEC3");
      glm::vec3 lo(1e9f),hi(-1e9f);
      for (const auto& v:p.at) {lo=glm::min(lo,v);hi=glm::max(hi,v);}
      accessors[at]["min"]=lo;accessors[at]["max"]=hi;
      json attributes={{"POSITION",at},{"NORMAL",stream(p.normal,5126,"VEC3")},{"TEXCOORD_0",stream(p.uv,5126,"VEC2")},
                       {"JOINTS_0",stream(p.bones,5121,"VEC4")},{"WEIGHTS_0",stream(p.weights,5126,"VEC4")}};
      primitives.push_back({{"attributes",attributes},{"indices",stream(p.index,5125,"SCALAR")},{"material",materials.size()-1}});
    }
    // Our skeleton: node 0 is her mesh, then every bone.
    const auto bones=BodyBones();
    const auto turn=BodyTurns(body.joints);
    json nodes=json::array({{{"name","Body"},{"mesh",0},{"skin",0}}}),joints=json::array();
    std::vector<glm::mat4> world,bind;
    for (size_t i=0;i<bones.size();++i) {
      auto m=glm::mat4_cast(turn[i]);
      m[3]=glm::vec4(body.joints[i],1);
      world.push_back(m);
      bind.push_back(glm::inverse(m));
      const auto local=bones[i].parent<0?m:glm::inverse(world[bones[i].parent])*m;
      const auto q=glm::normalize(glm::quat_cast(glm::mat3(local)));
      json node={{"name",bones[i].name},{"translation",glm::vec3(local[3])},{"rotation",{q.x,q.y,q.z,q.w}}};
      for (size_t k=0;k<bones.size();++k) if (bones[k].parent==int(i)) node["children"].push_back(k+1);
      nodes.push_back(node);
      joints.push_back(i+1);
    }
    for (auto& m:bind) for (int c=0;c<4;++c) m[c].w=c==3?1.f:0.f;
    const size_t inverse=stream(bind,5126,"MAT4");
    json file={{"asset",{{"version","2.0"},{"generator","Carver"}}},{"scene",0},{"scenes",{{{"nodes",{0,1}}}}},{"nodes",nodes},
               {"meshes",{{{"name","Body"},{"primitives",primitives}}}},{"skins",{{{"joints",joints},{"skeleton",1},{"inverseBindMatrices",inverse}}}},
               {"materials",materials},{"accessors",accessors},{"bufferViews",views},{"buffers",{{{"byteLength",0}}}}};
    if (!images.empty()) {file["images"]=images;file["textures"]=textures;}
    while (bin.size()%4) bin.push_back(0);
    file["buffers"][0]["byteLength"]=bin.size();
    auto text=file.dump();
    while (text.size()%4) text+=' ';
    std::vector<uint8_t> out;
    const auto word=[&](uint32_t v){const auto* p=reinterpret_cast<const uint8_t*>(&v);out.insert(out.end(),p,p+4);};
    word(0x46546c67);word(2);word(uint32_t(28+text.size()+bin.size()));
    word(uint32_t(text.size()));word(0x4e4f534a);
    out.insert(out.end(),text.begin(),text.end());
    word(uint32_t(bin.size()));word(0x004e4942);
    out.insert(out.end(),bin.begin(),bin.end());
    if (WriteFileAtomic(path,out.data(),out.size())) return true;
    error="Cannot write "+path+".";
  } catch (const std::exception& e) {error=e.what();}
  return false;
}

// ---- somebody new --------------------------------------------------------------------------------------------------
namespace {
struct Dice {
  std::mt19937 engine;
  explicit Dice(uint32_t seed):engine(seed*2654435761u+0x9e37u) {}
  float Even() { return float(engine()>>8)/float(1u<<24); }          // 0..1, the same on every computer
  float Middle() { return (Even()+Even()+Even()+Even())*.5f-1; }      // -1..1, near 0 more often
};

void DressRandomly(PersonLook& look,Dice& dice)
{
  const std::string hers=look.female>=.5f?"female":"male";
  const auto any=[&](const char* place) {
    std::vector<const WearItem*> fit;
    for (const auto& item:WearItems()) if (item.place==place && (item.suits.empty() || item.suits==hers)) fit.push_back(&item);
    const float at=dice.Even();
    return fit.empty()?std::string():fit[std::min(fit.size()-1,size_t(at*fit.size()))]->id;
  };
  const auto wear=[&](const char* place,glm::vec3 colour=glm::vec3(1)) {
    if (const auto item=any(place);!item.empty()) PutOn(look,item,colour);
  };
  // Hair grows grey with the years. Linear colours.
  static const glm::vec3 dark[]={{.010f,.008f,.007f},{.016f,.010f,.007f},{.030f,.017f,.010f}};
  static const glm::vec3 fair[]={{.030f,.017f,.010f},{.075f,.037f,.018f},{.17f,.085f,.035f},{.42f,.27f,.12f},{.20f,.055f,.018f}};
  const float pick=dice.Even();
  auto hair=look.european>.6f?fair[std::min(4,int(5*pick))]:dark[std::min(2,int(3*pick))];
  const float grey=std::clamp((look.age-42)/35+.35f*dice.Middle(),0.f,1.f);
  if (look.age>40) hair=glm::mix(hair,glm::vec3(.45f,.44f,.42f),grey);
  const float bald=dice.Even();
  if (hers=="female" || bald>(look.age>45?.3f:.07f)) wear("hair",hair);
  wear("brows",hair*.6f);
  // Muted colours, some pieces as they were made.
  const auto cloth=[&] {
    static const glm::vec3 colours[]={{.55f,.53f,.48f},{.05f,.07f,.13f},{.16f,.03f,.03f},{.07f,.10f,.05f},{.04f,.04f,.045f},{.30f,.22f,.13f},{.12f,.20f,.28f},{.40f,.25f,.05f}};
    const float own=dice.Even(),which=dice.Even();
    return own<.4f?glm::vec3(1):colours[std::min(7,int(8*which))];
  };
  if (dice.Even()<.3f) wear("outfit"); // some have nothing that suits, then top and trousers follow
  if (std::none_of(look.worn.begin(),look.worn.end(),[](const WornItem& w){const auto* i=FindWear(w.item);return i && i->place=="outfit";})) {
    wear("top",cloth());
    wear("trousers",cloth());
  }
  wear("shoes");
  if (dice.Even()<.08f) wear("hat");
  Dress(look);
}
} // namespace

PersonLook RandomFace(PersonLook look,uint32_t seed,float strength)
{
  Dice dice(seed^0x5bd1e995u);
  strength=std::clamp(strength,0.f,1.f);
  for (const auto& s:Sliders()) {
    if (s.value.tool!="Face") continue;
    if (s.value.id=="ear_point" || s.value.id=="face_age") continue; // elves and lines are a choice
    const float v=dice.Middle(),chance=dice.Even();
    if (s.value.low<0) LookSet(look,s.value.id,std::round(80*strength*v)/100);
    else LookSet(look,s.value.id,chance<.25f?std::round(70*strength*std::abs(v))/100:0); // at most a few shapes of the head at once
  }
  return look;
}

PersonLook RandomLook(uint32_t seed)
{
  Dice dice(seed);
  PersonLook look;
  look.made=true;
  const bool woman=dice.Even()<.5f;
  look.female=woman?.85f+.15f*dice.Even():.15f*dice.Even();
  look.age=std::round(std::clamp(20+55*dice.Even()*dice.Even()+10*dice.Even(),18.f,85.f));
  look.height=std::round((woman?166.f:178.f)+16*dice.Middle());
  look.weight=std::clamp(.5f+.38f*dice.Middle(),.12f,.9f);
  look.muscle=std::clamp((woman?.45f:.55f)+.35f*dice.Middle(),.1f,.95f);
  look.proportions=std::clamp(.6f+.3f*dice.Middle(),.2f,1.f);
  // Mostly one ancestry, often some of a second one.
  float* shares[]={&look.african,&look.asian,&look.european};
  for (auto* s:shares) *s=0;
  const int first=std::min(2,int(3*dice.Even())),second=(first+1+int(2*dice.Even())%2)%3;
  const float other=dice.Even()<.45f?.1f+.4f*dice.Even():0;
  *shares[first]=1-other;
  *shares[second]+=other;
  look.tone=std::round(std::clamp(76*look.african+30*look.asian+14*look.european+16*dice.Middle(),0.f,100.f));
  static const glm::vec3 brown[]={{.10f,.05f,.025f},{.16f,.08f,.035f},{.06f,.03f,.017f}},light[]={{.12f,.22f,.33f},{.14f,.20f,.11f},{.22f,.24f,.25f}};
  look.eyes=look.european>.6f && dice.Even()<.55f?light[std::min(2,int(3*dice.Even()))]:brown[std::min(2,int(3*dice.Even()))];
  for (const auto& s:Sliders()) if (s.value.tool=="Body" && !s.moves.empty())
    LookSet(look,s.value.id,std::round(45*dice.Middle())/100);
  LookSet(look,"bust",std::round(60*dice.Middle())/100);
  look=RandomFace(look,seed,.55f);
  DressRandomly(look,dice);
  return look;
}
} // namespace cave
