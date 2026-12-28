#pragma once
// The actor editor: one actor asset (game/ActorAsset.h) as a document, titled
// "<Name>.actor", laid out like Unreal's Blueprint editor. The actor being
// edited is picked in the header: the player, or one of the object actors.
//
//   Header          Save, Compile (validation, results above the footer),
//                   Simulate (runs the actor in the Viewport), the actor picker,
//   Viewport        Components (a hierarchy: the actor, its parts, and the
//                   virtual Capsule of Character Movement) | an orbit view of
//                   the actor drawn as projected lines | Details of the selection
//   Logic Board     "when <event> do <actions>" rules
//   Input           keys bound to the actor's actions
//   Class Defaults  the actor itself and every part's settings in one list
//   Footer          status and the component count
//
// Assets are one undo document (shared undo order), each saved to its own
// assets/*.actor.json; placed actors are part of the scene and are saved and
// undone with it by the live editor. The Logic Board, the Viewport's view,
// Board compilation is in ActorBoard.cpp.

#include <engine/App.h>
#include <live/History.h>
#include <live/MovePanel.h>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace cave {

// The ActionRef dropdown used by the inspector (PlayerEditor.cpp). It offers
// the names given to SetActionChoices (null: none) until the next call.
bool Inspect(const char* label, ActionRef& a);
void SetActionChoices(const std::vector<std::string>* actions);

class LiveEditor;
class PlayerEditor : public ToolLayer {
public:
  explicit PlayerEditor(LiveEditor& editor);
  ~PlayerEditor() override;
  void Update(App& app, float dt) override;
  void Documents(App& app, std::vector<Document>& out) override;
  std::optional<std::function<void()>> Recover(App& app, const RecoveryCopy& copy) override;
  bool Editing(App&) override;
  void WorkMessage(App&, const std::string& text) override { status_ = text; }
  bool Undo(App& app) override;
  bool Redo(App& app) override;
  void OutlinerItems(App& app, OutlinerBuilder& out) override;
  void WindowMenuItems(App& app) override;

private:
  // What the Components hierarchy has selected: a component (selected_), the
  // actor itself, or the capsule (a virtual part: Character Movement's capsule section).
  enum class Node { Component, Root, Capsule };
  // One line of the last Compile.
  struct Diagnostic {
    bool error = false;  // false: a warning
    std::string text;
    int component = -1;
    int graph=-1, card=-1;
  };

  void Window(App& app);
  void Header(App& app, bool savable);
  void ActorPicker(App& app);
  void ViewportTab(App& app);
  void ComponentList(App& app);
  void AddComponentMenu(App& app);
  void ComponentDetails(App& app);
  void ClassDefaultsTab(App& app);
  void Footer(App& app);
  void InputTab(App& app);
  void LogicTab(App& app);
  // The event and the fragment open in windows of their own (AssetDraft.h).
  struct Drafts;
  std::unique_ptr<Drafts> drafts_;
  void EventWindow(App& app);
  void FragmentWindow(App& app);
  std::string SaveEvent(App& app);     // each an error, or empty
  std::string SaveFragment(App& app);
  std::string SaveAsset(App& app, int index);
  TuneCard tune_;  // F2 in Play
  void ActorDocuments(App& app, std::vector<Document>& out);
  bool fragmentMode_=false;
  std::string fragmentPick_,attachmentName_,fragmentMessage_;
  std::vector<uint64_t> fragmentTargets_;
  void BehaviorCanvas(ActorAsset& actor, App& app);
  std::string nodeSearch_;
  bool contextSensitive_ = true, openNodeSearch_ = false;
  float insertX_ = 0, insertY_ = 0;
  int selectedWire_ = -1;
  bool execWire_ = false;
  int wireSignal_ = 0;
  int graphIndex_ = 0, card_ = -1, wire_ = -1;
  float panX_ = 0, panY_ = 0, zoom_ = .8f;
  bool copied_ = false, draggingCard_ = false, previewNear_ = false;
  Behavior clipboard_;
  std::string boardOwner_;
  void ViewportPanel(App& app, float dt);
  void Compile(App& app);
  void InstanceGizmo(App& app);
  void Preview(App& app);
  void OpenOnDoubleClick(App& app);
  void CommitIfSettled(App& app);
  void ApplyState(App& app, const json& state);
  void SelectActor(int index);
  void OpenAsset(App& app, const ActorInstance& placed);
  // The actor being edited, and every actor asset as one document (undo).
  ActorAsset& Current(App& app);
  static json Snapshot(const App& app);
  // Whether a new object actor may take this name (not empty, no other actor's name or file).
  static bool NameFree(const App& app, const std::string& name);

  bool started_ = false;
  bool open_ = false;
  bool deletePressed_=false;
  bool focus_ = false;  // bring the window forward this frame
  int current_ = -1;    // -1: the player; else an index into App::actorAssets
  Node node_ = Node::Component;
  int selected_ = 0;    // component index
  int renaming_ = -1;
  std::string renameText_;
  SnapshotHistory history_;
  struct Recorded { ActorAsset player; std::vector<ActorAsset> actors; };
  std::optional<Recorded> recorded_;  // what history_ last looked at
  // The assets as loaded or last saved, by file. What a save writes: NeedOfSave in live/ActorCompare.h.
  struct Saved { ActorAsset asset; bool hasFile = true; };
  std::map<std::string, Saved> saved_;
  std::string status_;
  int reloaded_ = 0;                    // App::actorsReloaded as last seen
  std::string playerShown_;             // the player file history_ and saved_ go with
  // Key capture in the Input tab: the binding waiting for a key (-1: none).
  int capturing_ = -1;
  std::string newAction_;
  std::string newActor_;
  int frame_ = 0;
  float dt_ = 0.0f;
  bool showLogicTab_=false;
  bool showViewportTab_ = false;  // bring the Viewport tab forward this frame
  // Compile: the last results, and the asset they are about.
  std::vector<Diagnostic> diagnostics_;
  std::string compiledSource_;
  bool compiled_ = false;
  bool showDiagnostics_ = false;
  LiveEditor& level_;
  // Viewport: an orbit view of the current actor; while simulating it runs in its own small world.
  ActorWorld previewWorld_;
  PlayerLogic previewPlayer_;  // the player's board, when the player is the actor shown
  std::string previewSource_;  // the asset the simulation was started from
  int gizmoMode_ = 1, dragAxis_ = -1;
  glm::vec2 dragDirection_{0};
  float clipTime_=0;
  bool clipPlaying_=false;
  std::string previewClipKey_;
  float previewYawDeg_ = 35.0f, previewPitchDeg_ = 20.0f, previewDistance_ = 6.0f;
  glm::vec3 previewPan_{0.0f};  // the orbit centre, moved from the actor's middle
  bool simulate_ = false;
  bool simulatePaused_ = false;
};

}  // namespace cave
