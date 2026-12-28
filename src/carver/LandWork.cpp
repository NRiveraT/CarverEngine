#include "LandWork.h"
#include "LandStore.h"
#include "Layout.h"
#include <engine/core/Files.h>
#include <filesystem>
#include <stdexcept>

namespace cave::carver {
namespace {
uint64_t KeyOf(const MountainRelief& r,std::string* wrong=nullptr) {
  if (!r.enabled || r.land.empty() || r.plan.empty()) return 0;
  try { return LandStore::PlanKey(r.plan); }
  catch (const std::invalid_argument& e) { if (wrong) *wrong=e.what(); return 0; }
}
} // namespace

LandWork::~LandWork() { if (job_) { job_->progress.cancel=true; job_->result.wait(); } }

void LandWork::Cancel() {
  if (!job_) return;
  stopped_=job_->key;
  job_->progress.cancel=true;
}

void LandWork::Start(const MountainRelief& r,uint64_t key,bool fresh) {
  job_=std::make_unique<Job>();
  auto* job=job_.get();
  job->key=key;
  job->land=r.land;
  job->plan=r.plan;
  job->result=std::async(std::launch::async,[job,fresh]() -> std::shared_ptr<const LandMap> {
    const auto plan=land::LandPlan::Read(job->plan);
    land::SolveOptions options;
    options.progress=&job->progress;
    options.background=true;
    uint64_t stage=0;
    options.show=[&](const char* step,const land::Land& land) {
      ++stage;
      // A new mountain grows before your eyes. An old one stays as it is until the first complete land is there.
      if (!fresh && stage<5) return;
      auto map=std::make_shared<LandMap>(land::LandFile(land,0),(job->key^stage*0x9e3779b97f4a7c15ull)|1);
      std::lock_guard lock(job->lock);
      job->preview=std::move(map);
      (void)step;
    };
    auto solved=land::Solve(plan,options);
    if (!solved) return nullptr;
    job->check=solved->check;
    return std::make_shared<LandMap>(land::LandFile(solved->land,job->key),job->key);
  });
}

// A text file that was changed by somebody else is read again. What cannot be read changes nothing.
bool LandWork::ReadTexts(Layout& layout) {
  const auto now=std::chrono::steady_clock::now();
  if (now-looked_<std::chrono::milliseconds(300)) return false;
  looked_=now;
  bool changed=false;
  for (auto& s : layout.shapes) {
    auto& r=s.terrain.relief;
    if (r.plan.empty() || r.land.empty()) continue;
    auto& text=texts_[r.land];
    const auto path=LandStore::TextFile(r);
    std::error_code error;
    const auto time=std::filesystem::last_write_time(path,error);
    if (error) continue;
    const bool first=!text.seen;
    if (!first && text.time==time) continue;
    text={time,true};
    if (first) continue; // the level was just opened with this text
    const auto read=ReadTextFile(path);
    if (!read || *read==r.plan) continue;
    const auto name=std::filesystem::path(path).filename().string();
    try {
      LandStore::PlanKey(*read);
      r.plan=*read;
      changed=true;
      message="Read "+name+" again.";
    } catch (const std::invalid_argument& e) { message=name+", "+e.what()+" The mountain stays as it was."; }
  }
  return changed;
}

bool LandWork::Update(Layout& layout,bool hold) {
  bool rebuild=false;
  if (!hold) ReadTexts(layout);
  if (job_) {
    MountainRelief r;
    r.enabled=true; r.land=job_->land; r.plan=job_->plan;
    const bool wanted=std::any_of(layout.shapes.begin(),layout.shapes.end(),[&](const auto& s) { return KeyOf(s.terrain.relief)==job_->key; });
    if (!wanted) job_->progress.cancel=true;
    std::shared_ptr<const LandMap> preview;
    { std::lock_guard lock(job_->lock); preview=std::move(job_->preview); }
    if (preview && !job_->progress.cancel) { LandStore::Preview(r,std::move(preview)); rebuild=true; }
    if (job_->result.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
      try {
        if (auto map=job_->result.get()) {
          LandStore::Finish(r,std::move(map));
          checks_[job_->key]=*job_->check;
          // The land of a saved text goes to the disk at once. The editor saves the others together with the level.
          std::string error;
          if (const auto text=ReadTextFile(LandStore::TextFile(r)); text && *text==r.plan && !LandStore::SaveLand(r,error)) message=error;
        }
      } catch (const std::exception& e) { stopped_=job_->key; message=std::string("The mountain could not be made. ")+e.what(); }
      job_.reset();
      rebuild=true;
    }
  }
  waiting_=false;
  for (const auto& s : layout.shapes) {
    const auto& r=s.terrain.relief;
    const auto key=KeyOf(r);
    if (!key || key==stopped_ || (job_ && job_->key==key) || LandStore::Finished(r)) continue;
    waiting_=true;
    if (job_ || hold) continue;
    Start(r,key,LandStore::For(r)->file.points<256);
    waiting_=false;
  }
  return rebuild;
}

LandWork::Status LandWork::Of(const MountainRelief& r) const {
  std::string wrong;
  const auto key=KeyOf(r,&wrong);
  if (!wrong.empty()) return {Status::Broken,0,wrong};
  if (job_ && job_->key==key && !job_->progress.cancel) return {Status::Running,job_->progress.done,job_->progress.step.load()};
  if (LandStore::Finished(r)) return {};
  if (key==stopped_) return {Status::Stopped,0,"Stopped"};
  return {Status::Waiting,0,"Waiting"};
}

const land::Check* LandWork::Measured(const MountainRelief& r) const {
  const auto i=checks_.find(KeyOf(r));
  return i==checks_.end() ? nullptr : &i->second;
}

} // namespace cave::carver
