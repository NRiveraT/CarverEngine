#pragma once
// Passage geometry shared by the SDF, the router and the editor: the
// centre-line samples with rotation-minimising frames, attach points and the
// full control path of a passage (generated ends + the user's points).

#include <carver/Layout.h>

#include <glm/glm.hpp>

#include <vector>

namespace cave::carver {

constexpr float kLeadIn = 2.0f;  // level run outside the wall, so the floor is level at the mouth
constexpr float kInside = 1.5f;  // how far the end reaches inside the chamber (for the blend)

struct CenterlineSample {
  glm::vec3 p;        // on the passage floor (the centre line)
  glm::vec3 t, n, b;  // tangent, up (rotation-minimising frame), side
  float halfWidth = 0, height = 0;
  float dist = 0;     // metres along the centre line
  int span = 0;       // control-path segment this sample lies on
};

// Centripetal Catmull-Rom through the points, sampled every `spacing` metres,
// with rotation-minimising frames (double reflection, Wang et al. 2008)
// starting level across the passage.
std::vector<CenterlineSample> SampleCenterline(const std::vector<PassagePoint>& points, float spacing);

// Point and frame at a distance along sampled centre line (clamped).
CenterlineSample CenterlineAt(const std::vector<CenterlineSample>& samples, float dist);

// Where an attached end is: on the wall (mouth), a level lead-in outside it,
// and a point inside the chamber/passage for the smooth union.
struct AttachFrame {
  bool valid = false;
  glm::vec3 mouth{0.0f}, leadIn{0.0f}, inside{0.0f}, outward{0.0f};
};
// `towards`: where the passage goes from here (decides the side of a branch).
// `section`: the passage's width and height at this end; on a chamber with
// wall paths the ends are placed so the whole opening clears the wall.
AttachFrame AttachGeometry(const Layout& layout, const Attach& attach, const glm::vec3& towards, int depth = 0,
                           glm::vec2 section = glm::vec2(0.0f));

// The passage's full control path: [inside, lead-in] + points + [lead-in,
// inside] for attached ends, or just the points.
std::vector<PassagePoint> PassagePath(const Layout& layout, const Passage& p, int depth = 0);

// The attach (s, height) closest to a world position on that chamber or passage.
Attach AttachAtPoint(const Layout& layout, AttachKind kind, uint32_t id, const glm::vec3& world);

// Outline position of the wall facing a target (the extreme outline point in its direction).
float FacingS(const Chamber& c, const glm::vec3& target);

// Files from before attaches: each passage's first/last point inside a
// chamber becomes that end's attach.
void MigrateLayout(Layout& layout);

}  // namespace cave::carver
