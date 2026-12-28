// Unsaved work: one list of documents drives save, the question before closing
// and the recovery copies.
#include <doctest/doctest.h>

#include <engine/App.h>
#include <engine/Documents.h>
#include <engine/InputScript.h>
#include <engine/Recovery.h>
#include <engine/core/Files.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <stdexcept>

using namespace cave;
namespace fs = std::filesystem;

namespace {

// A file and what the editor holds of it.
struct Paper {
  std::string name, disk, text;
  std::string refusal;            // why saving fails, if it does
  std::function<void()> onSave;   // what saving it changes elsewhere
  bool alwaysWritten = false;     // written by an explicit save even when nothing changed
  int saves = 0;

  Document Listed()
  {
    return {"paper", name, {name + ".txt"}, text != disk,
            [this] {
              if (!refusal.empty()) return refusal;
              disk = text;
              ++saves;
              if (onSave) onSave();
              return std::string{};
            },
            [this] { return [copy = text] { return json(copy).dump(); }; }};
  }
};

struct PaperLayer : ToolLayer {
  std::vector<Paper*> papers;
  explicit PaperLayer(std::vector<Paper*> p) : papers(std::move(p)) {}
  void Update(App&, float) override {}
  void Documents(App&, std::vector<Document>& out) override
  {
    for (Paper* p : papers)
      if (p->text != p->disk || p->alwaysWritten) out.push_back(p->Listed());
  }
  std::optional<std::function<void()>> Recover(App&, const RecoveryCopy& copy) override
  {
    for (Paper* p : papers)
      if (copy.Of(p->name + ".txt")) return [p, text = copy.Data().get<std::string>()] { p->text = text; };
    return std::nullopt;
  }
};

struct Desk {
  App app;
  ToolStack tools;
  void Add(std::vector<Paper*> papers) { tools.Add(std::make_unique<PaperLayer>(std::move(papers))); }
  DocumentList List()
  {
    return [this] {
      std::vector<Document> out;
      tools.Documents(app, out);
      return out;
    };
  }
};

struct Folder {
  fs::path path = fs::temp_directory_path() / ("CarverRecovery-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  Folder() { REQUIRE(fs::create_directory(path)); }
  ~Folder() { std::error_code ec; fs::remove_all(path, ec); }
  size_t Files() const { return static_cast<size_t>(std::distance(fs::directory_iterator(path), fs::directory_iterator{})); }
};

}  // namespace

TEST_CASE("Save reaches the documents of every tool layer")
{
  Paper level{"level", "a", "b"}, player{"player", "a", "b"}, door{"door", "a", "b"}, board{"board", "a", "b"};
  Desk desk;
  desk.Add({});  // a layer without documents of its own
  desk.Add({&level, &board});
  desk.Add({&player, &door});

  const SaveReport report = SaveDocuments(desk.List());
  CHECK(report.Done());
  for (const Paper* p : {&level, &player, &door, &board}) {
    CAPTURE(p->name);
    CHECK(p->disk == "b");
    CHECK(p->saves == 1);
  }
  CHECK(report.saved.size() == 4);
  CHECK(UnsavedTitles(desk.List()()).empty());
}

TEST_CASE("An explicit save writes a listed file that lost nothing, once")
{
  Paper level{"level", "same", "same"};
  level.alwaysWritten = true;
  Desk desk;
  desk.Add({&level});
  CHECK(UnsavedTitles(desk.List()()).empty());
  CHECK(SaveDocuments(desk.List()).Done());
  CHECK(level.saves == 1);
}

TEST_CASE("Saving a document that changes another one saves both, whichever is listed first")
{
  for (const bool eventFirst : {true, false}) {
    CAPTURE(eventFirst);
    Paper event{"event", "a", "b"}, actor{"actor", "a", "a"};
    event.onSave = [&] { actor.text = "uses the new event"; };
    Desk desk;
    if (eventFirst) desk.Add({&event, &actor});
    else desk.Add({&actor, &event});
    CHECK(SaveDocuments(desk.List()).Done());
    CHECK(actor.disk == "uses the new event");
  }
}

TEST_CASE("A document that cannot be saved is named and does not stop the others")
{
  Paper level{"level", "a", "b"}, player{"player", "a", "b"}, door{"door", "a", "b"};
  level.refusal = "The disk is full";
  Desk desk;
  desk.Add({&level, &player});
  desk.Add({&door});
  const SaveReport report = SaveDocuments(desk.List());
  CHECK_FALSE(report.Done());
  CHECK(player.disk == "b");
  CHECK(door.disk == "b");
  REQUIRE(report.failed.size() == 1);
  CHECK(report.Text().find("level") != std::string::npos);
  CHECK(report.Text().find("The disk is full") != std::string::npos);
  CHECK(UnsavedTitles(desk.List()()) == std::vector<std::string>{"level"});
}

TEST_CASE("A save that throws or leaves the document unsaved is a failure")
{
  Paper level{"level", "a", "b"};
  level.onSave = [&] { level.disk = "something else"; };
  Desk desk;
  desk.Add({&level});
  const SaveReport stuck = SaveDocuments(desk.List());
  REQUIRE(stuck.failed.size() == 1);
  CHECK(level.saves < 10);

  level.onSave = [] { throw std::runtime_error("bad text"); };
  const SaveReport thrown = SaveDocuments(desk.List());
  REQUIRE(thrown.failed.size() == 1);
  CHECK(thrown.failed.front().find("bad text") != std::string::npos);
}

TEST_CASE("Names in a message stay short")
{
  CHECK(NameList({"A"}) == "A");
  CHECK(NameList({"A", "B"}) == "A and B");
  CHECK(NameList({"A", "B", "C"}) == "A, B and C");
  CHECK(NameList({"A", "B", "C", "D", "E"}) == "A, B, C and 2 more");
}

TEST_CASE("Leaving goes ahead at once when nothing would be lost")
{
  Paper level{"level", "a", "a"};
  level.alwaysWritten = true;
  Desk desk;
  desk.Add({&level});
  LeaveQuestion leave;
  bool gone = false;
  leave.Ask({"closing", "close", {}, [&] { gone = true; }});
  CHECK_FALSE(gone);  // never in the middle of the caller's frame
  leave.Step(desk.List());
  CHECK(gone);
  CHECK_FALSE(leave.Open());
  CHECK(level.saves == 0);
}

TEST_CASE("Leaving waits for an answer while there is unsaved work")
{
  Paper level{"level", "a", "b"}, player{"player", "a", "b"};
  Desk desk;
  desk.Add({&level});
  desk.Add({&player});
  LeaveQuestion leave;
  int gone = 0;
  const auto ask = [&] { leave.Ask({"closing", "close", {}, [&] { ++gone; }}); };
  ask();
  for (int i = 0; i < 3; ++i) leave.Step(desk.List());
  CHECK(gone == 0);
  REQUIRE(leave.Waiting());
  CHECK(leave.Unsaved() == std::vector<std::string>{"level", "player"});

  SUBCASE("Cancel keeps everything as it was")
  {
    leave.Answer(LeaveQuestion::Reply::Cancel);
    leave.Step(desk.List());
    CHECK_FALSE(leave.Open());
    CHECK(gone == 0);
    CHECK(level.disk == "a");
  }
  SUBCASE("Without saving goes ahead and writes nothing")
  {
    leave.Answer(LeaveQuestion::Reply::Drop);
    leave.Step(desk.List());
    CHECK(gone == 1);
    CHECK(level.saves + player.saves == 0);
  }
  SUBCASE("Save goes ahead once everything is on disk")
  {
    leave.Answer(LeaveQuestion::Reply::Save);
    leave.Step(desk.List());
    CHECK(gone == 1);
    CHECK(level.disk == "b");
    CHECK(player.disk == "b");
  }
  SUBCASE("A failed save keeps the question open and says why")
  {
    player.refusal = "The file is read-only";
    leave.Answer(LeaveQuestion::Reply::Save);
    leave.Step(desk.List());
    leave.Step(desk.List());
    CHECK(gone == 0);
    REQUIRE(leave.Waiting());
    CHECK(leave.Unsaved() == std::vector<std::string>{"player"});
    REQUIRE(leave.Failures().size() == 1);
    CHECK(leave.Failures().front().find("read-only") != std::string::npos);
    player.refusal.clear();
    leave.Answer(LeaveQuestion::Reply::Save);
    leave.Step(desk.List());
    CHECK(gone == 1);
  }
  SUBCASE("Asking twice asks once")
  {
    ask();
    leave.Step(desk.List());
    leave.Answer(LeaveQuestion::Reply::Drop);
    leave.Step(desk.List());
    leave.Step(desk.List());
    CHECK(gone == 1);
  }
  SUBCASE("Work saved meanwhile needs no answer")
  {
    CHECK(SaveDocuments(desk.List()).Done());
    leave.Step(desk.List());
    CHECK(gone == 1);
  }
}

TEST_CASE("Leaving asks only about the documents it would drop")
{
  Paper level{"level", "a", "a"}, player{"player", "a", "b"};
  Desk desk;
  desk.Add({&level, &player});
  LeaveQuestion leave;
  int opened = 0;
  const auto open = [&] {
    leave.Ask({"opening Roost", "open", [](const Document& d) { return d.title == "level"; }, [&] { ++opened; }});
  };
  open();
  leave.Step(desk.List());
  CHECK(opened == 1);  // the player stays open with its edits
  CHECK(player.disk == "a");

  level.text = "b";
  open();
  leave.Step(desk.List());
  CHECK(leave.Unsaved() == std::vector<std::string>{"level"});
  leave.Answer(LeaveQuestion::Reply::Save);
  leave.Step(desk.List());
  CHECK(opened == 2);
  CHECK(level.disk == "b");
  CHECK(player.disk == "a");
}

TEST_CASE("Without an editor the app quits as soon as it is asked to")
{
  App app;
  CHECK_FALSE(app.Quitting());
  app.RequestQuit();
  CHECK(app.Quitting());
}

TEST_CASE("Recovery copies mirror the unsaved documents")
{
  Folder folder;
  Paper level{"level", "a", "a"};
  level.alwaysWritten = true;  // listed even when its file says the same, as the level is
  Desk desk;
  desk.Add({&level});
  RecoveryStore store;
  store.Open(folder.path, 120.0);
  const auto at = [&](double now, bool settled = true) {
    store.Update(desk.List()(), now, settled);
    store.Wait();
    return folder.Files();
  };
  CHECK(at(0.0) == 0);
  CHECK(at(500.0) == 0);  // nothing to lose
  store.WriteNow(desk.List()());
  CHECK(folder.Files() == 0);
  level.text = "b";
  CHECK(at(510.0) == 0);  // the interval starts with the first unsaved edit
  CHECK(at(629.0) == 0);
  CHECK(store.Due(631.0));
  CHECK(at(631.0, false) == 0);  // never in the middle of a drag
  CHECK(at(632.0) == 1);
  CHECK_FALSE(store.Due(633.0));
  level.text = "c";
  CHECK(at(633.0) == 1);
  CHECK(at(760.0) == 1);  // the same file, replaced
  CHECK(SaveDocuments(desk.List()).Done());
  CHECK(at(761.0) == 0);  // saved: gone at once
  level.text = "d";
  CHECK(at(762.0) == 0);
  CHECK(at(890.0) == 1);
  store.Clear();  // closed without saving, on purpose
  CHECK(folder.Files() == 0);
}

TEST_CASE("Work of a session that was cut short is found, that of a running one is not")
{
  Folder folder;
  Paper level{"level", "a", "unsaved text"}, door{"door", "a", "open"};
  Desk desk;
  desk.Add({&level, &door});
  auto crashed = std::make_unique<RecoveryStore>();
  crashed->Open(folder.path, 120.0);
  crashed->WriteNow(desk.List()());
  CHECK(folder.Files() == 2);

  RecoveryStore next;
  next.Open(folder.path, 120.0);
  CHECK(crashed->Left().empty());  // not its own
  CHECK(next.Left().empty());      // still running
  crashed.reset();
  const std::vector<RecoveryCopy> left = next.Left();
  REQUIRE(left.size() == 2);
  for (const RecoveryCopy& copy : left) {
    CHECK(copy.kind == "paper");
    CHECK(copy.Of(copy.title + ".txt"));
    CHECK_FALSE(copy.When().empty());
    CHECK(copy.Data().get<std::string>() == (copy.title == "level" ? "unsaved text" : "open"));
  }

  // What the next session writes or clears never touches them.
  next.WriteNow(desk.List()());
  CHECK(folder.Files() == 4);
  next.Clear();
  CHECK(folder.Files() == 2);
  next.Remove(left.front());
  next.Wait();
  CHECK(next.Left().size() == 1);
}

TEST_CASE("Lost work is offered only where it is newer than the file and says something new")
{
  Folder folder, project;
  const auto file = [&](const char* name) { return (project.path / (std::string(name) + ".txt")).string(); };
  const auto document = [&](const char* name, const char* text) {
    return Document{"paper", name, {file(name)}, true, [] { return std::string{}; },
                    [text = std::string(text)] { return [text] { return json(text).dump(); }; }};
  };
  {
    RecoveryStore crashed;
    crashed.Open(folder.path, 120.0);
    crashed.WriteNow({document("new", "work"), document("same", "saved"), document("older", "work"), document("elsewhere", "work")});
  }
  const auto now = fs::file_time_type::clock::now();
  for (const char* name : {"new", "same", "older"}) {
    REQUIRE(WriteFileAtomic(file(name), std::string("saved")));
    fs::last_write_time(file(name), now + std::chrono::hours(std::string(name) == "older" ? 1 : -1));
  }
  RecoveryStore store;
  store.Open(folder.path, 120.0);
  std::vector<std::string> restored;
  const Recoverer recover = [&](const RecoveryCopy& copy) -> std::optional<std::function<void()>> {
    if (copy.title == "elsewhere") return std::nullopt;
    const auto text = copy.Data().get<std::string>();
    if (text == *ReadTextFile(file(copy.title.c_str()))) return std::function<void()>{};
    return [&restored, text, title = copy.title] { restored.push_back(title + " " + text); };
  };
  auto lost = FindLostWork(store, recover);
  REQUIRE(lost.has_value());
  CHECK(lost->Titles() == std::vector<std::string>{"new"});
  store.Wait();
  CHECK(folder.Files() == 3);  // the copy that said nothing new is gone

  SUBCASE("Restore applies it and lets go of the old copy")
  {
    lost->Restore();
    CHECK(restored == std::vector<std::string>{"new work"});
    lost->Remove(store);
    CHECK_FALSE(FindLostWork(store, recover).has_value());
    CHECK(folder.Files() == 2);  // the undecided ones stay
  }
  SUBCASE("Nobody answered: it is offered again")
  {
    CHECK(FindLostWork(store, recover).has_value());
  }
}

TEST_CASE("A damaged recovery copy is left alone and stops nothing")
{
  Folder folder;
  Paper level{"level", "a", "b"};
  Desk desk;
  desk.Add({&level});
  {
    RecoveryStore crashed;
    crashed.Open(folder.path, 120.0);
    crashed.WriteNow(desk.List()());
  }
  REQUIRE(WriteFileAtomic((folder.path / "torn.recovery").string(), std::string("{\"version\":1,")));
  RecoveryStore store;
  store.Open(folder.path, 120.0);
  CHECK(store.Left().size() == 1);
  // The header is whole but the document behind it is not.
  const fs::path copy = store.Left().front().path;
  const std::string text = *ReadTextFile(copy.string());
  REQUIRE(WriteFileAtomic(copy.string(), text.substr(0, text.find('\n') + 2)));
  const Recoverer recover = [](const RecoveryCopy& c) -> std::optional<std::function<void()>> {
    const json data = c.Data();
    return [data] {};
  };
  CHECK_FALSE(FindLostWork(store, recover).has_value());
  store.Wait();
  CHECK(folder.Files() == 2);
}

TEST_CASE("Every tool layer takes its own work back")
{
  Folder folder;
  Paper level{"level", "a", "level work"}, player{"player", "a", "player work"};
  Desk desk;
  desk.Add({&level});
  desk.Add({&player});
  {
    RecoveryStore crashed;
    crashed.Open(folder.path, 120.0);
    crashed.WriteNow(desk.List()());
  }
  level.text = player.text = "a";  // the next session starts from the files
  RecoveryStore store;
  store.Open(folder.path, 120.0);
  const auto lost = FindLostWork(store, [&](const RecoveryCopy& copy) { return desk.tools.Recover(desk.app, copy); });
  REQUIRE(lost.has_value());
  lost->Restore();
  CHECK(level.text == "level work");
  CHECK(player.text == "player work");
  CHECK(UnsavedTitles(desk.List()()).size() == 2);  // back as unsaved edits
}

TEST_CASE("A copy that cannot be written is reported, and an off store does nothing")
{
  Folder folder;
  Paper level{"level", "a", "b"};
  Desk desk;
  desk.Add({&level});
  REQUIRE(WriteFileAtomic((folder.path / "file").string(), std::string("not a folder")));
  RecoveryStore store;
  store.Open(folder.path / "file", 120.0);
  store.WriteNow(desk.List()());
  CHECK_FALSE(store.Problem().empty());

  RecoveryStore off;
  off.Update(desk.List()(), 1000.0, true);
  off.WriteNow(desk.List()());
  off.Clear();
  CHECK_FALSE(off.On());
  CHECK(off.Left().empty());
  CHECK(off.Problem().empty());
}

TEST_CASE("Scripted input is read as frame, action and value")
{
  InputScript script;
  REQUIRE(script.Parse("3 key Ctrl+Shift+S; 4 text two words;5 click 10,20.5;6 close"));
  REQUIRE(script.steps.size() == 4);
  CHECK(script.steps[0].frame == 3);
  CHECK(script.steps[0].action == "key");
  CHECK(script.steps[0].value == "Ctrl+Shift+S");
  CHECK(script.steps[1].value == "two words");
  CHECK(script.steps[3].action == "close");
  for (const char* wrong : {"key Ctrl+S", "3 dance", "3 key Nosuchkey", "3 click 10", "3 key", "3 click #", "3 click @1,2",
                            "3 drag 1,1", "3 wheel up", "3 wait now", "3 expect tool", "3 camera 1,2,3"}) {
    CAPTURE(wrong);
    CHECK_FALSE(InputScript{}.Parse(wrong));
  }
}

TEST_CASE("Scripts drag, hold keys, find buttons by name and check values")
{
  InputScript script;
  REQUIRE(script.Parse("8 wait; 2 drag 10,10 #Big_box 4; 9 hold W; 11 release W; 12 expect tool=Block; 12 expect #Tools/Big box; 13 expect #Nothing"));
  CHECK(script.Waits(8));
  CHECK_FALSE(script.Waits(9));
  CHECK(script.LastFrame() == 13);
  ScriptItems::now = {{"Tools###cards", "Big box##7", {100, 40, 120, 60}}};
  ScriptItems::NextFrame();
  REQUIRE(ScriptItems::Find("Tools/Big box"));
  CHECK_FALSE(ScriptItems::Find("Details/Big box"));
  CHECK(ScriptItems::now.empty());

  std::vector<SDL_Event> sent;
  std::vector<std::pair<SDL_Scancode, bool>> held;
  InputScript::Host host;
  host.send = [&](const SDL_Event& e) { sent.push_back(e); };
  host.hold = [&](SDL_Scancode key, bool down) { held.emplace_back(key, down); };
  host.state = [](const std::string& name) { return name == "tool" ? std::optional<std::string>("Block") : std::nullopt; };
  for (int frame = 0; frame < 13; ++frame) script.Play(frame, 1, host);
  CHECK(script.failure.empty());
  CHECK(script.cursor == glm::vec2(110, 50));
  int down = 0, up = 0;
  for (const auto& e : sent) down += e.type == SDL_EVENT_MOUSE_BUTTON_DOWN, up += e.type == SDL_EVENT_MOUSE_BUTTON_UP;
  CHECK(down == 1);
  CHECK(up == 1);
  CHECK(held == std::vector<std::pair<SDL_Scancode, bool>>{{SDL_SCANCODE_W, true}, {SDL_SCANCODE_W, false}});
  script.Play(13, 1, host);
  CHECK(script.failure == "Script step \"13 expect #Nothing\" is not on screen.");
  ScriptItems::last.clear();
}

TEST_CASE("A text file that already says the same is left alone")
{
  Folder folder;
  const auto path = (folder.path / "person.json").string();
  const std::string windows = "{\r\n  \"speed\": 1\r\n}";
  REQUIRE(WriteFileAtomic(path, windows.data(), windows.size()));
  CHECK(WriteFileAtomic(path, std::string("{\n  \"speed\": 1\n}")));
  CHECK(ReadTextFile(path) == windows);
  CHECK(WriteFileAtomic(path, std::string("{\n  \"speed\": 2\n}")));
  CHECK(ReadTextFile(path) == "{\n  \"speed\": 2\n}");
}
