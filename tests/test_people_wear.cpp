// Hair and clothes of people made of values: every item loads, fits every body and moves with it, nobody is undressed.
#include <doctest/doctest.h>

#include <engine/Paths.h>
#include <engine/scene/BodyRig.h>
#include <game/PersonWear.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>

using namespace cave;

namespace {
PersonLook Somebody(float female,float height,float weight,float muscle,float age)
{
  PersonLook look;
  look.made=true;
  look.female=female; look.height=height; look.weight=weight; look.muscle=muscle; look.age=age;
  return look;
}

bool Wears(const PersonLook& look,const std::string& place)
{
  return std::any_of(look.worn.begin(),look.worn.end(),[&](const WornItem& worn) {
    const auto* item=FindWear(worn.item);
    return item && item->place==place;
  });
}
}

TEST_CASE("wear: the list names every item once and its files are there")
{
  const std::set<std::string> places{"hair","brows","lashes","eyes","iris","teeth","tongue","hat","top","trousers","outfit","shoes","gloves"};
  std::set<std::string> seen,found;
  for (const auto& item:WearItems()) {
    CAPTURE(item.id);
    CHECK(seen.insert(item.id).second);
    CHECK(places.contains(item.place));
    CHECK(!item.name.empty());
    CHECK((item.suits.empty() || item.suits=="female" || item.suits=="male"));
    if (!item.picture.empty()) CHECK(std::filesystem::exists(ProjectRoot()/"assets/people/wear"/item.picture));
    found.insert(item.place);
  }
  for (const char* place:{"hair","brows","lashes","eyes","iris","teeth","tongue","top","trousers","shoes"}) CHECK_MESSAGE(found.contains(place),place);
}

TEST_CASE("wear: one piece for each place, and an outfit takes the place of top and trousers")
{
  PersonLook look;
  PutOn(look,"tshirt");
  PutOn(look,"striped_shirt",{.2f,.3f,.4f});
  REQUIRE(look.worn.size()==1);
  CHECK(look.worn[0].item=="striped_shirt");
  CHECK(look.worn[0].colour==glm::vec3(.2f,.3f,.4f));
  PutOn(look,"blue_jeans");
  PutOn(look,"shoes_black");
  CHECK(look.worn.size()==3);
  PutOn(look,"dungarees");
  CHECK(look.worn.size()==2);
  CHECK_FALSE(Wears(look,"top"));
  CHECK_FALSE(Wears(look,"trousers"));
  PutOn(look,"tshirt");
  CHECK_FALSE(Wears(look,"outfit"));
  CHECK(look.worn.size()==2);
  PutOn(look,"there is no such thing");
  CHECK(look.worn.size()==2);
  TakeOff(look,"tshirt");
  CHECK(look.worn.size()==1);
}

TEST_CASE("wear: whoever is dressed has a top, trousers and shoes")
{
  for (const char* start:{"","tshirt","trousers","dungarees","shoes_black","hair_messy"}) {
    CAPTURE(start);
    PersonLook look;
    if (*start) PutOn(look,start);
    look.worn.push_back({"something from another computer",{1,1,1},-1});
    Dress(look);
    CHECK((Wears(look,"outfit") || (Wears(look,"top") && Wears(look,"trousers"))));
    for (const char* place:{"shoes","eyes","iris","teeth","tongue","brows","lashes"}) CHECK_MESSAGE(Wears(look,place),place);
    const auto once=look.worn.size();
    Dress(look);
    CHECK(look.worn.size()==once);
  }
}

TEST_CASE("wear: every item fits a small thin and a tall heavy person")
{
  for (const auto& look:{Somebody(1,150,.1f,.3f,25),Somebody(0,200,.95f,.6f,45),Somebody(.5f,172,.5f,.5f,30)}) {
    LookBody body;
    std::string error;
    REQUIRE_MESSAGE(ShapeBody(look,body,error),error);
    float top=0;
    for (size_t i=0;i<13380;++i) top=std::max(top,body.at[i].y);
    for (const auto& item:WearItems()) {
      CAPTURE(item.id);
      CAPTURE(look.height);
      WornMesh mesh;
      REQUIRE_MESSAGE(WearOn(body,{item.id,{1,1,1},-1},mesh,error),error);
      REQUIRE(!mesh.index.empty());
      REQUIRE(mesh.index.size()%3==0);
      REQUIRE(mesh.uv.size()==mesh.at.size());
      REQUIRE(mesh.normal.size()==mesh.at.size());
      CHECK(std::filesystem::exists(ProjectRoot()/"assets/people/wear"/mesh.colourPicture));
      if (!mesh.normalPicture.empty()) CHECK(std::filesystem::exists(ProjectRoot()/"assets/people/wear"/mesh.normalPicture));
      bool sound=true,near=true;
      for (size_t i=0;i<mesh.at.size();++i) {
        const auto& w=mesh.weights[i];
        sound&=std::abs(w.x+w.y+w.z+w.w-1)<1e-4f && std::abs(glm::length(mesh.normal[i])-1)<1e-3f;
        for (int k=0;k<4;++k) sound&=w[k]>=0 && mesh.bones[i][k]<BodyBones().size();
        near&=mesh.at[i].y>-.06f && mesh.at[i].y<top+.12f && std::abs(mesh.at[i].x)<top*.6f && std::abs(mesh.at[i].z)<.6f;
      }
      for (const auto i:mesh.index) sound&=i<mesh.at.size();
      CHECK(sound);
      CHECK(near);

      // Cloth that lies under skin which is still drawn would show holes.
      if (item.place!="top" && item.place!="trousers" && item.place!="outfit" && item.place!="shoes") continue;
      PersonLook one;
      one.worn={{item.id,{1,1,1},-1}};
      const auto covered=CoveredPoints(one,body.at.size());
      CHECK(std::count(covered.begin(),covered.end(),true)>100);
      size_t inside=0;
      for (const auto& p:mesh.at) {
        size_t nearest=0;
        float best=1e9f;
        for (size_t i=0;i<13380;++i) if (!covered[i]) {
          const auto d=body.at[i]-p;
          if (const float far=glm::dot(d,d); far<best) {best=far;nearest=i;}
        }
        inside+=best<.03f*.03f && glm::dot(p-body.at[nearest],body.normal[nearest])<-.004f;
      }
      MESSAGE(item.id << " at " << look.height << " cm: " << inside << " of " << mesh.at.size() << " points under the skin");
      CHECK(inside<mesh.at.size()/12);
    }
  }
}

TEST_CASE("wear: a chosen colour replaces the colour of the picture")
{
  LookBody body;
  std::string error;
  REQUIRE_MESSAGE(ShapeBody(Somebody(.5f,172,.5f,.5f,30),body,error),error);
  WornMesh own,red;
  REQUIRE(WearOn(body,{"blue_jeans",{1,1,1},-1},own,error));
  REQUIRE(WearOn(body,{"blue_jeans",{.3f,.02f,.02f},.4f},red,error));
  CHECK(own.colour==glm::vec3(1));
  CHECK(own.colourPicture!=red.colourPicture);
  CHECK(red.colour.r>red.colour.g*5);
  CHECK(red.rough==doctest::Approx(.4f));
}

TEST_CASE("wear: hair goes under a hat, trousers go under a shirt")
{
  LookBody body;
  std::string error;
  REQUIRE_MESSAGE(ShapeBody(Somebody(1,165,.5f,.5f,30),body,error),error);
  PersonLook look;
  for (const char* item:{"hair_messy","cap","suit_trousers","tshirt","shoes_black"}) PutOn(look,item);
  for (const auto& worn:look.worn) {
    CAPTURE(worn.item);
    WornMesh alone,with;
    REQUIRE(WearOn(body,worn,alone,error));
    REQUIRE_MESSAGE(WearOn(body,worn,with,error,&look),error);
    REQUIRE(alone.at.size()==with.at.size());
    size_t moved=0;
    for (size_t i=0;i<alone.at.size();++i) moved+=alone.at[i]!=with.at[i];
    if (worn.item=="hair_messy") CHECK(moved>100);
    if (worn.item=="cap" || worn.item=="tshirt") CHECK(moved==0);
  }
}
