#pragma once
// Small pictures of people for lists: head and shoulders, drawn once on the CPU from the mesh as it is now.
#include <imgui.h>

#include <map>
#include <set>
#include <string>
#include <vector>

namespace cave {

struct ContentAsset;
// Head and shoulders with `shown` metres from top to bottom, 0: the whole body as it stands in its file, below 0: the whole body standing at ease. RGBA, sRGB.
std::vector<unsigned char> DrawPerson(const ContentAsset& content,int wide,int high,float shown);

class PersonPictures {
public:
  // Null until she was imported for the first time. At most one new picture a frame.
  ImTextureData* Of(const std::string& file);
  void Changed(const std::string& file) { stale_.insert(file); }

private:
  std::map<std::string, ImTextureData*> pictures_;  // belong to Dear ImGui until the end of the session
  std::map<std::string, int> missing_;              // the frame she was looked for in vain
  std::set<std::string> stale_;
  int drawnIn_ = -1;
};

}  // namespace cave
