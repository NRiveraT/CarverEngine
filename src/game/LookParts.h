#pragma once
// The pieces a person made of values is put together from: skin, eyes, clothes. WriteLook writes them into a GLB, the quick
// way for sliders (live/PeopleLook) puts their points straight into the model on screen. Both use the same order.
#include <game/PersonLook.h>

namespace cave {
struct LookPart {
  std::string name;                     // of the material
  std::vector<glm::vec3> at,normal;
  std::vector<glm::vec2> uv;
  std::vector<glm::u8vec4> bones;
  std::vector<glm::vec4> weights;
  std::vector<uint32_t> index;
  std::string colourPicture,normalPicture;   // below assets/people
  glm::vec3 colour{1};
  float rough=.8f;
  bool cutOut=false,twoSided=false;
};
// Skin that nothing covers, eyes, everything she wears. Where she wears nothing a plain dark cloth lies over the skin.
// `look` should be dressed before, see Dress in PersonWear.h. `quick` leaves out what makes clothes lie under each other: the
// same points and triangles in a sixth of the time.
bool LookParts(const PersonLook& look,const LookBody& body,std::vector<LookPart>& out,std::string& error,bool quick=false);
} // namespace cave
