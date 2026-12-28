// People made of values: assets/people/base, ShapeBody and WriteLook.
#include <doctest/doctest.h>

#include <engine/Paths.h>
#include <engine/scene/BodyRig.h>
#include <engine/scene/Content.h>
#include <game/LookParts.h>
#include <game/Person.h>
#include <game/PersonWear.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>

using namespace cave;

namespace {
bool Sound(const LookBody& b)
{
  for (const auto& p:b.at) if (!(glm::dot(p,p)<25)) return false;       // false for broken numbers too
  for (const auto& p:b.joints) if (!(glm::dot(p,p)<25)) return false;
  for (const auto& n:b.normal) if (!(std::abs(glm::length(n)-1)<.01f)) return false;
  return true;
}
// Height of the skin alone.
glm::vec2 Tall(const PersonLook& look,const LookBody& body)
{
  std::vector<LookPart> parts;
  std::string error;
  REQUIRE(LookParts(look,body,parts,error));
  glm::vec2 r(1e9f,-1e9f);
  for (const auto& p:parts) if (p.name=="Skin") for (const auto& v:p.at) r.y=std::max(r.y,v.y);
  for (const auto& v:body.at) r.x=std::min(r.x,v.y);
  return r;
}
} // namespace

TEST_CASE("the same values give the same body, with the height that was asked for")
{
  PersonLook look;
  look.made=true;
  std::string error;
  for (const float height:{145.f,163.f,172.f,193.f,210.f}) for (const float female:{0.f,.5f,1.f}) {
    look.height=height;
    look.female=female;
    LookBody a,b;
    REQUIRE_MESSAGE(ShapeBody(look,a,error),error);
    REQUIRE(ShapeBody(look,b,error));
    CHECK(a.at==b.at);
    CHECK(Sound(a));
    CHECK(Tall(look,a).y==doctest::Approx(height/100).epsilon(.002));
    REQUIRE(a.joints.size()==BodyBones().size());
    const auto at=[&](const char* bone){return a.joints[BodyBoneOf(bone)];};
    CHECK(at("hand_l").x>.2f);                       // her left is +X
    CHECK(at("ball_l").z>at("foot_l").z+.03f);       // looks along +Z
    CHECK(at("head").y>at("pelvis").y);
    CHECK(at("foot_l").y>0);
  }
}

TEST_CASE("weights of a body made of values")
{
  LookBody body;
  std::string error;
  REQUIRE(ShapeBody({},body,error));
  REQUIRE(body.weights.size()==body.at.size());
  bool whole=true,known=true;
  for (size_t i=0;i<body.at.size();++i) {
    const auto& w=body.weights[i];
    whole=whole && std::abs(w.x+w.y+w.z+w.w-1)<1e-4f && glm::all(glm::greaterThanEqual(w,glm::vec4(0)));
    for (int k=0;k<4;++k) known=known && body.bones[i][k]<BodyBones().size();
  }
  CHECK(whole);
  CHECK(known);
}

TEST_CASE("every slider works at both ends")
{
  std::string error;
  PersonLook usual;
  LookBody plain;
  REQUIRE(ShapeBody(usual,plain,error));
  int body=0,face=0;
  for (const auto& v:LookValues()) {
    CAPTURE(v.id);
    CHECK_FALSE(v.label.empty());
    CHECK_FALSE(v.tip.empty());
    CHECK((v.tool=="Body" || v.tool=="Face"));
    ++(v.tool=="Body"?body:face);
    CHECK(LookGet(usual,v.id)==doctest::Approx(v.usual));
    for (const float end:{v.low,v.high}) {
      auto look=usual;
      if (v.id.starts_with("bust")) look.female=1;
      LookBody from;
      REQUIRE(ShapeBody(look,from,error));
      LookSet(look,v.id,end);
      LookBody b;
      REQUIRE_MESSAGE(ShapeBody(look,b,error),error);
      CHECK(Sound(b));
      if (end!=v.usual && v.id!="tone") CHECK(b.at!=from.at);
    }
  }
  CHECK(body>=25);
  CHECK(face>=45);
}

TEST_CASE("nobody made of values is a child")
{
  PersonLook young,eighteen;
  young.age=3;
  eighteen.age=18;
  LookBody a,b;
  std::string error;
  REQUIRE(ShapeBody(young,a,error));
  REQUIRE(ShapeBody(eighteen,b,error));
  CHECK(a.at==b.at);
  LookSet(young,"age",5);
  CHECK(young.age==18);
  LookSet(young,"height",90);
  CHECK(young.height==145);
  for (uint32_t seed=1;seed<200;++seed) {
    const auto look=RandomLook(seed);
    CHECK(look.age>=18);
    CHECK(look.height>=145);
    CHECK(look.made);
    CHECK(json(look)==json(RandomLook(seed)));
  }
}

TEST_CASE("everybody made of values is dressed")
{
  for (uint32_t seed=1;seed<6;++seed) {
    auto look=RandomLook(seed);
    if (seed==1) look.worn.clear();
    LookBody body;
    std::string error;
    std::vector<LookPart> parts;
    REQUIRE(ShapeBody(look,body,error));
    REQUIRE_MESSAGE(LookParts(look,body,parts,error),error);
    // Skin is only seen at head, neck, arms, hands, legs and feet. The hips are always covered.
    const auto hips=body.joints[BodyBoneOf("pelvis")];
    int bare=0;
    for (const auto& p:parts) if (p.name=="Skin") for (const auto i:p.index)
      if (glm::distance(p.at[i],hips)<.12f) ++bare;
    if (look.worn.empty()) CHECK(bare==0);
    CHECK(parts.size()>=3);
  }
}

TEST_CASE("a person made of values becomes a model with our skeleton")
{
  const auto path=std::filesystem::temp_directory_path()/"carver_look_test.glb";
  std::string error;
  const auto look=RandomLook(7);
  LookBody body;
  const auto now=[]{return std::chrono::steady_clock::now();};
  const auto ms=[](auto d){return std::chrono::duration<double,std::milli>(d).count();};
  REQUIRE(ShapeBody(look,body,error));
  auto t=now();
  for (int i=0;i<10;++i) ShapeBody(look,body,error);
  const double shape=ms(now()-t)/10;
  std::vector<LookPart> parts;
  t=now();
  for (int i=0;i<10;++i) LookParts(look,body,parts,error);
  const double put=ms(now()-t)/10;
  auto whole=parts;
  t=now();
  for (int i=0;i<10;++i) LookParts(look,body,parts,error,true);
  const double quick=ms(now()-t)/10;
  // The quick way has to have the same points, or a slider cannot move the model on screen.
  REQUIRE(whole.size()==parts.size());
  for (size_t i=0;i<whole.size();++i) {
    CHECK(whole[i].at.size()==parts[i].at.size());
    CHECK(whole[i].index==parts[i].index);
  }
  t=now();
  REQUIRE_MESSAGE(WriteLook(look,path.string(),error),error);
  std::printf("[person look] ShapeBody %.1f ms, LookParts %.1f ms, quick %.1f ms, WriteLook %.1f ms\n",shape,put,quick,ms(now()-t));
  ImportProgress progress;
  const auto model=ConvertContent(path,"Look",1,"4242",false,progress,-1,true);
  CHECK_MESSAGE(model.error.empty(),model.error);
  const auto* mesh=model.asset.model.Geometry();
  REQUIRE(mesh);
  REQUIRE(mesh->skin);
  const auto bones=BodyBones();
  REQUIRE(mesh->skin->nodes.size()==bones.size());
  for (size_t i=0;i<bones.size();++i) {
    CHECK(mesh->skin->nodes[i].name==bones[i].name);
    CHECK(mesh->skin->nodes[i].parent==bones[i].parent);
  }
  std::error_code ec;
  std::filesystem::remove(path,ec);
}

TEST_CASE("a person file keeps the look")
{
  PersonFile person;
  person.name="Look test";
  person.look=RandomLook(11);
  const auto back=json::parse(json(person).dump()).get<PersonFile>();
  CHECK(json(back.look)==json(person.look));
  LookBody a,b;
  std::string error;
  REQUIRE(ShapeBody(person.look,a,error));
  REQUIRE(ShapeBody(back.look,b,error));
  CHECK(a.at==b.at);
}
