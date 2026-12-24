#pragma once
// Keys, text and clicks for automated runs (--script), so the editor's own
// shortcuts and dialogs can be exercised without touching the desktop:
//   "<frame> <action> [value]; ..."
//   key Ctrl+Shift+S | text some words | move x,y | down x,y | up x,y | click x,y | close
// Positions are pixels of the picture, close is the window's close button.

#include <SDL3/SDL_events.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <cstdio>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

namespace cave {

struct InputScript {
  struct Step {
    int frame = 0;
    std::string action, value;
  };
  std::vector<Step> steps;
  glm::vec2 cursor{-1.0f};  // where the last step left the mouse, negative: nowhere yet

  // False when a step cannot be read: a misspelt check must not pass by doing nothing.
  bool Parse(const std::string& text)
  {
    std::istringstream all(text);
    for (std::string part; std::getline(all, part, ';');) {
      std::istringstream in(part);
      Step step;
      if (!(in >> step.frame >> step.action)) return false;
      std::getline(in >> std::ws, step.value);
      SDL_Scancode key;
      SDL_Keymod mods;
      glm::vec2 at;
      const bool mouse = step.action == "move" || step.action == "down" || step.action == "up" || step.action == "click";
      const bool readable = step.action == "key"    ? Key(step.value, key, mods)
                            : step.action == "text" ? !step.value.empty()
                            : mouse                 ? Position(step.value, at)
                                                    : step.action == "close" && step.value.empty();
      if (!readable) return false;
      steps.push_back(std::move(step));
    }
    return !steps.empty();
  }

  // Sends this frame's steps as events of `window`, in the order they were written.
  void Play(int frame, SDL_WindowID window, const std::function<void(const SDL_Event&)>& send)
  {
    for (const Step& step : steps) {
      if (step.frame != frame) continue;
      SDL_Event e{};
      if (step.action == "key") {
        Key(step.value, e.key.scancode, e.key.mod);
        e.key.windowID = window;
        e.key.key = SDL_GetKeyFromScancode(e.key.scancode, SDL_KMOD_NONE, false);
        e.type = SDL_EVENT_KEY_DOWN;
        e.key.down = true;
        send(e);
        e.type = SDL_EVENT_KEY_UP;
        e.key.down = false;
        e.key.mod = SDL_KMOD_NONE;
        send(e);
      } else if (step.action == "text") {
        e.type = SDL_EVENT_TEXT_INPUT;
        e.text.windowID = window;
        e.text.text = step.value.c_str();
        send(e);
      } else if (step.action == "close") {
        e.type = SDL_EVENT_QUIT;  // what SDL makes of closing the last window
        send(e);
      } else {
        const glm::vec2 from = cursor;
        Position(step.value, cursor);
        e.type = SDL_EVENT_MOUSE_MOTION;
        e.motion.windowID = window;
        e.motion.x = cursor.x;
        e.motion.y = cursor.y;
        if (from.x >= 0) e.motion.xrel = cursor.x - from.x, e.motion.yrel = cursor.y - from.y;
        send(e);
        for (const bool down : {true, false}) {
          if (step.action == "move" || step.action == (down ? "up" : "down")) continue;
          SDL_Event b{};
          b.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
          b.button.windowID = window;
          b.button.button = SDL_BUTTON_LEFT;
          b.button.down = down;
          b.button.clicks = 1;
          b.button.x = cursor.x;
          b.button.y = cursor.y;
          send(b);
        }
      }
    }
  }

private:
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
  static bool Position(const std::string& text, glm::vec2& at)
  {
    char rest = 0;
    return std::sscanf(text.c_str(), "%f,%f%c", &at.x, &at.y, &rest) == 2 && at.x >= 0 && at.y >= 0;
  }
};

}  // namespace cave
