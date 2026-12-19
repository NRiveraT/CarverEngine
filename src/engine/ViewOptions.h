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
  ReflectionEnvironment, ReflectionOnly, MaterialEnvironment, ReflectionCoverage, ReflectionHits, MaterialResponse, CapturedFaces, LightOverlap, LightContributors, LightShadows, LightSamples, LightCandidates, LightBounds, FogOpacity, FogSun, FogLocal, FogVisibility, FogCompare, FogDepth,
};
BOOST_DESCRIBE_ENUM(ViewMode, Lit, Unlit, Wireframe, LitWireframe, ChunkColors, RawSunShadow, BakedSun, SunVisibility, SkyVisibility, LightingProbes, Surfels, SurfelLighting, ProbeLighting, SunContact, SunDepthGap, FaceSides, ReflectionEnvironment, ReflectionOnly, MaterialEnvironment, ReflectionCoverage, ReflectionHits, MaterialResponse, CapturedFaces, LightOverlap, LightContributors, LightShadows, LightSamples, LightCandidates, LightBounds, FogOpacity, FogSun, FogLocal, FogVisibility, FogCompare, FogDepth)

// Viewport selection is the only source of diagnostic shader switches.
struct DiagnosticView {
  ViewMode mode;
  const char* category;
  const char* label;
  const char* hint;
  int reflection, light, fog;
};
inline constexpr DiagnosticView diagnosticViews[] = {
  {ViewMode::ReflectionEnvironment, "Reflections", "Reflection Environment", "Zero roughness with sky and bounce fallback. SSR paused.", 4, 0, 0},
  {ViewMode::ReflectionOnly, "Reflections", "Probes Only", "Zero roughness. Black outside probe coverage.", 5, 0, 0},
  {ViewMode::MaterialEnvironment, "Reflections", "Material Environment", "Environment at material roughness before Fresnel and AO.", 6, 0, 0},
  {ViewMode::ReflectionCoverage, "Reflections", "Probe Coverage", "Green = probe weight. Red = fallback.", 1, 0, 0},
  {ViewMode::ReflectionHits, "Reflections", "SSR Hits", "Cyan = hit. Red = miss. Gray = ineligible material.", 2, 0, 0},
  {ViewMode::MaterialResponse, "Reflections", "Material Response", "Red = roughness. Green = metallic. Blue = legacy.", 3, 0, 0},
  {ViewMode::CapturedFaces, "Reflections", "Captured Faces", "Inspect six faces and HDR texels alongside the probes-only view.", 5, 0, 0},
  {ViewMode::LightOverlap, "Local Lights", "Range Overlap", "Black = 0, green = 4, red = 8+.", 0, 1, 0},
  {ViewMode::LightContributors, "Local Lights", "Direct Contributors", "Black = 0, green = 4, red = 8+.", 0, 2, 0},
  {ViewMode::LightShadows, "Local Lights", "Shadow Evaluations", "Black = 0, green = 4, red = 8+.", 0, 3, 0},
  {ViewMode::LightSamples, "Local Lights", "Atlas Depth Samples", "Black = 0, green = 64, red = 128+.", 0, 4, 0},
  {ViewMode::LightCandidates, "Local Lights", "Cluster Candidates", "Black = 0, green = 4, red = 8+.", 0, 5, 0},
  {ViewMode::LightBounds, "Local Lights", "Uniform PCSS Exits", "Black = 0, green = 4, red = 8+.", 0, 6, 0},
  {ViewMode::FogOpacity, "Fog", "Fog Opacity", "Requires volumetric fog.", 0, 0, 1},
  {ViewMode::FogSun, "Fog", "Sun Scattering", "Requires volumetric fog.", 0, 0, 2},
  {ViewMode::FogLocal, "Fog", "Local Scattering", "Requires volumetric fog.", 0, 0, 3},
  {ViewMode::FogVisibility, "Fog", "Sun Visibility in Fog", "Green = sunlit. Red = shadow. Black = clear air.", 0, 0, 4},
  {ViewMode::FogCompare, "Fog", "Compare Sun Shadows", "Left ignores fog shadows. Right uses the sun shadow map.", 0, 0, 5},
  {ViewMode::FogDepth, "Fog", "Compare Compute and Mesh Depth", "Inspect depth at a chosen distance. Magenta indicates disagreement.", 0, 0, 6},
};

constexpr const DiagnosticView* DiagnosticFor(ViewMode mode) {
  for(const auto& view:diagnosticViews)
    if(view.mode==mode) return &view;
  return nullptr;
}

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
