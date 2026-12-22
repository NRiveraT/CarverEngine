#pragma once

#include <carver/Shapes.h>
#include <carver/SculptStack.h>
#include <carver/MountainField.h>
#include <FastNoiseLite.h>

namespace cave::carver {

// CPU-only, immutable after compilation. Each envelope and each trail has its
// own dirty region. Trails act on rock, never on the interior cave field.
class TerrainField {
public:
  struct Span {
    glm::vec3 a, b;
    TrailProfile start, end;
    Aabb bounds;
  };
  struct Form {
    uint32_t id;
    uint64_t key;
    ShapeFrame frame;
    TerrainSettings settings;
    Aabb bounds;
    // Land XZ and rim cuts use Domain coordinates. Path points are world-space.
    std::vector<glm::vec3> points;
    std::vector<glm::vec2> outline;
    struct RimCut {
      glm::vec2 start, axis;
      float length, width;
      std::vector<glm::vec3> chords;
    };
    std::vector<RimCut> rimCuts;
    std::vector<Span> spans;
    std::vector<Aabb> groups;
    FastNoiseLite noise;
    MountainField mountain;
    glm::mat2 toDomain{1};
    glm::vec2 planOrigin{0},sourceOrigin{0};
    glm::vec2 Domain(glm::vec2 p) const {
      return settings.domainLocked ? sourceOrigin+toDomain*(p-planOrigin) : p;
    }
    bool flat = true;
    float rim = 0;
    float strength = 1.f;
    float Top(glm::vec2 q) const;
    float Rock(glm::vec3 p) const;
    float Tread(glm::vec3 p) const;
  };

  explicit TerrainField(const Layout& layout);
  const std::vector<Form>& Forms() const { return forms_; }
  const Form* Find(uint32_t id) const;
  float Land(glm::vec3 p, uint32_t* owner = nullptr, SculptRead edits = {}) const;
  float SolidPaths(glm::vec3 p, uint32_t* owner = nullptr, SculptRead edits = {}) const;
  bool HasLandmass() const { return lands_ != 0; }
  bool HasSolidPaths() const { return solids_; }
  float Grade(glm::vec3 p, float rock, uint32_t* owner = nullptr, SculptRead edits = {}) const;
  float ReferenceHeight(glm::vec3 p, uint32_t support = 0) const;
  bool HasMaterials() const { return materials_; }
  static constexpr size_t spanGroupSize=12;
  static constexpr size_t maxPoints = 128;
  static constexpr size_t maxTotalPoints = 1024;
  static constexpr size_t maxForms = 64;

private:
  std::vector<Form> forms_;
  size_t lands_ = 0;
  bool solids_ = false;
  bool materials_ = false;
};

bool CanAddTerrainPoint(const Layout&, const Shape&);

// A press owns the original points until release. No vector element references
// survive the insert, and returning to the start restores even sparse overrides.
struct SurfacePathDrag {
  uint32_t shape = 0;
  int source = -1, copy = -1;
  std::vector<glm::vec3> points;
  std::vector<TrailOverride> overrides;

  bool duplicate = true;
  bool Begin(const Layout&, const Shape&, int index, bool duplicatePoint = true);
  int Move(Shape&, const ShapeFrame&, glm::vec3 local);
  int Restore(Shape&);
};

// Decide once on drop. Moving the supporting terrain never changes an authored path's mode.
Shape SurfacePathAt(glm::vec3 position, const TerrainField* terrain, bool hit, float voxelSize);
} // namespace cave::carver
