#pragma once
// A person made of values inside Carver, the block "look" of a person file. The body, its shape changes and its skin come
// from assets/people/base, hair and clothes from assets/people/wear. Both folders are made once by tools/people from
// MakeHuman's core data (CC0). Everybody is an adult and always dressed.
#include <engine/reflect/Reflect.h>

#include <glm/glm.hpp>
#include <glm/gtc/type_precision.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace cave {
struct WornItem {
  std::string item;          // a WearItem of PersonWear.h
  glm::vec3 colour{1};       // white leaves the picture as it is, folds and seams stay with every colour
  float rough=-1;            // 0..1, below 0 as the item has it
};
BOOST_DESCRIBE_STRUCT(WornItem,(),(item,colour,rough))

struct PersonLook {
  bool made=false;           // true: her body comes from these values, PersonFile::body is empty
  float female=.5f;          // 0 male, 1 female
  float age=30;              // years, from 18
  float height=172;          // centimetres of the finished body
  float weight=.5f;          // these three: 0..1, .5 is average
  float muscle=.5f;
  float proportions=.5f;
  float african=.34f,asian=.33f,european=.33f;   // shares
  std::map<std::string,float> shape;             // LookValue::id -> -1..1, only what is not 0
  float tone=40;             // skin, 0 very light to 100 very dark
  std::string skin;          // a picture of assets/people/base/skins, empty: chosen by sex, age and tone
  glm::vec3 eyes{.25f,.16f,.09f};
  std::vector<WornItem> worn;   // hair, brows, lashes, clothes, shoes, hat. One per place, see PutOn
};
BOOST_DESCRIBE_STRUCT(PersonLook,(),(made,female,age,height,weight,muscle,proportions,african,asian,european,shape,tone,skin,eyes,worn))

// One slider of the tools Body and Face. "female", "age", "height" ... are the members above, every other id is one of `shape`.
struct LookValue {
  std::string id,label;      // "shoulders", "Shoulders"
  std::string tool,group;    // "Body" or "Face", "Upper body"
  std::string tip,unit;      // what one sees change, "cm"
  float low=-1,high=1,usual=0;
};
// All sliders in the order they are shown, the ones that matter first.
const std::vector<LookValue>& LookValues();
float LookGet(const PersonLook& look,const std::string& id);
void LookSet(PersonLook& look,const std::string& id,float value);
// Names of the ready skin pictures.
const std::vector<std::string>& LookSkins();

// Believable adults, dressed. The same number gives the same person.
PersonLook RandomLook(uint32_t seed);
PersonLook RandomFace(PersonLook look,uint32_t seed,float strength);

// The shaped body before it becomes a model: every point of the base, the hidden ones that carry clothes too. Metres, feet
// on the ground, looks along +Z, her left is +X. Bones count as in BodyBones() of BodyRig.h, at most 4 per point.
struct LookBody {
  std::vector<glm::vec3> at,normal;
  std::vector<glm::u8vec4> bones;
  std::vector<glm::vec4> weights;
  std::vector<glm::vec3> joints;   // where every bone of BodyBones() begins
};
bool ShapeBody(const PersonLook& look,LookBody& out,std::string& error);

// The whole person as a GLB that ImportPerson reads like any other body: skin without the parts that clothes cover, eyes,
// teeth, everything she wears, the skeleton. Under a second. Dresses her first when something is missing.
bool WriteLook(const PersonLook& look,const std::string& path,std::string& error);
} // namespace cave
