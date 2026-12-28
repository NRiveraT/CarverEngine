#pragma once
// The settings of how a person moves and how the camera follows, in words and units. The same rows stand in the window
// People (tools Movement and Camera) and on the card Tune in Play.
#include <engine/scene/BodyLife.h>
#include <game/MoveSettings.h>

#include <optional>
#include <string>
#include <utility>

namespace cave {
class App;

// Every row has an arrow back to `usual`. True when something changed.
bool MovementRows(CharacterMovement& movement, const CharacterMovement& usual);
bool CameraRows(PlayerCamera& camera, const PlayerCamera& usual);
bool LifeRows(LifeSettings& life, const LifeSettings& usual);

// "Ready sets" and "Save as set", for both blocks at once.
struct SetPicker {
  std::string name, message;
  bool naming = false;
  bool Rows(CharacterMovement& movement, PlayerCamera& camera);
};

// F2 in Play: the values of the running player, a graph of her speed, Keep and Back.
class TuneCard {
public:
  // `keep` writes app.playerAsset to its file and returns what went wrong.
  template <class Keep>
  void Update(App& app, float dt, Keep&& keep)
  {
    if (Draw(app, dt)) message_ = keep();
  }

private:
  bool Draw(App& app, float dt);  // true: Keep was pressed, app.playerAsset has the values
  void Hints(App& app);
  bool open_ = false;
  int tab_ = 0;                     // Movement, Camera, Life
  LifeSettings life_;               // as it was before anything was tried
  float shown_ = 0;                 // seconds in this Play
  float speeds_[180]{};             // one value per 1/30 s
  int at_ = 0;
  float next_ = 0;
  bool playing_ = false;
  std::optional<std::pair<CharacterMovement, PlayerCamera>> tried_;  // not kept yet. F5 and coming back do not take it away
  std::string message_;
  SetPicker sets_;
};
}  // namespace cave
