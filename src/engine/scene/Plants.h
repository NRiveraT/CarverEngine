#pragma once
// What grows on a land: a preset from the table below and the few sliders on top of it. Saved with
// the land, or with the level for all land that does not say otherwise. Where each plant stands
// follows from the finished ground (carver/PlantPlaces.h), how many are drawn from the computer
// (RenderQuality::plants).
#include <engine/reflect/Reflect.h>
#include <engine/scene/Types.h>

#include <glm/glm.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string>
#include <string_view>

namespace cave {

// The numbers that make one kind of ground cover. A natural and a drawn style differ in nothing else.
struct PlantLook {
  // Colours are the share of light a leaf sends back. Older and younger ones follow from "green".
  glm::vec3 green{.104f,.186f,.043f},straw{.33f,.25f,.105f};
  glm::vec3 soil{.070f,.050f,.032f}; // between the stems
  float bare=.35f;         // how much the land's own material shows there
  float litter=0;          // fallen leaves on it
  float amount=1;          // 1 just hides the ground
  float height=.34f;       // metres, of the usual blade
  float width=.0075f;      // metres
  float droop=1;           // how far blades lean by themselves
  float sway=1;            // how far the wind bends them
  float wild=.5f;          // 0 a lawn, 1 tufts and patches of very different height
  float dry=.5f;           // share of straw
  float stalks=.028f;      // share of seed heads
  float herbs=.15f;        // broad leaves near the ground, 1 closes it
  float herbSize=.09f;     // metres, one leaf
  glm::vec3 herb{.060f,.130f,.036f};
  float flowers=.7f;       // 0 none to 1
  struct Flower {
    enum Shape {Daisy,Buttercup,Cornflower}; // many flat petals, five in a cup, ragged
    glm::vec3 colour{.7f};
    int shape=Daisy;
    bool operator==(const Flower&) const = default;
  };
  std::array<Flower,3> flower{{{{.72f,.71f,.66f},Flower::Daisy},{{.72f,.47f,.018f},Flower::Buttercup},{{.20f,.17f,.58f},Flower::Cornflower}}};
  float flowerSize=1;
  // The rules: where the ground suits them.
  glm::vec2 slope{34,48};  // degrees, full growth up to the first and none beyond the second
  float edge=.35f;         // metres from a free edge where they are half as tall
  float trees=.35f;        // share of the places kept for trees
  bool operator==(const PlantLook&) const = default;
};

struct PlantPreset {
  const char* name;
  const char* hint;
  PlantLook look;
};

inline std::span<const PlantPreset> PlantPresets() {
  using F=PlantLook::Flower;
  static const std::array presets{
    PlantPreset{"Meadow","Knee-high grass with daisies, buttercups and cornflowers",{}},
    PlantPreset{"Dry steppe","Sparse golden bunches of grass on bare earth",{
      .green={.150f,.140f,.052f},.straw={.40f,.29f,.125f},.soil={.150f,.104f,.062f},.bare=.6f,
      .amount=.42f,.height=.40f,.width=.0062f,.droop=1.25f,.sway=1.15f,.wild=1.f,.dry=1.f,.stalks=.10f,
      .herbs=.05f,.herbSize=.07f,.herb={.115f,.125f,.060f},.flowers=.16f,
      .flower={{{{.62f,.42f,.06f},F::Buttercup},{{.40f,.20f,.42f},F::Cornflower},{{.66f,.60f,.42f},F::Daisy}}},.flowerSize=.8f,
      .slope={38,54},.edge=.2f,.trees=.05f}},
    PlantPreset{"Forest floor","Broad leaves, thin grass and white anemones on fallen leaves",{
      .green={.050f,.105f,.030f},.straw={.20f,.135f,.062f},.soil={.060f,.038f,.022f},.bare=.15f,.litter=1,
      .amount=.24f,.height=.24f,.width=.0070f,.droop=1.5f,.sway=.6f,.wild=1.f,.dry=.25f,.stalks=.01f,
      .herbs=1.f,.herbSize=.115f,.herb={.044f,.112f,.030f},.flowers=.30f,
      .flower={{{{.74f,.74f,.72f},F::Daisy},{{.42f,.34f,.66f},F::Cornflower},{{.70f,.66f,.30f},F::Buttercup}}},.flowerSize=.95f,
      .slope={36,50},.edge=.6f,.trees=1.f}},
    PlantPreset{"Alpine","Short turf full of small blue, white and pink flowers",{
      .green={.088f,.128f,.046f},.straw={.29f,.23f,.115f},.soil={.095f,.080f,.062f},.bare=.6f,
      .amount=.80f,.height=.115f,.width=.0046f,.droop=.9f,.sway=.55f,.wild=.75f,.dry=.45f,.stalks=.02f,
      .herbs=.40f,.herbSize=.042f,.herb={.066f,.118f,.046f},.flowers=1.f,
      .flower={{{{.055f,.10f,.62f},F::Cornflower},{{.74f,.74f,.70f},F::Daisy},{{.62f,.17f,.36f},F::Buttercup}}},.flowerSize=.72f,
      .slope={42,56},.edge=.1f,.trees=.04f}},
    PlantPreset{"Lawn","Short, even and dense, for parks and courtyards",{
      .green={.070f,.150f,.034f},.straw={.26f,.24f,.09f},.soil={.060f,.046f,.030f},.bare=.25f,
      .amount=1.15f,.height=.085f,.width=.0046f,.droop=.55f,.sway=.3f,.wild=.05f,.dry=.08f,.stalks=0,
      .herbs=.10f,.herbSize=.030f,.herb={.060f,.145f,.036f},.flowers=.10f,.flowerSize=.6f,
      .slope={38,52},.edge=.05f,.trees=.2f}},
    PlantPreset{"Stylised","Few, wide and calm blades in one clear green",{
      .green={.105f,.250f,.040f},.straw={.36f,.40f,.075f},.soil={.060f,.115f,.030f},.bare=.1f,
      .amount=1.05f,.height=.36f,.width=.024f,.droop=.7f,.sway=.5f,.wild=.22f,.dry=.06f,.stalks=0,
      .herbs=0,.flowers=.40f,
      .flower={{{{.80f,.78f,.72f},F::Daisy},{{.82f,.52f,.03f},F::Buttercup},{{.78f,.24f,.34f},F::Buttercup}}},.flowerSize=1.7f,
      .slope={36,50},.edge=.1f,.trees=.3f}},
  };
  return presets;
}

struct PlantCover {
  std::string preset;      // empty: a land follows the level, a level grows nothing. "None", or a name above
  // On top of the preset, 1 leaves it as it is.
  float amount=1,height=1,flowers=1;
  float wild=0,dry=0;      // added, -1 to 1: lawn to wild, fresh to dry
  float steepest=0;        // degrees where the last plant stands, 0 as the preset
  glm::vec2 heights{-10000,10000}; // metres above the level's zero that plants keep to
  int seed=1;              // another pattern
  int rules=1;             // version of the rules, so that a level keeps its plants when they improve
  bool operator==(const PlantCover&) const = default;

  static const PlantPreset* Find(std::string_view name) {
    for (const auto& p:PlantPresets()) if (name==p.name) return &p;
    return nullptr;
  }
  bool Grows() const {return Find(preset)!=nullptr && amount>0;}
  PlantLook Look() const {
    const auto* from=Find(preset);
    if (!from) return {};
    auto l=from->look;
    const auto share=[](float v,float most) {return std::isfinite(v) ? std::clamp(v,0.f,most) : 1.f;};
    l.amount*=share(amount,3);
    l.herbs=std::min(l.herbs*share(amount,3),1.5f);
    l.height=std::clamp(l.height*std::max(share(height,4),.15f),.03f,1.6f);
    l.herbSize*=std::sqrt(std::max(share(height,4),.15f));
    l.flowers=std::clamp(l.flowers*share(flowers,3),0.f,1.5f);
    l.wild=std::clamp(l.wild+wild,0.f,1.f);
    l.dry=std::clamp(l.dry+dry,0.f,1.f);
    // Late in the year the green itself gets browner, not only the number of dry stems.
    const float late=std::clamp(dry,-1.f,1.f);
    l.green=glm::mix(l.green,late>0 ? l.straw*.62f : l.green*glm::vec3(.72f,1.04f,.88f),std::abs(late)*.6f);
    if (steepest>0) l.slope={std::max(steepest-14.f,0.f),std::clamp(steepest,1.f,80.f)};
    return l;
  }
};
BOOST_DESCRIBE_STRUCT(PlantCover, (), (preset,amount,height,flowers,wild,dry,steepest,heights,seed,rules))

// The level's own share: what grows on land that follows it, and the one wind for all plants.
struct PlantSettings {
  PlantCover cover;
  float windDeg=62;        // where it blows to, 0 is +z and 90 is +x, as for water
  float windSpeed=2.6f;    // metres per second
  float gusts=.6f;         // 0 steady to 1
  glm::vec2 Wind() const {
    const float a=glm::radians(windDeg);
    return std::clamp(windSpeed,0.f,30.f)*glm::vec2(std::sin(a),std::cos(a));
  }
};
BOOST_DESCRIBE_STRUCT(PlantSettings, (), (cover,windDeg,windSpeed,gusts))

}  // namespace cave
