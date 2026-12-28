#pragma once
// The window People: one place for everything about a person. It takes the place of the level until Esc.
//
//   top      everybody with a picture, the name, New person, Copy, Delete, Player of this level, Put into the level
//   left     the tools of a person, each one put in from its own file with PeopleEditor::Add
//   middle   the person on a floor, drawn by the real renderer (Showroom in engine/App.h)
//   right    the values of the active tool
//   below    the play bar, or the time line of the tool
//
// There is no Save button. A tool changes `person` and calls Changed. When the mouse is up, that is one step for Undo,
// it is written to assets/people/<file>.person.json, and the mesh is made again in the background if it has to be.

#include <engine/App.h>
#include <engine/scene/Motion.h>
#include <game/Person.h>
#include <live/History.h>
#include <live/OwnModel.h>
#include <live/PersonPicture.h>

#include <functional>
#include <future>
#include <optional>
#include <string>
#include <vector>

namespace cave {

class LiveEditor;
class PeopleEditor : public ToolLayer {
public:
  // The picture on screen, in ImGui points.
  struct Stage {
    ImVec2 min, max;
    glm::mat4 viewProj;
    glm::vec3 eye;
    bool Point(glm::vec3 world, ImVec2& out) const;                      // false behind the camera
    void Ray(ImVec2 at, glm::vec3& from, glm::vec3& way) const;          // through a point of the screen
  };
  struct Tool {
    const char* name;
    const char* icon;
    int order;                                                            // Body 10, Face 20, Hair 30, Clothes 40, Rig 50, Moves 60, States 70, Movement 80, Camera 90, Life 100
    void (*panel)(App&, PeopleEditor&) = nullptr;                         // right side
    void (*stage)(App&, PeopleEditor&, const Stage&) = nullptr;           // dots and lines over the picture
    void (*strip)(App&, PeopleEditor&) = nullptr;                         // below the picture, instead of the play bar
    // The bones as this tool wants them, when it is active. False: `move` plays as usual.
    bool (*pose)(App&, PeopleEditor&, const Skeleton&, std::vector<glm::mat4>& palette) = nullptr;
    float stripShare = 0;                                                 // part of the height the strip takes, 0: one row
    bool life = false;                                                    // breathes, blinks and looks at you, as in the game
    bool face = false;                                                    // the camera goes to the head for it
    bool (*busy)() = nullptr;                                             // true while it works in the background
  };
  // Once, from the file of the tool: static const bool added = PeopleEditor::Add({"Hair", ICON_LC_SCISSORS, 30, Panel});
  // A tool of the same name takes the place of the earlier one if its order is not lower.
  static bool Add(const Tool& tool);

  explicit PeopleEditor(LiveEditor& level) : level_(level) {}
  void Open(App& app, const std::string& person);
  void Close(App& app);
  // The window with her keys and her logic board: of the player, or of her actor in the level. False: she is neither.
  bool OpenActor(App& app, bool look = false);
  bool IsOpen() const { return open_; }

  std::string file;    // person file without folder and ending
  PersonFile person;   // its values
  void Changed(App& app) { (void)app; dirty_ = true; }
  std::string move = "idle";  // what the picture plays
  float time = 0, speed = 1;
  bool playing = true;

  // Her mesh and bones as they are shown. Null until she was made for the first time.
  const ModelAsset* Model(const App& app) const;
  const Skeleton* Rig(const App& app) const;
  // Runs `next` as soon as all changes of her are made: her mesh, her board and her player file are up to date then.
  void WhenMade(std::function<void(App&)> next);
  bool Making() const { return job_.valid(); }
  int Version() const { return version_; }                                // another number after she was made or somebody else was opened
  void Choose(const std::string& tool) { tool_ = tool; }
  void Look(float yaw, float pitch, float distance) { goal_.reset(); yaw_ = yaw; pitch_ = pitch; distance_ = distance; target_ = {0, .92f, 0}; }
  void NewPerson(App& app, PersonFile next);                              // named, saved, shown, the cursor in the name
  // Her bones at this moment, in metres on the floor of the picture. The place of a point that rests at `at` and goes with `bone`.
  bool Posed(const App& app, const char* bone, glm::vec3 at, glm::vec3& out) const;
  void Say(const std::string& text) { message_ = text; }
  void PlayBar(App& app);  // the usual strip, for tools that only want to add to it

  void OnEvent(App& app, const SDL_Event& e) override;                    // a file dropped on the window
  void Update(App& app, float dt) override;
  void Documents(App&, std::vector<Document>&) override {}  // everything is on disk already
  std::optional<std::function<void()>> Recover(App&, const RecoveryCopy&) override { return std::nullopt; }
  void WindowMenuItems(App& app) override;
  void State(App& app, std::map<std::string, std::string>& all) override;
  std::string Working(App& app) override;

private:
  static std::vector<Tool>& Tools();
  const Tool* Active() const;
  void Refresh() { people_ = PersonFiles(); names_.clear(); }
  const std::string& NameOf(const std::string& who);
  bool Load(const std::string& who);              // false: her files are not in order, the message says why
  // The first whose files are in order: the template character, when there is one. Not `but`.
  bool LoadFirst(const std::string& but = {});
  void Settle(App& app);                         // saves what a tool changed
  void Step(App& app, bool back);                // undo and redo
  void Make(const std::string& who);             // in the background, one after the other
  void Poll(App& app);
  void Show(App& app);                           // the mesh from the catalogue onto the floor
  void Animate(App& app, float dt);
  void CopyPerson(App& app, const std::string& from, const std::string& name);
  void Usual(const App& app, bool face, bool turn);              // the camera goes to the whole person or to the head
  void Delete(App& app);
  void TopBar(App& app, ImVec2 at, ImVec2 size);
  void ToolList(App& app, ImVec2 at, ImVec2 size);
  void Middle(App& app, ImVec2 at, ImVec2 size);
  void Frame(App& app);

  LiveEditor& level_;
  bool open_ = false, started_ = false, dirty_ = false, nameFocus_ = false, revealed_ = false;
  std::string tool_;
  int version_ = 0;
  OwnModel own_;
  std::vector<std::string> people_;
  std::map<std::string, std::string> names_;
  std::string message_, deleted_, deletedSaid_;
  SnapshotHistory history_;
  PersonPictures pictures_;

  struct Made { std::string file, error; bool changed = false; };
  std::future<Made> job_;
  std::vector<std::string> todo_;
  struct Next { std::string file; std::function<void(App&)> run; };
  std::vector<Next> next_;

  std::string shownMove_;
  int changes_ = 0;
  float rest_ = 0;      // a move that does not repeat waits a moment before it starts again
  BodyMotion body_;
  float yaw_ = 25, pitch_ = 8, distance_ = 4.4f;
  glm::vec3 target_{0, .92f, 0};
  struct View { float yaw, pitch, distance; glm::vec3 target; };
  std::optional<View> goal_;                     // where the camera is on its way to
  std::string viewedTool_;
};

}  // namespace cave
