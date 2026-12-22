#pragma once
// Live checks on a built cave: is it one connected space, reachable from the
// player start, open to the outside only where planned, with no rock thin
// enough to leak, and does the player fit through every passage? Plus
// readouts (lengths, walk times, clearances, slopes, sightlines).
//
// Runs on the SDF of an applied build (CaveMesher::LastSdf), off the main
// thread; RunChecks only reads its inputs and can be cancelled.
//
// Open space is sampled on a coarse grid (`cell`, 0.5 m) over the cave's
// elements, culled brick by brick like the mesher (|Eval| is a lower bound of
// the distance). Two neighbouring open cells are joined only if the segment
// between their centres is open (sphere traced), so rock thinner than a cell
// still separates them. Each open cell is labelled with the element that
// carves it (CaveSdf::ElementAt without fills); cells above the exterior
// ground are "outside" and not part of any component.

#include <carver/Layout.h>
#include <carver/Sdf.h>
#include <engine/PlayerDims.h>

#include <glm/glm.hpp>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace cave::carver {

// Guesses, as parameters.
struct CheckSettings {
  float cell = 0.5f;      // grid cell, metres
  float thinRock = 0.5f;  // rock thinner than this between separate spaces (or the outside) is reported
  float clearance = 0.05f;  // the player needs this much room beyond the capsule
};
BOOST_DESCRIBE_STRUCT(CheckSettings, (), (cell, thinRock, clearance))

enum class Severity { Info, Warning, Error };
enum class IssueKind { NoStart, Isolated, Split, Sealed, NoSpace, Touches, UnplannedOpening, ThinRock, TooNarrow, TooLow, Steep, Pocket, World };

struct CheckIssue {
  IssueKind kind = IssueKind::Isolated;
  Severity severity = Severity::Warning;
  std::string text;
  std::vector<uint32_t> elements;  // first = the one to select
  glm::vec3 pos{0.0f};             // where to look
};

struct PassageReadout {
  uint32_t id = 0;
  float length = 0.0f;   // mouth to mouth along the centre line (whole line for free ends)
  float walkSeconds = 0.0f;
  float minWidth = 0.0f;  // narrowest, at the capsule's knee or head height
  float minHeight = 0.0f;  // lowest floor-to-ceiling
  glm::vec3 minWidthAt{0.0f}, minHeightAt{0.0f};
  float maxSlopeDeg = 0.0f;  // steepest metre of the centre line
  glm::vec3 steepAt{0.0f};
  // Shortest clear view along the passage before a bend or obstruction
  // (looking either way at eye height; not counting the view to its own end).
  float minSight = 0.0f;  // < 0: none (no bend blocks the view)
  glm::vec3 sightFrom{0.0f}, sightTo{0.0f};
};

struct ChamberReadout {
  uint32_t id = 0;
  float floorArea = 0.0f;  // of the footprint, m^2
  float height = 0.0f;
};

struct CheckReport {
  bool cancelled = false;
  std::vector<CheckIssue> issues;  // errors first
  std::vector<PassageReadout> passages;
  std::vector<ChamberReadout> chambers;
  // Per element (chamber, passage, carve shape): its open space is connected
  // to the player start's (true), or not.
  std::vector<std::pair<uint32_t, bool>> reachable;
  int components = 0;         // separate open spaces (outside not counted)
  int startComponent = -1;    // -1: the start is not in the cave
  int openings = 0;           // shapes that open to the outside
  float volume = 0.0f;        // open cave space, m^3
  float totalLength = 0.0f, totalWalkSeconds = 0.0f;
  // Timings, ms.
  double gridMs = 0, componentsMs = 0, issuesMs = 0, readoutsMs = 0, totalMs = 0;
  uint64_t evaluations = 0;
};

struct CheckInput {
  Layout layout;
  std::shared_ptr<const CaveSdf> sdf;  // built from `layout`
  PlayerDims player;
  glm::vec3 playerStart{0.0f};  // the capsule's feet
  CheckSettings settings;
};

// cancel (optional): checked often; when it becomes true the report comes
// back early with cancelled = true.
CheckReport RunChecks(const CheckInput& in, const std::atomic<bool>* cancel = nullptr);

const char* IssueKindName(IssueKind k);

}  // namespace cave::carver
