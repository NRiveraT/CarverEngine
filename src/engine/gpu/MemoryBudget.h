#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>

namespace cave {

// DXGI reports the calling process, not adapter-wide usage. On UMA the
// local segment is system RAM. Do not label it dedicated VRAM.
class MemoryBudget {
public:
  struct Segment { uint64_t used = 0, budget = 0; };
  static constexpr uint64_t MiB = 1024ull * 1024;
  static constexpr uint64_t automatedGrowth = 384 * MiB; // an automated run stops above this
  bool Init(const char* deviceName, bool automated);
  bool Sample(bool force = false);
  // Optional caches must decline before making a charge under pressure. "spare" is
  // what has to stay free after it.
  bool FitsOptional(uint64_t bytes,uint64_t spare=0) const {
    if(!available_ || !failure_.empty() || bytes>256*MiB) return false;
    const auto fits=[](uint64_t more,uint64_t used,uint64_t limit) {return used<limit && more<=limit-used;};
    if(automated_ && !fits(bytes+spare,local.used+shared.used+reserved_,initial_+automatedGrowth)) return false;
    return fits(bytes+spare,local.used+reserved_,local.budget-local.budget/10);
  }
  bool Allow(uint64_t bytes);
  bool Available() const { return available_; }
  const std::string& Failure() const { return failure_; }
  Segment local, shared;
  std::array<float, 120> localHistory{}, sharedHistory{};
  int cursor = 0;
  unsigned liveBuffers = 0;
  uint64_t buffersCreated = 0;
private:
  struct Adapter;
  std::shared_ptr<Adapter> adapter_;
  bool automated_ = false, available_ = false;
  uint64_t nextSample_ = 0, initial_ = 0, reserved_ = 0;
  bool baseline_ = false;
  std::string failure_;
  bool Stop(const char* message);
};

}  // namespace cave
