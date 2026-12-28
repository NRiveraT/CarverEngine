#pragma once
// The editor's tools. One is active at a time, and this table is the only list
// of them: the tool card, the keys, the hint line, the value bar and the
// checks all read it. Which tool is active is stored nowhere twice: ToolOf
// reads it from what the editor is doing, LiveEditor::SetTool changes it.

#include <live/Icons.h>
#include <live/Pictograms.h>

#include <array>
#include <string>
#include <string_view>

namespace cave {

enum class EditTool {
  Select, Room, Tunnel, Block, Opening, Stairs, Land, Road, Sculpt, Paint, Scatter, Water, Light, Object,
  Measure, Bevel,  // only on the card while they are active
  Count
};

struct ToolInfo {
  EditTool tool;
  const char* name;
  const char* icon;
  const char* group;           // the heading above it on the card, null: goes on with the one before
  char key;                    // 0: none
  std::string_view firstItem;  // what it places before you chose something else, empty: it does not place
  const char* tip;
  const char* hint;            // what the mouse does. "Click: place|Esc: done", the part before the colon is bold
};

inline constexpr std::array<ToolInfo, size_t(EditTool::Count)> kTools{{
  {EditTool::Select, "Select", ICON_LC_MOUSE_POINTER_2, nullptr, 0, "", "Pick, move, turn and resize things",
   "Click: select|Drag: box select|Shift+click: add|Right mouse + WASD: fly"},
  {EditTool::Room, "Room", ICON_LC_BRICK_WALL, "BUILD", '1', "scene.room", "Walls, floor and ceiling, or a room in the rock",
   "Drag: draw the floor|Click: one room|Esc: done"},
  {EditTool::Tunnel, "Tunnel", ICON_LC_TRAIN_FRONT_TUNNEL, nullptr, '2', "cave.tunnel", "A way through rock and buildings",
   "Click: start a tunnel here|Esc: done"},
  {EditTool::Block, "Block", ICON_LC_BOX, nullptr, '3', "scene.box", "Boxes, balls, cylinders and other shapes",
   "Drag: draw its base|Click: one block|Esc: done"},
  {EditTool::Opening, "Opening", ICON_LC_DOOR_OPEN, nullptr, '4', "scene.opening", "A door or window in a wall, a skylight in a cave",
   "Click a wall: cut an opening|Esc: done"},
  {EditTool::Stairs, "Stairs", ICON_LC_TRENDING_UP, nullptr, '5', "scene.stairs", "Stairs that rise away from you",
   "Click: stairs start here|Esc: done"},
  {EditTool::Land, "Land", ICON_LC_MOUNTAIN, "LAND", '6', "cave.shape.landmass", "Natural rock and ground",
   "Click: place land|Esc: done"},
  {EditTool::Road, "Road", ICON_LC_SPLINE, nullptr, '7', "cave.shape.surfacepath", "A path on land",
   "Click land: start a road|Esc: done"},
  {EditTool::Sculpt, "Sculpt", ICON_LC_SHOVEL, nullptr, '8', "", "Raise, lower and smooth rock by hand",
   "Drag: sculpt|Shift+drag: smooth|[ and ]: size|Esc: done"},
  {EditTool::Paint, "Paint", ICON_LC_PAINTBRUSH, nullptr, '9', "", "Paint a material on rock",
   "Drag: paint|[ and ]: size|Esc: done"},
  {EditTool::Scatter, "Scatter", ICON_LC_TREES, nullptr, '0', "", "Paint where stones and plants lie",
   "Drag: scatter|[ and ]: size|Esc: done"},
  {EditTool::Water, "Water", ICON_LC_WAVES, nullptr, 0, "scene.water", "Ponds, lakes, pools and the sea",
   "Click: water here|Drag: draw its size|Esc: done"},
  {EditTool::Light, "Light", ICON_LC_LIGHTBULB, "PLACE", 0, "scene.light.point", "Lamps, fog and reflections",
   "Click: place a light|Esc: done"},
  {EditTool::Object, "Object", ICON_LC_PACKAGE, nullptr, 0, "", "Your meshes and actors, and the player start",
   "Click: place|Esc: done"},
  {EditTool::Measure, "Measure", ICON_LC_RULER, "MEASURE", 0, "", "Distances, angles and workplanes",
   "Click: set a point|Esc: back"},
  {EditTool::Bevel, "Bevel", ICON_LC_SQUARE_ROUND_CORNER, "EDGES", 0, "", "Round or cut edges and corners",
   "Click: pick edges and corners|Shift+click: add|Drag: size|Esc: done"},
}};
constexpr const ToolInfo& InfoOf(EditTool tool) { return kTools[size_t(tool)]; }
constexpr bool IsBrush(EditTool tool) { return tool == EditTool::Sculpt || tool == EditTool::Paint || tool == EditTool::Scatter; }

// Everything that can be placed (App::placing), said once: the tool that places it, its name and picture, and what is
// different about it. The value bar, Shift+A, the Place panel and the hint line read it. An id that ends in a dot stands
// for all of that kind: the actors and meshes of the project, and the mountains (land::Presets).
// A choice of another item is not listed by itself: the bar of that item offers it.
struct ItemInfo {
  std::string_view id;
  EditTool tool;
  const char* label;
  int pictogram;
  const char* tip;
  const char* hint = nullptr;  // where the mouse does something else than the tool says
  const char* next = nullptr;  // after the first click
  bool exact = true;           // can go to typed coordinates
  bool rare = false;           // behind "More" in the value bar
  const char* choiceOf = nullptr;  // the item whose bar offers it, as a Shape of the Landmass
};
inline constexpr ItemInfo kItems[] = {
  {"scene.room", EditTool::Room, "Built room", ui::kPicBuiltRoom, "Four walls, a floor and a ceiling"},
  {"cave.chamber", EditTool::Room, "Cave room", ui::kPicChamber, "Click a floor, or place inside a landmass with two metres of cover.",
   "Click: cave room in the rock below|Esc: done"},
  {"cave.shape.room", EditTool::Room, "Rock room", ui::kPicRoom, "Click the cave: it stands on the floor below the click.", "Click: one room|Esc: done"},
  {"cave.wallpath", EditTool::Room, "Wall path", ui::kPicWallPath, "Click the wall of a cave room to push it in or out.",
   "Click a wall of a cave room: push it in or out|Esc: done", nullptr, false},
  {"cave.tunnel", EditTool::Tunnel, "Tunnel", ui::kPicPassage, "Click its points on rock or buildings. It opens both.", nullptr,
   "Click: next point|Esc: finish this tunnel", false},
  {"cave.passage", EditTool::Tunnel, "Passage", ui::kPicPassage, "Connect two cave rooms, or branch from a passage.", "Click a room: start there|Esc: done",
   "Click another room or tunnel: join them|Esc: choose the first room again", false},
  {"cave.passagewall", EditTool::Tunnel, "Passage wall", ui::kPicPassageWall, "Click a passage wall or ceiling to add a path.",
   "Click a passage wall: add a path|Esc: done", nullptr, false},
  {"cave.shape.shaft", EditTool::Tunnel, "Shaft", ui::kPicShaft, "Click the cave: it stands on the floor below the click.", "Click: one shaft|Esc: done", nullptr, true, true},
  {"cave.shape.path", EditTool::Tunnel, "Path", ui::kPicPath, "A round path you bend by its points.", "Click: one path|Esc: done", nullptr, true, true},
  {"scene.box", EditTool::Block, "Box", ui::kPicBox, "A block with six sides"},
  {"scene.sphere", EditTool::Block, "Sphere", ui::kPicSphere, "A ball"},
  {"scene.cylinder", EditTool::Block, "Cylinder", ui::kPicCylinder, "An upright cylinder"},
  {"scene.plane", EditTool::Block, "Plane", ui::kPicPlane, "A thin flat plate"},
  {"cave.shape.pillar", EditTool::Block, "Pillar", ui::kPicPillar, "Click the cave: it stands on the floor below the click.", "Click: one shape|Esc: done", nullptr, true, true},
  {"cave.shape.boulder", EditTool::Block, "Boulder", ui::kPicBoulder, "Click the cave: it stands on the floor below the click.", "Click: one shape|Esc: done", nullptr, true, true},
  {"cave.shape.arch", EditTool::Block, "Arch", ui::kPicArch, "Click the cave: it stands on the floor below the click.", "Click: one shape|Esc: done", nullptr, true, true},
  {"cave.shape.box", EditTool::Block, "Rock box", ui::kPicBox, "Click the cave: it stands on the floor below the click.", "Click: one shape|Esc: done", nullptr, true, true},
  {"cave.shape.sphere", EditTool::Block, "Rock sphere", ui::kPicSphere, "Click the cave: it stands on the floor below the click.", "Click: one shape|Esc: done", nullptr, true, true},
  {"cave.shape.cylinder", EditTool::Block, "Rock cylinder", ui::kPicCylinder, "Click the cave: it stands on the floor below the click.", "Click: one shape|Esc: done", nullptr, true, true},
  {"cave.shape.capsule", EditTool::Block, "Capsule", ui::kPicCapsule, "Click the cave: it stands on the floor below the click.", "Click: one shape|Esc: done", nullptr, true, true},
  {"cave.shape.cone", EditTool::Block, "Cone", ui::kPicCone, "Click the cave: it stands on the floor below the click.", "Click: one shape|Esc: done", nullptr, true, true},
  {"cave.shape.ellipsoid", EditTool::Block, "Ellipsoid", ui::kPicEllipsoid, "Click the cave: it stands on the floor below the click.", "Click: one shape|Esc: done", nullptr, true, true},
  {"cave.shape.torus", EditTool::Block, "Torus", ui::kPicTorus, "Click the cave: it stands on the floor below the click.", "Click: one shape|Esc: done", nullptr, true, true},
  {"cave.shape.empty", EditTool::Block, "Empty", ui::kPicEmpty, "A shape without parts. Add them in Details.", "Click: one shape|Esc: done", nullptr, true, true},
  {"scene.opening", EditTool::Opening, "Door or window", ui::kPicDoor, "A door in a built wall, or a window where you click higher up", nullptr, nullptr, false},
  {"cave.shape.skylight", EditTool::Opening, "Skylight", ui::kPicSkylight, "Click the wall or ceiling of a cave room or passage: it stays on it.",
   "Click a cave's ceiling: open it to the sky|Esc: done", nullptr, false},
  {"cave.shape.alcove", EditTool::Opening, "Alcove", ui::kPicAlcove, "Click the wall or ceiling of a cave room or passage: it stays on it.",
   "Click a cave's wall: add an alcove|Esc: done", nullptr, false},
  {"scene.stairs", EditTool::Stairs, "Stairs", ui::kPicStairs, "Stairs that rise away from you", nullptr, nullptr, false},
  {"cave.shape.landmass", EditTool::Land, "Landmass", ui::kPicLand, "A solid piece of land. Shape in the bar says how it is made: drawn by you, or a ready mountain."},
  {"cave.mountain.", EditTool::Land, "Mountain", ui::kPicMountain, "It is shaped by water and falling rock.", "Click: the middle of the mountain|Esc: done", nullptr, false, false,
   "cave.shape.landmass"},
  {"cave.shape.surfacepath", EditTool::Road, "Surface Path", ui::kPicRoad, "Grade a landmass or build a solid trail in open space."},
  {"scene.water", EditTool::Water, "Water", ui::kPicWater, "A pond, a lake or a pool. A click into a hollow fills it.", nullptr, nullptr, false},
  {"scene.water.sea", EditTool::Water, "Sea", ui::kPicSea, "Water without an end. It rises to the place you click.", "Click: the sea rises to here|Esc: done", nullptr, false},
  {"scene.light.point", EditTool::Light, "Point light", ui::kPicPointLight, "A light shining all around"},
  {"scene.light.spot", EditTool::Light, "Spot light", ui::kPicSpotLight, "A light in a cone"},
  {"scene.fog", EditTool::Light, "Fog", ui::kPicFog, "A box of mist", "Click: place fog|Esc: done"},
  {"scene.probe", EditTool::Light, "Reflections", ui::kPicProbe, "What shiny surfaces near here reflect", "Click: place a reflection probe|Esc: done"},
  {"scene.playerstart", EditTool::Object, "Player start", ui::kPicPlayer, "Move the player spawn point", "Click: the player starts here|Esc: done"},
  {"scene.actor.", EditTool::Object, "Actor", ui::kPicBox, "Place an instance of this actor"},
  {"scene.model.", EditTool::Object, "Mesh", ui::kPicBox, "Place this mesh"},
};
constexpr const ItemInfo* FindItem(std::string_view id)
{
  for (const ItemInfo& item : kItems)
    if (item.id.back() == '.' ? id.starts_with(item.id) : id == item.id) return &item;
  return nullptr;
}
// What an armed id is listed as: itself, or the item it is a choice of.
constexpr std::string_view ListedAs(std::string_view id)
{
  const ItemInfo* item = FindItem(id);
  return item && item->choiceOf ? std::string_view(item->choiceOf) : id;
}
constexpr EditTool ToolForItem(std::string_view id)
{
  const ItemInfo* item = FindItem(id);
  return item ? item->tool : EditTool::Select;
}
constexpr bool Places(EditTool tool)
{
  for (const ItemInfo& item : kItems)
    if (item.tool == tool) return true;
  return false;
}

// One entry of the lists above, with the actors, meshes and mountains filled in.
struct PlaceItem {
  std::string id, label;
  const ItemInfo* info;
  std::string tip = info->tip;
  int pictogram = info->pictogram;
  std::string group = {};  // the heading it stands under in a long list
};

// What the editor is doing. Placing comes first: a tile dropped on the view places even while a brush is on.
struct ToolFlags {
  std::string_view placing;
  bool measure = false, sculpt = false, scatter = false, paint = false, bevel = false;
};
constexpr EditTool ToolOf(const ToolFlags& f)
{
  if (!f.placing.empty()) return ToolForItem(f.placing);
  if (f.measure) return EditTool::Measure;
  if (f.sculpt) return EditTool::Sculpt;
  if (f.scatter) return EditTool::Scatter;
  if (f.paint) return EditTool::Paint;
  return f.bevel ? EditTool::Bevel : EditTool::Select;
}

constexpr const ToolInfo* ToolForKey(char key)
{
  for (const ToolInfo& info : kTools)
    if (key && info.key == key) return &info;
  return nullptr;
}

// The hint line. Select says something else once there is a selection, and so does a tool in the middle of a step.
struct HintState {
  EditTool tool = EditTool::Select;
  std::string_view placing;
  bool selected = false, handles = false, flying = false, dragging = false, second = false;
};
inline std::string_view HintFor(const HintState& s)
{
  if (s.flying) return "WASD: fly|Q and E: down and up|Shift: faster|Wheel: speed";
  if (s.dragging) return IsBrush(s.tool) ? "Release: finish this stroke|Esc: cancel|[ and ]: size" : "Release: finish|Esc: cancel|Ctrl: snap the other way";
  if (s.tool == EditTool::Select) {
    if (!s.selected) return InfoOf(s.tool).hint;
    return s.handles ? "Drag a dot: resize|W: move|E: turn|R: scale|Ctrl+D: copy|Del: remove"
                     : "W: move|E: turn|R: scale|F: go to it|Ctrl+D: copy|Del: remove";
  }
  if (const ItemInfo* item = FindItem(s.placing)) {
    if (s.second && item->next) return item->next;
    if (item->hint) return item->hint;
  }
  if (s.tool == EditTool::Measure && s.second) return "Click: next point|Esc: start again";
  return InfoOf(s.tool).hint;
}

}  // namespace cave
