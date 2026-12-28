#pragma once
// Solves the mountains of a level in the background, one after the other. The editor calls Update every frame. When a plan has
// changed, by a slider, by Undo or by an edit of its text file, the rock follows as soon as the new land is there.
#include "LandMap.h"
#include <land/LandSolver.h>
#include <chrono>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

namespace cave::carver {

struct Layout;
struct MountainRelief;

class LandWork {
public:
  LandWork()=default;
  LandWork(const LandWork&)=delete;
  LandWork& operator=(const LandWork&)=delete;
  ~LandWork();

  // hold: something is being dragged, so do not start yet. True when the rock has to be made again.
  bool Update(Layout&,bool hold);
  // Stops the solver. The mountain stays as it looks now until its plan changes or Resume is called.
  void Cancel();
  void Resume() { stopped_=0; }
  bool Busy() const { return job_!=nullptr || waiting_; }

  struct Status {
    enum { Done, Waiting, Running, Stopped, Broken } state=Done;
    float done=0;          // 0..1 while running
    std::string text;      // the step, or what is wrong
  };
  Status Of(const MountainRelief&) const;
  // What was measured on the finished land, when it was solved in this session
  const land::Check* Measured(const MountainRelief&) const;
  std::string message;     // news about a text file, for the status bar. The reader clears it

private:
  struct Job {
    uint64_t key=0;
    std::string land, plan;
    land::Progress progress;
    std::mutex lock;
    std::shared_ptr<const LandMap> preview;
    std::optional<land::Check> check;
    std::future<std::shared_ptr<const LandMap>> result;
  };
  struct Text { std::filesystem::file_time_type time{}; bool seen=false; };
  void Start(const MountainRelief&,uint64_t key,bool fresh);
  bool ReadTexts(Layout&);

  std::unique_ptr<Job> job_;
  bool waiting_=false;
  uint64_t stopped_=0;
  std::map<uint64_t,land::Check> checks_;
  std::map<std::string,Text> texts_;
  std::chrono::steady_clock::time_point looked_{};
};

} // namespace cave::carver
