#include <game/PersonWear.h>

#include <engine/Paths.h>
#include <engine/scene/BodyRig.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>

namespace cave {
namespace {
using glm::vec2;
using glm::vec3;
using glm::vec4;

// The material of an item, from wear.json. `colour` is the picture as it was painted, `plain` the same without its own
// colour: bright on average `mean`, so that every chosen colour comes out as chosen and folds and seams stay.
struct Cloth {
  std::string colour,plain,normal;
  vec3 tint{1};          // linear, what the item looks like when nobody chose a colour
  float mean=1,rough=.8f;
  bool cutOut=false,twoSided=false;
  bool narrow=false;     // trousers that go into boots
};

struct List {
  std::vector<WearItem> items;
  std::map<std::string,size_t> at;
  std::vector<Cloth> cloth;
};

std::filesystem::path Folder() { return ProjectRoot()/"assets"/"people"/"wear"; }

const List& All()
{
  static const List all=[] {
    List out;
    std::ifstream in(Folder()/"wear.json");
    const auto file=nlohmann::json::parse(in,nullptr,false);
    if (!file.is_object() || !file.contains("items")) return out;
    for (const auto& line:file["items"]) {
      WearItem item;
      item.id=line.value("id","");
      item.name=line.value("name",item.id);
      item.place=line.value("place","");
      item.picture=line.value("picture","");
      item.suits=line.value("suits","");
      Cloth cloth;
      const auto picture=[&](const char* key) {
        const std::string name=line.value(key,"");
        return name.empty() || name.find('/')!=std::string::npos?name:item.id+"/"+name;
      };
      cloth.colour=picture("colour");
      cloth.plain=picture("plain");
      cloth.normal=picture("normal");
      if (line.contains("tint")) for (int k=0;k<3;++k) cloth.tint[k]=line["tint"].at(k).get<float>();
      cloth.mean=std::max(.05f,line.value("bright",1.f));
      cloth.rough=line.value("rough",.8f);
      cloth.cutOut=line.value("cutOut",false);
      cloth.twoSided=line.value("twoSided",false);
      cloth.narrow=line.value("narrow",false);
      out.at[item.id]=out.items.size();
      out.items.push_back(std::move(item));
      out.cloth.push_back(std::move(cloth));
    }
    return out;
  }();
  return all;
}

// wear.bin, described at the top of tools/people/wear.py.
struct Piece {
  struct Scale { uint32_t a,b; float size; };
  std::array<Scale,3> scale{};
  bool along=false;
  std::vector<glm::u16vec3> refs;
  std::vector<vec3> shares,offset;
  std::vector<uint16_t> corner;
  std::vector<vec2> uv;
  std::vector<uint16_t> index,covered;
  uint32_t reach=0;   // the highest point of the base it hangs on, plus one
};

bool Read(const std::string& id,Piece& out,std::string& error)
{
  std::ifstream in(Folder()/id/"wear.bin",std::ios::binary);
  const std::vector<char> bytes{std::istreambuf_iterator<char>(in),{}};
  size_t at=0;
  const auto take=[&](auto& to) {
    const size_t size=to.size()*sizeof(to[0]);
    if (at+size>bytes.size()) return false;
    if (size) std::memcpy(to.data(),bytes.data()+at,size);
    at+=size;
    return true;
  };
  std::array<uint32_t,6> head{};
  error="The file assets/people/wear/"+id+"/wear.bin is missing or broken. tools/people/wear.py makes it again.";
  if (!take(head) || head[0]!=0x31525743 || size_t(head[1])*30+size_t(head[2])*10+size_t(head[3])*6>bytes.size()) return false;
  out.refs.resize(head[1]); out.shares.resize(head[1]); out.offset.resize(head[1]);
  out.corner.resize(head[2]); out.uv.resize(head[2]);
  out.index.resize(size_t(head[3])*3); out.covered.resize(head[4]);
  out.along=head[5]&1;
  if (!take(out.scale) || !take(out.refs) || !take(out.shares) || !take(out.offset) || !take(out.corner) || !take(out.uv) ||
      !take(out.index) || !take(out.covered)) return false;
  for (const auto& r:out.refs) out.reach=std::max({out.reach,r.x+1u,r.y+1u,r.z+1u});
  for (const auto& s:out.scale) out.reach=std::max({out.reach,s.a+1,s.b+1});
  for (const auto c:out.corner) if (c>=head[1]) return false;
  for (const auto i:out.index) if (i>=head[2]) return false;
  if (out.along) for (const auto& o:out.offset) if (!(o.y>=0 && o.y<float(head[1]))) return false;
  error.clear();
  return true;
}

std::shared_ptr<const Piece> PieceOf(const std::string& id,std::string& error)
{
  static std::mutex lock;
  static std::map<std::string,std::shared_ptr<const Piece>> read;
  const std::lock_guard hold(lock);
  auto& kept=read[id];
  if (!kept) {
    auto piece=std::make_shared<Piece>();
    if (!Read(id,*piece,error)) return nullptr;
    kept=std::move(piece);
  }
  return kept;
}

std::vector<vec3> Normals(const Piece& piece,const std::vector<vec3>& at)
{
  std::vector<vec3> out(at.size(),vec3(0));
  for (size_t t=0;t+2<piece.index.size();t+=3) {
    const uint32_t a=piece.corner[piece.index[t]],b=piece.corner[piece.index[t+1]],c=piece.corner[piece.index[t+2]];
    const vec3 flat=glm::cross(at[b]-at[a],at[c]-at[a]);
    out[a]+=flat; out[b]+=flat; out[c]+=flat;
  }
  for (auto& n:out) {
    const float length=glm::length(n);
    n=length>1e-12f?n/length:vec3(0,1,0);
  }
  return out;
}

// Where a ray meets the surface, or `most`. `a`, `ab`, `ac` are a corner of a triangle and its two sides.
float Meets(vec3 from,vec3 way,vec3 a,vec3 ab,vec3 ac,float most)
{
  const vec3 h=glm::cross(way,ac);
  const float d=glm::dot(ab,h);
  if (std::abs(d)<1e-12f) return most;
  const vec3 s=from-a;
  const float u=glm::dot(s,h)/d;
  if (u<-.001f || u>1.001f) return most;
  const vec3 q=glm::cross(s,ab);
  const float v=glm::dot(way,q)/d;
  if (v<-.001f || u+v>1.001f) return most;
  const float t=glm::dot(ac,q)/d;
  return t>=0 && t<most?t:most;
}

// Draws points in that come through the piece above them. `out` points away from the body, `deep` says how far under the
// point the search begins.
void DrawIn(std::vector<vec3>& at,const std::vector<vec3>& out,const std::vector<float>& deep,const WornMesh& over,float gap=.004f)
{
  if (at.empty()) return;
  struct Face { vec3 a,ab,ac,middle; float reach; };
  std::vector<Face> faces;
  faces.reserve(over.index.size()/3);
  const float reach=*std::max_element(deep.begin(),deep.end())+gap;
  vec3 near{1e9f},far{-1e9f},low{1e9f},high{-1e9f};
  for (const auto& p:at) {near=glm::min(near,p);far=glm::max(far,p);}
  for (size_t t=0;t+2<over.index.size();t+=3) {
    const vec3 a=over.at[over.index[t]],b=over.at[over.index[t+1]],c=over.at[over.index[t+2]],middle=(a+b+c)/3.f;
    if (glm::any(glm::lessThan(glm::max(a,glm::max(b,c)),near-reach)) || glm::any(glm::greaterThan(glm::min(a,glm::min(b,c)),far+reach))) continue;
    faces.push_back({a,b-a,c-a,middle,std::max({glm::distance(a,middle),glm::distance(b,middle),glm::distance(c,middle)})});
    low=glm::min(low,glm::min(a,glm::min(b,c)));
    high=glm::max(high,glm::max(a,glm::max(b,c)));
  }
  if (faces.empty()) return;
  for (size_t i=0;i<at.size();++i) {
    const float most=deep[i]+gap;
    if (glm::any(glm::lessThan(at[i],low-vec3(most))) || glm::any(glm::greaterThan(at[i],high+vec3(most)))) continue;
    const vec3 from=at[i]-out[i]*deep[i],half=from+out[i]*(most*.5f);
    float hit=most;
    for (const auto& f:faces) {
      const float around=f.reach+most*.5f;
      const vec3 to=f.middle-half;
      if (glm::dot(to,to)<=around*around) hit=Meets(from,out[i],f.a,f.ab,f.ac,hit);
    }
    if (hit<most) at[i]=from+out[i]*std::max(hit-gap,0.f);
  }
}

// Does the piece `over` lie over the piece `under`, where both are worn?
bool LiesOver(const WearItem& over,const WearItem& under)
{
  const auto& o=over.place;
  const auto& u=under.place;
  if (u=="hair") return o=="hat";
  if (u=="gloves") return o=="top" || o=="outfit";
  const auto narrow=[](const WearItem& item) {return All().cloth[All().at.at(item.id)].narrow;};
  if (u=="trousers") return o=="top" || (over.id=="boots" && narrow(under));
  if (u=="shoes") return (o=="trousers" || o=="outfit") && !(under.id=="boots" && narrow(over));
  return false;
}

const WornItem* In(const PersonLook& look,const char* place)
{
  for (const auto& worn:look.worn) if (const auto* item=FindWear(worn.item); item && item->place==place) return &worn;
  return nullptr;
}
} // namespace

const std::vector<WearItem>& WearItems() { return All().items; }

const WearItem* FindWear(const std::string& id)
{
  const auto found=All().at.find(id);
  return found==All().at.end()?nullptr:&All().items[found->second];
}

void PutOn(PersonLook& look,const std::string& item,vec3 colour)
{
  const auto* put=FindWear(item);
  if (!put) return;
  const auto same=[](const std::string& a,const std::string& b) {
    return a==b || (a=="outfit" && (b=="top" || b=="trousers")) || (b=="outfit" && (a=="top" || a=="trousers"));
  };
  std::erase_if(look.worn,[&](const WornItem& worn) {
    const auto* old=FindWear(worn.item);
    return !old || same(old->place,put->place);
  });
  look.worn.push_back({item,colour,-1});
}

void TakeOff(PersonLook& look,const std::string& item)
{
  std::erase_if(look.worn,[&](const WornItem& worn) {return worn.item==item;});
}

void Dress(PersonLook& look)
{
  const auto need=[&](const char* place,const char* usual,vec3 colour=vec3(1)) {
    if (!In(look,place)) PutOn(look,usual,colour);
  };
  if (!In(look,"outfit")) {
    need("top","tshirt");
    need("trousers","trousers");
  }
  need("shoes","shoes_black");
  need("eyes","eyes");
  need("teeth","teeth");
  need("tongue","tongue");
  need("lashes","lashes");
  // Brows go with the hair, a little darker.
  const auto* hair=In(look,"hair");
  need("brows","brows_soft",hair && hair->colour!=vec3(1)?hair->colour*.6f:vec3(1));
  // The iris is a piece of its own, because only it takes the colour of the eyes.
  PutOn(look,"iris",look.eyes);
}

bool WearOn(const LookBody& body,const WornItem& worn,WornMesh& out,std::string& error,const PersonLook* with)
{
  out={};
  const auto* item=FindWear(worn.item);
  if (!item) {
    error="There is nothing called "+worn.item+" to wear.";
    return false;
  }
  const auto piece=PieceOf(worn.item,error);
  if (!piece) return false;
  if (body.at.size()<piece->reach || body.bones.size()!=body.at.size() || body.weights.size()!=body.at.size()) {
    error=item->name+" does not fit on this body: it has only "+std::to_string(body.at.size())+" points.";
    return false;
  }

  const size_t points=piece->refs.size();
  std::vector<vec3> at(points);
  for (size_t i=0;i<points;++i) {
    const auto& r=piece->refs[i];
    const auto& s=piece->shares[i];
    at[i]=body.at[r.x]*s.x+body.at[r.y]*s.y+body.at[r.z]*s.z;
  }
  if (piece->along) {
    const auto flat=Normals(*piece,at);
    for (size_t i=0;i<points;++i) at[i]+=flat[size_t(piece->offset[i].y)]*piece->offset[i].x;
  } else {
    vec3 grow{1};
    for (int k=0;k<3;++k) if (const auto& s=piece->scale[k]; s.size>0) grow[k]=std::abs(body.at[s.a][k]-body.at[s.b][k])/s.size;
    for (size_t i=0;i<points;++i) at[i]+=piece->offset[i]*grow;
  }
  auto normal=Normals(*piece,at);
  if (with) for (const auto& other:with->worn) {
    const auto* above=FindWear(other.item);
    if (!above || !LiesOver(*above,*item)) continue;
    WornMesh over;
    if (!WearOn(body,other,over,error)) return false;
    auto way=normal;
    std::vector<float> deep(points,worn.item=="boots"?.05f:.03f);
    if (item->place=="hair") {
      const vec3 middle=body.joints.at(size_t(BodyBoneOf("head")))+vec3(0,.10f,0);
      for (size_t i=0;i<points;++i) {
        const float far=glm::distance(at[i],middle);
        way[i]=far>1e-4f?(at[i]-middle)/far:vec3(0,1,0);
        deep[i]=far*.7f;
      }
    }
    // A shoe keeps its shape, only the sock or the shaft goes under the trousers.
    if (item->place=="shoes") {
      const float ankle=body.joints.at(size_t(BodyBoneOf("foot_l"))).y;
      for (size_t i=0;i<points;++i) if (at[i].y<ankle+.03f) deep[i]=0;
    }
    DrawIn(at,way,deep,over);
    normal=Normals(*piece,at);
  }

  std::vector<glm::u8vec4> bones(points);
  std::vector<vec4> weights(points);
  for (size_t i=0;i<points;++i) {
    std::array<std::pair<float,uint8_t>,12> sum{};
    size_t used=0;
    for (int k=0;k<3;++k) for (int j=0;j<4;++j) {
      const float share=std::max(0.f,piece->shares[i][k])*body.weights[piece->refs[i][k]][j];
      if (share<=0) continue;
      const uint8_t bone=body.bones[piece->refs[i][k]][j];
      size_t n=0;
      while (n<used && sum[n].second!=bone) ++n;
      if (n==used) sum[used++]={0.f,bone};
      sum[n].first+=share;
    }
    std::sort(sum.begin(),sum.begin()+used,[](const auto& a,const auto& b) {return a.first>b.first;});
    float whole=0;
    for (size_t n=0;n<std::min<size_t>(used,4);++n) whole+=sum[n].first;
    if (whole<=0) {sum[0]={1.f,body.bones[piece->refs[i].x].x};used=1;whole=1;}
    for (int n=0;n<4;++n) {
      const bool there=size_t(n)<used;
      bones[i][n]=there?sum[n].second:0;
      weights[i][n]=there?sum[n].first/whole:0;
    }
  }

  const size_t corners=piece->corner.size();
  out.at.resize(corners); out.normal.resize(corners); out.bones.resize(corners); out.weights.resize(corners);
  for (size_t c=0;c<corners;++c) {
    const auto p=piece->corner[c];
    out.at[c]=at[p]; out.normal[c]=normal[p]; out.bones[c]=bones[p]; out.weights[c]=weights[p];
  }
  out.uv=piece->uv;
  out.index.assign(piece->index.begin(),piece->index.end());

  const auto& cloth=All().cloth[All().at.at(worn.item)];
  const bool own=worn.colour==vec3(1);
  out.normalPicture=cloth.normal;
  if (own && !cloth.colour.empty()) out.colourPicture=cloth.colour;
  else {
    out.colourPicture=cloth.plain.empty()?cloth.colour:cloth.plain;
    out.colour=glm::min((own?cloth.tint:worn.colour)/cloth.mean,vec3(1));
  }
  out.rough=worn.rough>=0?std::min(worn.rough,1.f):cloth.rough;
  out.cutOut=cloth.cutOut;
  out.twoSided=cloth.twoSided;
  return true;
}

bool SkinUnder(const PersonLook& look,const LookBody& body,const std::vector<bool>& marked,std::vector<vec3>& at,std::string& error)
{
  std::vector<size_t> which;
  for (size_t i=0;i<std::min({marked.size(),at.size(),body.normal.size()});++i) if (marked[i]) which.push_back(i);
  std::vector<vec3> place,way;
  for (const auto i:which) {place.push_back(at[i]);way.push_back(body.normal[i]);}
  const std::vector<float> deep(which.size(),.03f);
  for (const auto& worn:look.worn) {
    const auto* item=FindWear(worn.item);
    if (!item || (item->place!="top" && item->place!="trousers" && item->place!="outfit" && item->place!="shoes" && item->place!="gloves")) continue;
    WornMesh over;
    if (!WearOn(body,worn,over,error,&look)) return false;
    DrawIn(place,way,deep,over,.007f);
  }
  for (size_t n=0;n<which.size();++n) at[which[n]]=place[n];
  return true;
}

std::vector<bool> CoveredPoints(const PersonLook& look,size_t points)
{
  std::vector<bool> out(points,false);
  std::string error;
  for (const auto& worn:look.worn) if (FindWear(worn.item)) if (const auto piece=PieceOf(worn.item,error))
    for (const auto p:piece->covered) if (p<points) out[p]=true;
  return out;
}
} // namespace cave
