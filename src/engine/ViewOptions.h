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
  ReflectionEnvironment, ReflectionOnly, MaterialEnvironment, ReflectionCoverage, ReflectionHits, MaterialResponse, CapturedFaces, LightOverlap, LightContributors, LightShadows, LightSamples, LightCandidates, FogOpacity, FogSun, FogLocal, FogVisibility, FogCompare, FogDepth, ClusterLod, BakeReconstruction, BakePrecision, BakeLoss, ReflectionPlacement,
  SnowCoverage, WorldNormals, Roughness, DetailPages, CliffCoverage, AdaptiveDisplacement, HeightFieldShadows, AmbientOcclusion,
};
BOOST_DESCRIBE_ENUM(ViewMode, Lit, Unlit, Wireframe, LitWireframe, ChunkColors, RawSunShadow, BakedSun, SunVisibility, SkyVisibility, LightingProbes, Surfels, SurfelLighting, ProbeLighting, SunContact, SunDepthGap, FaceSides, ReflectionEnvironment, ReflectionOnly, MaterialEnvironment, ReflectionCoverage, ReflectionHits, MaterialResponse, CapturedFaces, LightOverlap, LightContributors, LightShadows, LightSamples, LightCandidates, FogOpacity, FogSun, FogLocal, FogVisibility, FogCompare, FogDepth, ClusterLod, BakeReconstruction, BakePrecision, BakeLoss, ReflectionPlacement, SnowCoverage, WorldNormals, Roughness, DetailPages, CliffCoverage, AdaptiveDisplacement, HeightFieldShadows, AmbientOcclusion)

// Viewport selection is the only source of diagnostic shader switches.
struct DiagnosticView {
  ViewMode mode;
  const char* category;
  const char* label;
  const char* hint;
  // The reflection channel also inspects the surface used by the BRDF.
  // 4..6 show radiance. Material and coverage views show ungraded values.
  int reflection, light, fog;
  bool geometry = false;
  bool bake = false;
};
inline constexpr DiagnosticView diagnosticViews[] = {
  {ViewMode::BakeReconstruction, "Indirect Lighting", "Bake Reconstruction", "Show where each surface gets its baked lighting.", 0, 0, 0, false, true},
  {ViewMode::BakePrecision, "Indirect Lighting", "Bake Precision", "Reveal faint stored light without changing the scene exposure.", 0, 0, 0, false, true},
  {ViewMode::BakeLoss, "Indirect Lighting", "Bake Loss", "Compare the filtered light with the amount saved in the texture.", 0, 0, 0, false, true},
  {ViewMode::AdaptiveDisplacement, "Geometry", "Adaptive Displacement", "Move closer to see the terrain split into smaller triangles. Colors show how far the vertices move.", 0, 0, 0, true},
  {ViewMode::ClusterLod, "Geometry", "Clusters", "Colors show the pieces that rock and models are drawn from. Far away each covers more ground.", 0, 0, 0, true},
  {ViewMode::ReflectionEnvironment, "Reflections", "Reflection Environment", "Show the environment as a mirror without screen reflections.", 4, 0, 0},
  {ViewMode::ReflectionOnly, "Reflections", "Probes Only", "Show only captured reflections. Black means no coverage.", 5, 0, 0},
  {ViewMode::MaterialEnvironment, "Reflections", "Material Environment", "Show how material roughness softens reflections.", 6, 0, 0},
  {ViewMode::ReflectionPlacement, "Reflections", "Probe Placement", "Dots show capture points. Boxes show their reach. Green surfaces use probes. Red surfaces use the sky.", 1, 0, 0},
  {ViewMode::ReflectionCoverage, "Reflections", "Probe Coverage", "Green uses captured reflections. Red uses the sky.", 1, 0, 0},
  {ViewMode::ReflectionHits, "Reflections", "SSR Hits", "Cyan = hit. Red = miss. Gray = ineligible material.", 2, 0, 0},
  {ViewMode::MaterialResponse, "Reflections", "Material Response", "Red = roughness. Green = metallic. Blue = legacy.", 3, 0, 0},
  {ViewMode::CapturedFaces, "Reflections", "Captured Faces", "Inspect all six sides of a captured reflection.", 5, 0, 0},
  {ViewMode::CliffCoverage, "Materials", "Cliff Coverage", "White shows exposed cliff. Snow, paint and surface assignments reduce coverage.", 11, 0, 0},
  {ViewMode::SnowCoverage, "Materials", "Snow Coverage", "White shows full snow cover. Black shows bare ground or an override.", 7, 0, 0},
  {ViewMode::WorldNormals, "Materials", "World Normals", "Show the surface direction after normal maps and material blending.", 8, 0, 0},
  {ViewMode::Roughness, "Materials", "Roughness", "Black is smooth. White is rough.", 9, 0, 0},
  {ViewMode::DetailPages, "Materials", "Detail Pages", "Green uses streamed maps. Amber uses base pages. Gray has no maps.", 10, 0, 0},
  {ViewMode::AmbientOcclusion, "Indirect Lighting", "Ambient Occlusion", "Dark areas receive less ambient light. Needs Ambient occlusion in Render Settings and in the level.", 12, 0, 0},
  {ViewMode::LightOverlap, "Local Lights", "Range Overlap", "Black = 0, green = 4, red = 8+.", 0, 1, 0},
  {ViewMode::LightContributors, "Local Lights", "Direct Contributors", "Black = 0, green = 4, red = 8+.", 0, 2, 0},
  {ViewMode::LightShadows, "Local Lights", "Shadow Evaluations", "Black = 0, green = 4, red = 8+.", 0, 3, 0},
  {ViewMode::LightSamples, "Local Lights", "Atlas Depth Samples", "Black = 0, green = 64, red = 128+.", 0, 4, 0},
  {ViewMode::LightCandidates, "Local Lights", "Cluster Candidates", "Black = 0, green = 4, red = 8+.", 0, 5, 0},
  {ViewMode::HeightFieldShadows, "Local Lights", "Height-field Shadows", "Show the strongest shadow cast by surface detail from an enabled local light.", 0, 10, 0},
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

// The arrangement of the panels. An imgui.ini with an earlier number gets the new screen once, its panels are kept beside it.
inline constexpr int kPanelLayout = 4;

struct ViewportSettings {
  ViewMode mode = ViewMode::Lit;
  ViewportShow show, shownBefore;
  bool helpersHidden = false; // View > Hide all helpers is on, and shownBefore is what it brings back
  bool snap = false;          // Ctrl inverts it while held
  float snapMove = 0.25f;     // metres
  float snapRotateDeg = 15.0f;
  float snapScale = 0.25f;
  float flySpeed = 6.0f;      // metres per second (Shift x4)
  bool gizmoLocal = false;
  int bevelShortcut = 0;  // Ctrl+B, V, unbound
  bool contentOpen=false, performanceOpen=false, logOpen=true, performanceOverlay=false;
  // An imgui.ini from before these flags has these panels, so its owner finds them again.
  bool placeOpen=true, checksOpen=true, caveStatsOpen=true;
  bool oldPanels=false;       // Window > My old panels is on
  bool peopleMove=true;       // people and other things with bones move in the editor too
  float displayGamma=2.2f;    // local SDR calibration, outside the level and all bake keys
  int layoutVersion = 0;      // the editor's default dock layout this imgui.ini was made with

  // Which panels are open and what the view shows, and nothing that says how to work.
  void TakePanels(const ViewportSettings& from)
  {
    show=from.show; shownBefore=from.shownBefore; helpersHidden=from.helpersHidden;
    contentOpen=from.contentOpen; performanceOpen=from.performanceOpen; logOpen=from.logOpen;
    placeOpen=from.placeOpen; checksOpen=from.checksOpen; caveStatsOpen=from.caveStatsOpen;
  }

  // Any layout overlay at all (the old "Layout overlay" switch).
  bool AnyLayout() const { return show.chambers || show.passages || show.wallPaths || show.passageWalls || show.shapes; }
};
BOOST_DESCRIBE_STRUCT(ViewportSettings, (), (mode, show, snap, snapMove, snapRotateDeg, snapScale, flySpeed, gizmoLocal, layoutVersion, contentOpen, performanceOpen, logOpen, bevelShortcut, performanceOverlay, displayGamma, placeOpen, checksOpen, caveStatsOpen, oldPanels, shownBefore, helpersHidden, peopleMove))

}  // namespace cave
