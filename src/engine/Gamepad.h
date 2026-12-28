#pragma once
// The first gamepad that is connected, read once per frame. Buttons go by SDL's names: a b x y, leftshoulder,
// lefttrigger, leftstick (pressed down), dpup ...
#include <SDL3/SDL_gamepad.h>

#include <glm/glm.hpp>

#include <bitset>
#include <string>

namespace cave {

struct Gamepad {
  static constexpr int LeftTrigger = SDL_GAMEPAD_BUTTON_COUNT, RightTrigger = LeftTrigger + 1, Buttons = LeftTrigger + 2;
  glm::vec2 left{0.0f}, right{0.0f};  // -1..1, x to the right, y towards the player
  std::bitset<Buttons> down, before, forced;  // forced: by the script of an automated run
  glm::vec2 forcedLeft{0.0f}, forcedRight{0.0f};
  bool Down(int button) const { return button >= 0 && button < Buttons && down[size_t(button)]; }
  bool Pressed(int button) const { return Down(button) && !before[size_t(button)]; }
  bool Used() const { return down.any() || glm::length(left) > 0.0f || glm::length(right) > 0.0f; }

  static int Button(const std::string& name)
  {
    if (name == "lefttrigger") return LeftTrigger;
    if (name == "righttrigger") return RightTrigger;
    return int(SDL_GetGamepadButtonFromString(name.c_str()));  // -1: no such button
  }
  void Connected(SDL_JoystickID id)
  {
    if (!device_) device_ = SDL_OpenGamepad(id);
  }
  void Removed(SDL_JoystickID id)
  {
    if (!device_ || SDL_GetGamepadID(device_) != id) return;
    SDL_CloseGamepad(device_);
    device_ = nullptr;
    int count = 0;
    if (SDL_JoystickID* all = SDL_GetGamepads(&count)) {
      if (count > 0) Connected(all[0]);
      SDL_free(all);
    }
  }
  void Read()
  {
    before = down;
    down = forced;
    left = forcedLeft;
    right = forcedRight;
    if (!device_) return;
    const auto axis = [&](SDL_GamepadAxis a) { return glm::clamp(float(SDL_GetGamepadAxis(device_, a)) / 32767.0f, -1.0f, 1.0f); };
    // A stick at rest is never quite in the middle. Beyond the dead zone it starts from nothing.
    const auto stick = [](glm::vec2 v) {
      constexpr float dead = 0.16f;
      const float length = glm::length(v);
      return length <= dead ? glm::vec2(0.0f) : v / length * glm::min((length - dead) / (0.95f - dead), 1.0f);
    };
    left += stick({axis(SDL_GAMEPAD_AXIS_LEFTX), axis(SDL_GAMEPAD_AXIS_LEFTY)});
    right += stick({axis(SDL_GAMEPAD_AXIS_RIGHTX), axis(SDL_GAMEPAD_AXIS_RIGHTY)});
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; ++b)
      if (SDL_GetGamepadButton(device_, SDL_GamepadButton(b))) down.set(size_t(b));
    if (axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 0.35f) down.set(LeftTrigger);
    if (axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 0.35f) down.set(RightTrigger);
  }

private:
  SDL_Gamepad* device_ = nullptr;
};

}  // namespace cave
