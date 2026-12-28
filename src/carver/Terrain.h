#pragma once

#include <carver/Shapes.h>
#include <carver/SculptStack.h>
#include <carver/MountainField.h>
#include <carver/Near.h>
#include <carver/RockSet.h>
#include <FastNoiseLite.h>

namespace cave::carver {

// What a terrain shape contributes to the rock, for keys: no name, no sculpt strokes, no plants, and for a solved mountain the id of its land.
json TerrainSource(const Shape&,uint64_t land=0);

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
    float join = 0; // how softly it flows into what was placed before it
    float edge = -1; // one radius for every edge of this rock, 0 is razor sharp. Negative: an older level, see kEdgesUnset
    // Where a wall stands at a point of the plan, in metres outside the drawn outline. Straight walls stay straight
    // however far they lean out, and a corner keeps the same arc over its whole height.
    float Walls(glm::vec2 p) const;
    float Outside(glm::vec2 p) const; // the same for older rock, where the distance around a corner is a circle
    float mitre = 1; // how much farther out leaning walls meet at the sharpest corner
    float side = 1; // which way round the outline runs
    // The outline as one nested expression of its sides (Dobkin, Guibas, Hershberger, Snoeyink 1988). At an outer corner the
    // smaller of two distances counts, at an inner corner the larger. Every side appears once.
    struct Wall { glm::vec2 out; float at; };
    struct Turn { float soft, sign; glm::vec2 axis; float from; float soft2; }; // soft: see Rounded
    std::vector<Wall> walls;
    std::vector<Turn> turns;
    std::vector<int> nest; // postfix: a side, or -1 minus a turn
    float bend = 0;        // the radius in use, at most what fits into the outline
    float most = 0;        // the largest radius that fits: the rock is a boulder then
    // Its walls broken into blocks. They keep their place in the rock when it is moved, turned or stretched.
    RockBlocks blocks;
    glm::mat2 toBlocks{1}, fromBlocks{1};
    glm::vec2 blocksAt{0};
    void Nest();
    float Rock(glm::vec3 p, float* height = nullptr) const;
    float Tread(glm::vec3 p) const;
  };

  explicit TerrainField(const Layout& layout);
  const std::vector<Form>& Forms() const { return forms_; }
  const Form* Find(uint32_t id) const;
  // How much of the surface at a point belongs to each land: the weights their shapes are joined with.
  struct Share { const Form* form; float weight; };
  float Land(glm::vec3 p, uint32_t* owner = nullptr, SculptRead edits = {}, std::vector<Share>* shares = nullptr) const;
  bool Joins() const { return joins_; }
  float SolidPaths(glm::vec3 p, uint32_t* owner = nullptr, SculptRead edits = {}) const;
  void Pick(Near& near, float reach, const Near* within, const SculptStack& edits) const;
  bool HasLandmass() const { return lands_ != 0; }
  bool HasSolidPaths() const { return solids_; }
  float Grade(glm::vec3 p, float rock, uint32_t* owner = nullptr, SculptRead edits = {}) const;
  float ReferenceHeight(glm::vec3 p, uint32_t support = 0) const;
  bool HasMaterials() const { return materials_; }
  static constexpr size_t spanGroupSize=12;
  static constexpr size_t maxPoints = 128;
  static constexpr size_t maxTotalPoints = 1<<20;
  static constexpr size_t maxForms = 1<<16;
  // Geometry accepted by the terrain builder, shared with numeric entry and
  // drag previews. These are independent of render quality and mesh budgets.
  static constexpr float minDepth = .25f, maxDepth = 256.f;
  static constexpr float minGap = .01f, worldLimit = 100000.f;
  static constexpr float minPlanDeterminant = .0001f;
  static bool ValidScale(glm::vec3 scale) {
    return glm::all(glm::greaterThanEqual(scale,glm::vec3(.00001f))) &&
           glm::all(glm::lessThanEqual(scale,glm::vec3(1.e5f)));
  }
  static bool ValidTangent(glm::vec3 offset) {
    return glm::all(glm::lessThanEqual(glm::abs(offset),glm::vec3(512.f)));
  }

private:
  std::vector<Form> forms_;
  size_t lands_ = 0;
  bool solids_ = false;
  bool materials_ = false;
  bool joins_ = false; // some land flows into the land before it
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
