#pragma once
// Hair, brows, lashes, eyes, teeth, clothes and shoes for a person made of values. Each item is a folder of
// assets/people/wear with a mesh whose points hang on three points of the base body each, so that it follows every change of
// the body and bends with the same bones.
#include <game/PersonLook.h>

namespace cave {
struct WearItem {
  std::string id,name;       // folder, "Jeans"
  // hair, brows, lashes, eyes, teeth, tongue, hat, top, trousers, outfit, shoes, gloves
  std::string place;
  std::string picture;       // a small picture for the list, below assets/people/wear
  std::string suits;         // "female", "male" or empty for both
};
const std::vector<WearItem>& WearItems();
const WearItem* FindWear(const std::string& id);

// Wears it and takes off what is in its place. An outfit takes off top and trousers, a top an outfit.
void PutOn(PersonLook& look,const std::string& item,glm::vec3 colour=glm::vec3(1));
void TakeOff(PersonLook& look,const std::string& item);
// Nobody is undressed: a missing top, trousers or shoes become the plain ones. Adds brows, lashes, eyes and teeth too.
void Dress(PersonLook& look);

// One piece on this body, ready to become a part of the model.
struct WornMesh {
  std::vector<glm::vec3> at,normal;
  std::vector<glm::vec2> uv;
  std::vector<glm::u8vec4> bones;
  std::vector<glm::vec4> weights;
  std::vector<uint32_t> index;
  std::string colourPicture,normalPicture;   // files below assets/people/wear
  glm::vec3 colour{1};
  float rough=.8f;
  bool cutOut=false,twoSided=false;          // hair and lashes
};
// `with` is everything she wears: what lies under another piece is drawn in, hair under a hat, trousers under a shirt.
bool WearOn(const LookBody& body,const WornItem& worn,WornMesh& out,std::string& error,const PersonLook* with=nullptr);
// Which points of the base are covered by what she wears: triangles whose three points are covered are left out.
std::vector<bool> CoveredPoints(const PersonLook& look,size_t points);
// Draws the marked points of the skin in where they come through her clothes, for the edge that is still drawn under them.
bool SkinUnder(const PersonLook& look,const LookBody& body,const std::vector<bool>& marked,std::vector<glm::vec3>& at,std::string& error);
} // namespace cave
