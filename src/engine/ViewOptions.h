#pragma once
// Editor viewport options (Unreal's viewport toolbar): the view mode, what is
// shown, snapping and camera speed. Editor state, never saved in a level; the
// live editor keeps it in imgui.ini.

#include <engine/reflect/Reflect.h>

namespace cave {

enum class ViewMode {
  Lit,
  Unlit,           // albedo only
  Wireframe,       // lines only
  LitWireframe,    // lines over the lit surfaces
  ChunkColors,     // the cave tinted per mesh chunk
  SunVisibility,   // how much sun reaches each surface (shadow map debug)
  SkyVisibility,   // how much sky each surface sees (the sky visibility volume)
  LightingProbes,
  Surfels,
  SurfelLighting,
  ProbeLighting,
  RawSunShadow,
  BakedSun,
  SunContact, SunDepthGap, FaceSides,
};
BOOST_DESCRIBE_ENUM(ViewMode, Lit, Unlit, Wireframe, LitWireframe, ChunkColors, RawSunShadow, BakedSun, SunVisibility, SkyVisibility, LightingProbes, Surfels, SurfelLighting, ProbeLighting, SunContact, SunDepthGap, FaceSides)

struct ViewportShow {
  // General.
  bool grid = true;          // 1 m lines / 10 m markers on every surface
  bool stats = true;         // frame time, draws, camera
  bool lightIcons = true;
  bool lightLabels = true;
  bool lightRanges = false;  // every light's range (the selected one always)
  bool playerStart = true;
  bool collision = false;    // wireframe of what the player collides with
  // Cave layout (the selected element is always drawn).
  bool chambers = true;      // outlines and centre points
  bool passages = true;      // centre lines and control points
  bool wallPaths = true;
  bool passageWalls = true;
  bool shapes = true;
  bool checks = true;        // check issue markers
  // Cave debug.
  bool chunkBounds = false;
  bool rawWire = false;      // the mesh before simplification
  bool lockedVertices = false;
  bool bricks = false;       // evaluated bricks of the selected chunk
};
BOOST_DESCRIBE_STRUCT(ViewportShow, (), (grid, stats, lightIcons, lightLabels, lightRanges, playerStart, collision, chambers,
                                         passages, wallPaths, passageWalls, shapes, checks, chunkBounds, rawWire, lockedVertices,
                                         bricks))

struct ViewportSettings {
  ViewMode mode = ViewMode::Lit;
  ViewportShow show;
  bool snap = false;          // Ctrl inverts it while held
  float snapMove = 0.25f;     // metres
  float snapRotateDeg = 15.0f;
  float snapScale = 0.25f;
  float flySpeed = 6.0f;      // metres per second (Shift x4)
  bool gizmoLocal = false;
  int layoutVersion = 0;      // the editor's default dock layout this imgui.ini was made with

  // Any layout overlay at all (the old "Layout overlay" switch).
  bool AnyLayout() const { return show.chambers || show.passages || show.wallPaths || show.passageWalls || show.shapes; }
};
BOOST_DESCRIBE_STRUCT(ViewportSettings, (), (mode, show, snap, snapMove, snapRotateDeg, snapScale, flySpeed, gizmoLocal, layoutVersion))

}  // namespace cave
