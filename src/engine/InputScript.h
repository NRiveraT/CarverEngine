#pragma once
// Keys, text, mouse and checks for automated runs (--script), so the editor's own tools and
// shortcuts can be exercised without touching the desktop:
//   "<frame> <action> [value]; ..."
//   key Ctrl+Shift+S      press and release              hold W / release W    until released
//   text some words       typed                          wheel 2               turned
//   move P | down P | up P | click P | dclick P          left button
//   rdown P | rup P | rclick P                           right button
//   padhold a / padrelease a   a button of a gamepad by its SDL name (leftshoulder, lefttrigger, dpup ...)
//   padleft x,y / padright x,y  its sticks, -1..1, until set again
//   drag P P 12           left button from one place to the other, in 12 frames. rdrag: the right button
//   camera x,y,z,yaw,pitch
//   look yaw,pitch        turns the view of the player in Play
//   stand x,y,z,yaw       sets the player down there in Play
//   watch x,y,z,yaw,pitch in Play, seen from there. The keys still go by the player's own view
//   follow x,y,z,yaw,pitch  the same, but the place goes with the player's feet
//   wait                  the next step comes only after background work is on screen
//   set sun.elevationDeg=12   a value of World Settings by its name in the level file (below "render")
//   expect name=value     the run fails when a value of the editor differs (App::State), or
//   expect name<3         or is not below (above: >) a number, or
//   expect #Name          when no such button or field is on screen. expect !#Name: when one is
//   drop <path>           a file dropped on the window
//   close                 the window's close button
// A place P is "x,y" in pixels of the picture, "#Name" or "#Window/Name" for a button or field by
// what is written on it, or "@x,y,z" for a point of the level.

#include <engine/Gamepad.h>

#include <SDL3/SDL_events.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace cave {

// Every button and field of the last frame by its label, filled while a script runs (Dear ImGui's own test hooks).
struct ScriptItems {
  struct Item {
    std::string window, label;
    glm::vec4 rect{0.0f};  // left, top, right, bottom
  };
  static inline std::vector<Item> last, now;
  static void NextFrame()
  {
    last.swap(now);
    now.clear();
  }
  // For a field that Dear ImGui does not announce by itself, as a combo: called right after it, with the name a script
  // finds it by. Does nothing unless a script runs.
  static void Note(const char* label);
  // "Name" or "Window/Name". Names end where ImGui's ## begins, unless ## is asked for, and begin after an icon
  // or the room for a drawing. A button that shows only an icon goes by what follows its ##.
  static const Item* Find(const std::string& wanted)
  {
    const auto shown = [](const std::string& s) {
      size_t from = 0;
      while (from < s.size() && (static_cast<unsigned char>(s[from]) >= 0x80 || s[from] == ' ')) ++from;
      return s.substr(from, s.find("##") - from);
    };
    const auto hidden = [](const std::string& s) { return s.substr(std::min(s.find_first_not_of('#', s.find("##")), s.size())); };
    const auto same = [&](const std::string& s, const std::string& w) {
      return s == w || (!w.empty() && (shown(s) == w || (s.find("##") != std::string::npos && hidden(s) == w)));
    };
    const size_t cut = wanted.find('/');
    const std::string window = cut == std::string::npos ? "" : wanted.substr(0, cut);
    const std::string label = cut == std::string::npos ? wanted : wanted.substr(cut + 1);
    for (const Item& item : last)
      if (same(item.label, label) && (window.empty() || same(item.window, window) || item.window.find(window) != std::string::npos))
        return &item;
    return nullptr;
  }
};

struct InputScript {
  struct Step {
    int frame = 0;
    std::string action, value;
  };
  // What the running program answers.
  struct Host {
    std::function<void(const SDL_Event&)> send;
    std::function<std::optional<glm::vec2>(glm::vec3)> pixel;            // of a point of the level
    std::function<void(int, bool)> pad;                                  // a button of the gamepad
    std::function<void(bool, glm::vec2)> stick;                          // true: the right one
    std::function<void(SDL_Scancode, bool)> hold;                        // a key that stays down
    std::function<void(glm::vec3, glm::vec2)> camera;
    std::function<void(glm::vec3, glm::vec2, bool)> watch;               // true: goes with the player
    std::function<void(glm::vec2)> look;
    std::function<void(glm::vec3, float)> stand;
    std::function<std::optional<std::string>(const std::string&)> state; // a value of the editor by name
    std::function<bool(const std::string&, const std::string&)> set;     // a value of World Settings by name
  };
  std::vector<Step> steps;
  glm::vec2 cursor{-1.0f};  // where the last step left the mouse, negative: nowhere yet
  std::string failure;      // the first step that did not work. The run ends with an error

  // False when a step cannot be read: a misspelt check must not pass by doing nothing.
  bool Parse(const std::string& text)
  {
    std::istringstream all(text);
    for (std::string part; std::getline(all, part, ';');) {
      std::istringstream in(part);
      Step step;
      if (!(in >> step.frame >> step.action)) return false;
      std::getline(in >> std::ws, step.value);
      while (!step.value.empty() && step.value.back() == ' ') step.value.pop_back();
      SDL_Scancode key;
      SDL_Keymod mods;
      const std::string& a = step.action;
      if (a == "drag" || a == "rdrag") {
        std::istringstream words(step.value);
        std::string from, to, more;
        int frames = 8;
        if (!(words >> from >> to) || !Place(from) || !Place(to)) return false;
        if (words >> frames && (frames < 1 || frames > 600)) return false;
        const std::string side = a == "drag" ? "" : "r";
        steps.push_back({step.frame, side + "down", from});
        // Each move is a share of the way, worked out when it happens: a named place may move.
        for (int i = 1; i <= frames; ++i)
          steps.push_back({step.frame + i, "slide", from + " " + to + " " + std::to_string(float(i) / float(frames))});
        steps.push_back({step.frame + frames + 1, side + "up", to});
        continue;
      }
      const bool mouse = a == "move" || a == "down" || a == "up" || a == "click" || a == "dclick" || a == "rdown" || a == "rup" || a == "rclick";
      float n[5];
      char rest = 0;
      const bool readable = a == "key" || a == "hold" || a == "release" ? Key(step.value, key, mods)
                            : a == "padhold" || a == "padrelease" ? Gamepad::Button(step.value) >= 0
                            : a == "padleft" || a == "padright" ? std::sscanf(step.value.c_str(), "%f,%f%c", &n[0], &n[1], &rest) == 2
                            : a == "text" || a == "drop" ? !step.value.empty()
                            : a == "wheel"  ? std::sscanf(step.value.c_str(), "%f%c", &n[0], &rest) == 1
                            : a == "look"   ? std::sscanf(step.value.c_str(), "%f,%f%c", &n[0], &n[1], &rest) == 2
                            : a == "stand"  ? std::sscanf(step.value.c_str(), "%f,%f,%f,%f%c", &n[0], &n[1], &n[2], &n[3], &rest) == 4
                            : a == "camera" || a == "watch" || a == "follow" ? std::sscanf(step.value.c_str(), "%f,%f,%f,%f,%f%c", &n[0], &n[1], &n[2], &n[3], &n[4], &rest) == 5
                            : a == "set"    ? step.value.find('=') != std::string::npos && step.value[0] != '='
                            : a == "expect" ? step.value.size() > 1 && (step.value[0] == '#' || step.value.starts_with("!#") || step.value.find_first_of("=<>") != std::string::npos)
                            : mouse         ? Place(step.value)
                                            : (a == "close" || a == "wait") && step.value.empty();
      if (!readable) return false;
      steps.push_back(std::move(step));
    }
    std::stable_sort(steps.begin(), steps.end(), [](const Step& a, const Step& b) { return a.frame < b.frame; });
    return !steps.empty();
  }
  int LastFrame() const { return steps.empty() ? 0 : steps.back().frame; }
  bool Waits(int frame) const
  {
    return std::any_of(steps.begin(), steps.end(), [&](const Step& s) { return s.frame == frame && s.action == "wait"; });
  }

  // Sends this frame's steps as events of `window`, in the order they were written.
  void Play(int frame, SDL_WindowID window, const Host& host)
  {
    for (const Step& step : steps) {
      if (step.frame != frame || step.action == "wait") continue;
      const std::string& a = step.action;
      SDL_Event e{};
      if (a == "key" || a == "hold" || a == "release") {
        Key(step.value, e.key.scancode, e.key.mod);
        e.key.windowID = window;
        e.key.key = SDL_GetKeyFromScancode(e.key.scancode, SDL_KMOD_NONE, false);
        if (a != "release") {
          e.type = SDL_EVENT_KEY_DOWN;
          e.key.down = true;
          host.send(e);
          if (a == "hold" && host.hold) host.hold(e.key.scancode, true);
        }
        if (a != "hold") {
          e.type = SDL_EVENT_KEY_UP;
          e.key.down = false;
          e.key.mod = SDL_KMOD_NONE;
          host.send(e);
          if (a == "release" && host.hold) host.hold(e.key.scancode, false);
        }
      } else if (a == "drop") {
        e.type = SDL_EVENT_DROP_FILE;
        e.drop.windowID = window;
        e.drop.data = step.value.c_str();
        host.send(e);
      } else if (a == "padhold" || a == "padrelease") {
        if (host.pad) host.pad(Gamepad::Button(step.value), a == "padhold");
      } else if (a == "padleft" || a == "padright") {
        glm::vec2 at;
        std::sscanf(step.value.c_str(), "%f,%f", &at.x, &at.y);
        if (host.stick) host.stick(a == "padright", at);
      } else if (a == "text") {
        e.type = SDL_EVENT_TEXT_INPUT;
        e.text.windowID = window;
        e.text.text = step.value.c_str();
        host.send(e);
      } else if (a == "close") {
        e.type = SDL_EVENT_QUIT;  // what SDL makes of closing the last window
        host.send(e);
      } else if (a == "wheel") {
        e.type = SDL_EVENT_MOUSE_WHEEL;
        e.wheel.windowID = window;
        e.wheel.y = float(std::atof(step.value.c_str()));
        host.send(e);
      } else if (a == "stand") {
        glm::vec3 at;
        float yaw = 0;
        std::sscanf(step.value.c_str(), "%f,%f,%f,%f", &at.x, &at.y, &at.z, &yaw);
        if (host.stand) host.stand(at, yaw);
      } else if (a == "look") {
        glm::vec2 look;
        std::sscanf(step.value.c_str(), "%f,%f", &look.x, &look.y);
        if (host.look) host.look(look);
      } else if (a == "camera" || a == "watch" || a == "follow") {
        glm::vec3 at;
        glm::vec2 look;
        std::sscanf(step.value.c_str(), "%f,%f,%f,%f,%f", &at.x, &at.y, &at.z, &look.x, &look.y);
        if (a == "camera") {
          if (host.camera) host.camera(at, look);
        } else if (host.watch) host.watch(at, look, a == "follow");
      } else if (a == "expect") {
        Expect(step, host);
      } else if (a == "set") {
        const size_t cut = step.value.find('=');
        if (!host.set || !host.set(step.value.substr(0, cut), step.value.substr(cut + 1))) Fail(step, "names no value of World Settings");
      } else {
        glm::vec2 to;
        if (a == "slide") {
          std::istringstream words(step.value);
          std::string first, second;
          float share = 1;
          words >> first >> second >> share;
          const auto p = Locate(first, host), q = Locate(second, host);
          if (!p || !q) { Fail(step, "is not on screen"); continue; }
          to = glm::mix(*p, *q, share);
        } else {
          const auto p = Locate(step.value, host);
          if (!p) { Fail(step, "is not on screen"); continue; }
          to = *p;
        }
        Mouse(a, to, window, host);
      }
    }
  }

private:
  void Fail(const Step& step, const std::string& why)
  {
    if (failure.empty()) failure = "Script step \"" + std::to_string(step.frame) + " " + step.action + " " + step.value + "\" " + why + ".";
  }
  void Expect(const Step& step, const Host& host)
  {
    if (step.value[0] == '#' || step.value.starts_with("!#")) {
      const bool wanted = step.value[0] == '#';
      if (bool(ScriptItems::Find(step.value.substr(wanted ? 1 : 2))) != wanted) Fail(step, wanted ? "is not on screen" : "is on screen");
      return;
    }
    const size_t cut = step.value.find_first_of("=<>");
    const auto is = host.state ? host.state(step.value.substr(0, cut)) : std::nullopt;
    if (!is) Fail(step, "asks for a value that nobody knows");
    else if (const std::string wanted = step.value.substr(cut + 1); step.value[cut] == '=' ? *is != wanted :
             step.value[cut] == '<' ? !(std::atof(is->c_str()) < std::atof(wanted.c_str())) : !(std::atof(is->c_str()) > std::atof(wanted.c_str())))
      Fail(step, "found \"" + *is + "\"");
  }
  void Mouse(const std::string& a, glm::vec2 to, SDL_WindowID window, const Host& host)
  {
    const glm::vec2 from = cursor;
    cursor = to;
    SDL_Event e{};
    e.type = SDL_EVENT_MOUSE_MOTION;
    e.motion.windowID = window;
    e.motion.x = cursor.x;
    e.motion.y = cursor.y;
    if (from.x >= 0) e.motion.xrel = cursor.x - from.x, e.motion.yrel = cursor.y - from.y;
    host.send(e);
    if (a == "move" || a == "slide") return;
    const bool right = a[0] == 'r';
    const std::string what = right ? a.substr(1) : a;
    for (int click = 1; click <= (what == "dclick" ? 2 : 1); ++click)
      for (const bool down : {true, false}) {
        if (what == (down ? "up" : "down")) continue;
        SDL_Event b{};
        b.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        b.button.windowID = window;
        b.button.button = right ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
        b.button.down = down;
        b.button.clicks = Uint8(click);
        b.button.x = cursor.x;
        b.button.y = cursor.y;
        host.send(b);
      }
  }
  // "Ctrl+Shift+S". The last part is the key, by SDL's name for it.
  static bool Key(const std::string& text, SDL_Scancode& key, SDL_Keymod& mods)
  {
    key = SDL_SCANCODE_UNKNOWN;
    mods = SDL_KMOD_NONE;
    std::istringstream in(text);
    for (std::string part; std::getline(in, part, '+');) {
      if (key != SDL_SCANCODE_UNKNOWN) return false;
      if (part == "Ctrl") mods |= SDL_KMOD_LCTRL;
      else if (part == "Shift") mods |= SDL_KMOD_LSHIFT;
      else if (part == "Alt") mods |= SDL_KMOD_LALT;
      else if ((key = SDL_GetScancodeFromName(part.c_str())) == SDL_SCANCODE_UNKNOWN) return false;
    }
    return key != SDL_SCANCODE_UNKNOWN;
  }
  // Can this be a place at all? Whether it is there shows only when the step runs.
  static bool Place(const std::string& text)
  {
    float x, y, z;
    char rest = 0;
    if (text.empty()) return false;
    if (text[0] == '#') return text.size() > 1;
    if (text[0] == '@') return std::sscanf(text.c_str() + 1, "%f,%f,%f%c", &x, &y, &z, &rest) == 3;
    return std::sscanf(text.c_str(), "%f,%f%c", &x, &y, &rest) == 2 && x >= 0 && y >= 0;
  }
  // Names of a drag cannot hold spaces, so _ stands for one.
  static std::optional<glm::vec2> Locate(const std::string& text, const Host& host)
  {
    if (text[0] == '#') {
      const auto* item = ScriptItems::Find(text.substr(1));
      if (!item) {
        std::string spaced = text.substr(1);
        std::replace(spaced.begin(), spaced.end(), '_', ' ');
        item = ScriptItems::Find(spaced);
      }
      if (!item) return std::nullopt;
      return glm::vec2(item->rect.x + item->rect.z, item->rect.y + item->rect.w) * .5f;
    }
    if (text[0] == '@') {
      glm::vec3 p;
      std::sscanf(text.c_str() + 1, "%f,%f,%f", &p.x, &p.y, &p.z);
      return host.pixel ? host.pixel(p) : std::nullopt;
    }
    glm::vec2 at;
    std::sscanf(text.c_str(), "%f,%f", &at.x, &at.y);
    return at;
  }
};

}  // namespace cave
