#pragma once
// A shared asset (event, fragment, animation board) that is open in its own
// window until it is saved. Opening another one there, or closing the window,
// asks first when that would drop edits.

#include <engine/App.h>
#include <live/ActorCompare.h>

#include <filesystem>
#include <map>

namespace cave {

template <class T>
struct AssetDraft {
  std::string kind;             // "event", "fragment", "animboard": also the file's extension
  std::string label;            // for people: "Animation board"
  std::function<void()> shown;  // the window forgets what belonged to the asset before
  std::string id, file, message;
  T value, saved;               // as edited, and as its file (or the untouched template) has it
  bool open = false, focus = false;

  bool Unsaved() const { return open && !Equal(value, saved); }

  void Show(App& app, const std::filesystem::path& folder, const std::string& next, T asset)
  {
    if (open && id == next) focus = true;  // with its edits
    else
      Leave(app, "opening " + asset.name, "open",
            [this, next, path = File(folder, next), asset] { Set(next, path, asset, asset); });
  }
  void Close(App& app)
  {
    Leave(app, "closing " + value.name, "close", [this] { open = false; });
  }

  void List(std::vector<Document>& out, std::function<std::string()> save) const
  {
    if (!Unsaved()) return;
    out.emplace_back(kind, label + " " + (value.name.empty() ? "without a name" : value.name), std::vector{file}, true,
                     std::move(save), [this] { return [copy = value] { return json(copy).dump(); }; });
  }

  // `stored` holds the saved assets of `folder` by id.
  std::optional<std::function<void()>> Recover(const RecoveryCopy& copy, const std::filesystem::path& folder,
                                               const std::map<std::string, T>& stored)
  {
    const std::string lost = std::filesystem::path(copy.files.at(0)).stem().string();
    const std::string path = File(folder, lost);
    if (copy.kind != kind || !copy.Of(path) || Unsaved()) return std::nullopt;
    const T work = copy.Data().template get<T>();
    const auto at = stored.find(lost);
    const T base = at == stored.end() ? T{} : at->second;
    if (Equal(work, base)) return std::function<void()>{};
    return [this, lost, path, work, base] { Set(lost, path, work, base); };
  }

private:
  static bool Equal(const T& a, const T& b)
  {
    if constexpr (std::is_same_v<T, ActorAsset>) return SameActor(a, b);
    else return inspect::Same(a, b);
  }
  std::string File(const std::filesystem::path& folder, const std::string& name) const { return (folder / (name + "." + kind)).string(); }
  void Set(const std::string& nextId, const std::string& nextFile, const T& next, const T& base)
  {
    id = nextId;
    file = nextFile;
    value = next;
    saved = base;
    message.clear();
    open = focus = true;
    if (shown) shown();
  }
  void Leave(App& app, std::string before, std::string verb, std::function<void()> go)
  {
    app.leave.Ask({std::move(before), std::move(verb),
                   [this, path = file](const Document& d) { return open && d.files.front() == path; }, std::move(go)});
  }
};

}  // namespace cave
