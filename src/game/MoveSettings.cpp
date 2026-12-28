#include "MoveSettings.h"

#include <engine/Paths.h>
#include <engine/core/Files.h>

#include <algorithm>
#include <filesystem>

namespace cave {

CharacterMovement PersonMovement()
{
  CharacterMovement m;
  m.capsule.radius = .28f;
  m.capsule.height = 0;
  m.walk.speed = 1.6f;
  m.walk.airControl = .35f;
  m.walk.acceleration = 7.5f;
  m.walk.braking = 11;
  m.walk.turnSpeedDeg = 540;
  m.walk.facing = Facing::Aim;
  m.walk.backShare = .8f;
  m.jump.height = .9f;
  m.jump.tapShare = .5f;
  m.jump.airJumpHeight = .7f;
  m.fall.fallFactor = 1.2f;
  m.fall.maxSpeed = 40;
  m.fall.hardLandHeight = 2.5f;
  m.sprint.speed = 3.7f;
  m.sprint.fovKickDeg = 3;
  m.dash.enabled = true;
  m.dash.speed = 5.6f;
  m.crouch.height = 1.25f;
  m.crouch.eyeHeight = 1.15f;
  m.crouch.speed = 1.1f;
  m.crouch.blendSeconds = .25f;
  m.stamina.enabled = false;
  return m;
}

PlayerCamera PersonCamera()
{
  PlayerCamera c;
  c.eyeHeight = 0;
  c.fovDeg = 62;
  c.armLength = 3.1f;
  c.armSide = .42f;
  c.shake = .5f;
  c.bob = .5f;
  c.placeSeconds = .05f;
  c.lookUpDeg = 75;
  c.lookDownDeg = 80;
  c.aim = true;
  return c;
}

void TakeMovement(CharacterMovement& to, const CharacterMovement& from, bool body)
{
  const auto old = to;
  to = from;
  to.componentId = old.componentId;
  to.name = old.name;
  to.walk.forward = old.walk.forward;
  to.walk.back = old.walk.back;
  to.walk.left = old.walk.left;
  to.walk.right = old.walk.right;
  to.jump.action = old.jump.action;
  to.sprint.action = old.sprint.action;
  to.dash.action = old.dash.action;
  to.crouch.action = old.crouch.action;
  if (!body) {
    to.capsule.height = old.capsule.height;
    to.capsule.radius = old.capsule.radius;
    to.health = old.health;
  }
}

void TakeCamera(PlayerCamera& to, const PlayerCamera& from, bool body)
{
  const auto old = to;
  to = from;
  to.componentId = old.componentId;
  to.parentId = old.parentId;
  to.viewAnchor = old.viewAnchor;
  to.name = old.name;
  to.offsetX = old.offsetX;
  to.offsetZ = old.offsetZ;
  to.viewAction = old.viewAction;
  to.shoulderAction = old.shoulderAction;
  to.aimAction = old.aimAction;
  if (!body) to.eyeHeight = old.eyeHeight;
}

namespace {
std::filesystem::path Folder() { return ProjectRoot() / "assets" / "people" / "sets"; }
const std::string kSet = ".moveset.json";
}

std::vector<MoveSet> MoveSets()
{
  std::vector<MoveSet> all;
  const auto add = [&](const char* name, const char* about, auto&& change) {
    MoveSet s{name, about, PersonMovement(), PersonCamera()};
    change(s.movement, s.camera);
    all.push_back(std::move(s));
  };
  add("Realistic", "A person: starts and brakes with weight, turns into the way it walks.", [](CharacterMovement&, PlayerCamera&) {});
  add("Light platformer", "Quick starts, high jumps, a second jump, much steering in the air.", [](CharacterMovement& m, PlayerCamera& c) {
    m.walk.speed = 3; m.walk.acceleration = 26; m.walk.braking = 30; m.walk.turnSpeedDeg = 900; m.walk.airControl = .85f; m.walk.facing = Facing::Walk;
    m.sprint.speed = 5.5f; m.dash.speed = 7.5f;
    m.jump.height = 2; m.jump.tapShare = .3f; m.jump.airJumps = 1; m.jump.airJumpHeight = 1.5f; m.jump.earlySeconds = .16f; m.jump.lateSeconds = .15f;
    m.fall.gravity = 16; m.fall.fallFactor = 1.6f; m.fall.maxSpeed = 22; m.fall.hardLandHeight = 0;
    m.water.speed = 2; m.water.fast = 3.2f; m.water.upDown = 2; m.water.drag = 4; m.water.climb = 1;
    c.armLength = 5; c.armSide = 0; c.armUp = .4f; c.placeSeconds = .12f; c.aim = false; c.shake = 0;
  });
  add("Heavy", "Slow to start and to stop, low jumps, every landing shakes.", [](CharacterMovement& m, PlayerCamera& c) {
    m.walk.speed = 1.3f; m.walk.acceleration = 3; m.walk.braking = 4.5f; m.walk.turnSpeedDeg = 200; m.walk.airControl = .1f;
    m.sprint.speed = 2.9f; m.dash.speed = 4.4f;
    m.jump.height = .45f; m.jump.tapShare = 1; m.fall.fallFactor = 1.5f; m.fall.hardLandHeight = 1; m.fall.hardLandSeconds = .8f;
    m.capsule.massKg = 160; m.capsule.pushForce = 600;
    c.armLength = 3.6f; c.shake = 1; c.placeSeconds = .12f; c.turnSeconds = .05f;
  });
  add("Sneaking", "Soft and slow, crouches with one press, the camera is close.", [](CharacterMovement& m, PlayerCamera& c) {
    m.walk.speed = 1.1f; m.walk.acceleration = 5; m.walk.braking = 9; m.walk.facing = Facing::Look;
    m.sprint.speed = 2.8f; m.dash.enabled = false; m.crouch.speed = .9f; m.crouch.toggle = true;
    c.armLength = 2.1f; c.armSide = .55f; c.fovDeg = 58; c.placeSeconds = .08f;
  });
  add("Fast shooter", "The body looks where you look, walks sideways and backwards, starts at once.", [](CharacterMovement& m, PlayerCamera& c) {
    m.walk.speed = 3.2f; m.walk.acceleration = 32; m.walk.braking = 36; m.walk.turnSpeedDeg = 1080; m.walk.facing = Facing::Look; m.walk.backShare = .85f; m.walk.airControl = .5f;
    m.sprint.speed = 4.8f; m.dash.speed = 6.8f; m.sprint.fovKickDeg = 6; m.jump.tapShare = 1; m.fall.gravity = 13; m.fall.hardLandHeight = 4; m.fall.hardLandSeconds = .2f;
    c.armLength = 2.4f; c.armSide = .6f; c.fovDeg = 72; c.eyeFovDeg = 90; c.placeSeconds = 0; c.aimSeconds = .1f;
  });
  add("Old school", "Full speed at once, no weight, the same jump every time.", [](CharacterMovement& m, PlayerCamera& c) {
    m.walk.speed = 3; m.walk.acceleration = 0; m.walk.braking = 0; m.walk.turnSpeedDeg = 1440; m.walk.airControl = 1; m.walk.facing = Facing::Walk; m.walk.backShare = 1;
    m.sprint.speed = 5; m.dash.enabled = false; m.jump.height = 1.3f; m.jump.tapShare = 1; m.jump.earlySeconds = 0; m.jump.lateSeconds = 0;
    m.fall.fallFactor = 1; m.fall.hardLandHeight = 0; m.sprint.fovKickDeg = 0;
    c.armLength = 4.5f; c.armSide = 0; c.placeSeconds = 0; c.bob = 0; c.shake = 0; c.aim = false;
  });
  std::error_code ec;
  for (std::filesystem::directory_iterator it(Folder(), ec), end; !ec && it != end; it.increment(ec)) {
    if (!it->path().filename().string().ends_with(kSet)) continue;
    try {
      const auto text = ReadTextFile(it->path().string());
      if (!text) continue;
      const auto data = json::parse(*text);
      MoveSet s{data.at("name").get<std::string>(), "Your own set.", PersonMovement(), PersonCamera(), true};
      data.at("movement").get_to(s.movement);
      data.at("camera").get_to(s.camera);
      all.push_back(std::move(s));
    } catch (const std::exception&) {}
  }
  return all;
}

bool SaveMoveSet(const std::string& name, const CharacterMovement& movement, const PlayerCamera& camera, std::string& error)
{
  if (name.empty() || name.size() > 48) { error = "The set needs a name of up to 48 letters."; return false; }
  std::error_code ec;
  std::filesystem::create_directories(Folder(), ec);
  const json data{{"name", name}, {"movement", movement}, {"camera", camera}};
  const auto path = (Folder() / (ActorFileStem(name) + kSet)).string();
  if (WriteFileAtomic(path, data.dump(2))) return true;
  error = "Cannot write " + path;
  return false;
}

}  // namespace cave
