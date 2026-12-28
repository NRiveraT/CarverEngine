#pragma once
// Turns the lines and values of a land into finished ground: rivers, slopes, loose rock and the maps they leave behind.
// Runs on the processor, gives the same bits on every x64 computer and with every number of threads.
#include "LandPlan.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace cave::land {

struct Land {
  int points = 0;
  float step = 1;                             // metres between two points
  float feature = 512;                        // width that holds one whole range
  std::vector<float> height;                  // metres
  std::vector<float> flow;                    // area that drains through the point, m2
  std::vector<float> loose;                   // thickness of rock and soil that came to rest here, metres
  std::vector<float> wear;                    // how far the point lies below its surroundings, metres
  std::vector<float> stream;                  // height above the nearest stream, metres
  std::vector<float> road;                    // 1 on a road or path, 0 beside it
  uint64_t Hash() const;
};

// What a real mountain obeys, measured on the finished land.
struct Check {
  double cut = 0, settled = 0, left = 0;      // m3 of rock: broken or cut, lying on the land, carried over its border
  double missing = 0;                         // share of the cut rock that is unaccounted for
  float steepScree = 0;                       // share of the loose rock that is steeper than 38 degrees
  size_t pits = 0, uphill = 0;                // points without a way out (a flat or a road may be level), river steps that go up
  float concavity = 0;                        // how fast rivers get flatter downstream, 0.3 to 0.7 in nature
  float crestMean = 0, crestWorst = 0;        // metres between the drawn and the finished crest
  float highest = 0;
  double seconds = 0;
  std::vector<std::string> Problems() const;  // plain sentences, empty when all is well
  std::string Report() const;
};

struct Progress {
  std::atomic<float> done{0};                 // 0..1
  std::atomic<const char*> step{"Starting"};
  std::atomic<bool> cancel{false};
};

struct SolveOptions {
  int threads = 0;                            // 0: all but two
  bool plain = false;                         // leave AVX2 alone (for the test that both paths agree)
  bool background = false;                    // give way to everything else that runs on the computer
  Progress* progress = nullptr;
  std::function<void(const char* step, const Land&)> show;  // the land on its way, heights and loose rock only
};

struct Solved { Land land; Check check; };

// Empty when it was cancelled.
std::optional<Solved> Solve(const LandPlan& plan, const SolveOptions& options = {});

}  // namespace cave::land
