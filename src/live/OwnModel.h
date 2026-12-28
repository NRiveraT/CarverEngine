#pragma once
// A model from another program that becomes a person: dropped on the window People or chosen as a file. GLB is read as it
// is. FBX, .blend, OBJ, DAE and glTF with loose files go through Blender in the background, when it is on this computer.
#include <engine/scene/BodyRig.h>

#include <imgui.h>

#include <atomic>
#include <filesystem>
#include <future>
#include <memory>
#include <string>
#include <vector>

namespace cave {
class App;
class PeopleEditor;

// The newest Blender on this computer, or empty.
std::filesystem::path FindBlender();
// Runs tools/characters/<script> inside Blender without a window. It worked when a line begins with `proof`.
// False with a sentence in `error`.
bool RunBlender(const std::string& script,const std::vector<std::string>& arguments,const std::string& proof,std::string& error,std::atomic<bool>* cancel=nullptr);

class OwnModel {
public:
  ~OwnModel();
  static bool Knows(const std::string& path);
  // Looks at the file in the background and then asks whether it is a person.
  void Take(const std::string& path);
  void Choose();  // the file dialog
  // The question. Call it every frame while the window People is open.
  void Update(App& app,PeopleEditor& people);
  bool Busy() const { return job_.valid(); }
  bool Asking() const { return asking_; }

private:
  struct Seen {
    std::filesystem::path glb;
    BodyReport report;
    std::string error;
    std::vector<unsigned char> picture;
  };
  void Paint(const std::vector<unsigned char>& pixels);
  void Accept(App& app,PeopleEditor& people);

  std::future<Seen> job_;
  std::shared_ptr<std::atomic<bool>> stop_;
  Seen seen_;
  std::string name_,source_;
  bool asking_=false,opened_=false,blender_=false;
  ImTextureData* picture_=nullptr;
};
} // namespace cave
