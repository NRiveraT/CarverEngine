#include "LandStore.h"
#include "Layout.h"
#include <engine/Paths.h>
#include <engine/core/Files.h>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>

namespace cave::carver::LandStore {
namespace {
namespace fs=std::filesystem;

using Map=std::shared_ptr<const LandMap>;
struct Entry { Map map; uint64_t used=0; };
struct Known { std::string text; uint64_t key=0; };
struct Read { fs::file_time_type time; Map map; };

std::mutex guard;
uint64_t uses=0;
std::map<uint64_t,Entry> finished;      // by the key of the plan
std::map<std::string,Map> previews, last; // by the name of the file
std::map<std::string,Read> files;
std::map<std::string,Known> keys;       // plans change rarely and are asked for often
constexpr size_t kept=4;                // about 9 MB each for 1024 x 1024 points

fs::path Full(const std::string& name) {
  const fs::path path(name);
  return path.is_absolute() ? path : ProjectRoot()/path;
}

uint64_t KeyOf(const MountainRelief& r) { // 0: no plan, or one with a mistake in it
  auto& known=keys[r.land];
  if (known.text!=r.plan || !known.key) {
    known.text=r.plan;
    known.key=0;
    if (!r.plan.empty()) try { known.key=PlanKey(r.plan); } catch (const std::invalid_argument&) {}
  }
  return known.key;
}

void Keep(uint64_t key,Map map) {
  finished[key]={std::move(map),++uses};
  while (finished.size()>kept) {
    auto oldest=finished.begin();
    for (auto i=finished.begin();i!=finished.end();++i) if (i->second.used<oldest->second.used) oldest=i;
    finished.erase(oldest);
  }
}

Map File(const std::string& name) { // nothing when it cannot be read
  std::error_code error;
  const auto path=Full(name);
  const auto time=fs::last_write_time(path,error);
  if (error) return {};
  auto& read=files[name];
  if (read.map && read.time==time) return read.map;
  auto file=land::LandFile::Read(path.string());
  const auto key=file.key;
  read={time,std::make_shared<LandMap>(std::move(file),key)};
  return read.map;
}

Map Exact(const MountainRelief& r,uint64_t key) {
  if (!key) return {};
  if (auto i=finished.find(key);i!=finished.end()) { i->second.used=++uses; return i->second.map; }
  try {
    if (auto map=File(r.land);map && map->file.key==key) { Keep(key,map); return map; }
  } catch (const std::runtime_error&) {} // made anew from the plan
  return {};
}
} // namespace

uint64_t PlanKey(const std::string& plan) { return land::Key(land::LandPlan::Read(plan)); }

std::shared_ptr<const LandMap> For(const MountainRelief& r) {
  std::lock_guard lock(guard);
  if (auto map=Exact(r,KeyOf(r))) return last[r.land]=map;
  if (auto i=previews.find(r.land);i!=previews.end()) return i->second;
  if (auto i=last.find(r.land);i!=last.end() && !r.plan.empty()) return i->second;
  try {
    if (auto map=File(r.land)) return last[r.land]=map;
  } catch (const std::runtime_error& e) { if (r.plan.empty()) throw std::invalid_argument(e.what()); }
  if (r.plan.empty()) throw std::invalid_argument("Cannot find the land file "+r.land+".");
  float size=512;
  try { size=land::LandPlan::Read(r.plan).size; } catch (const std::invalid_argument&) {}
  return LandMap::Flat(size);
}

std::shared_ptr<const LandMap> Finished(const MountainRelief& r) {
  std::lock_guard lock(guard);
  return Exact(r,KeyOf(r));
}

std::shared_ptr<const LandMap> Solved(const MountainRelief& r) {
  std::lock_guard lock(guard);
  if (r.plan.empty()) {
    try { if (auto map=File(r.land)) return map; }
    catch (const std::runtime_error& e) { throw std::invalid_argument(e.what()); }
    throw std::invalid_argument("Cannot find the land file "+r.land+".");
  }
  const auto key=KeyOf(r);
  if (!key) PlanKey(r.plan); // says what is wrong with the plan
  return Exact(r,key);
}

void Finish(const MountainRelief& r,Map map) {
  std::lock_guard lock(guard);
  previews.erase(r.land);
  last[r.land]=map;
  const auto key=map->file.key;
  Keep(key,std::move(map));
}
void Preview(const MountainRelief& r,Map map) {
  std::lock_guard lock(guard);
  previews[r.land]=std::move(map);
}
void EndPreview(const MountainRelief& r) {
  std::lock_guard lock(guard);
  previews.erase(r.land);
}

std::string TextFile(const MountainRelief& r) { return Full(r.land+".txt").string(); }

namespace {
// <folder>/<level>: so begin the names of the files of this level's mountains
std::string Start(const std::string& scenePath) {
  std::string level=fs::path(scenePath).filename().string();
  level=level.substr(0,level.find(".scene.json"));
  std::error_code error;
  auto folder=fs::relative(fs::path(scenePath).parent_path(),ProjectRoot(),error);
  if (error || folder.empty() || *folder.begin()=="..") folder=fs::path(scenePath).parent_path();
  return (folder/level).generic_string();
}
bool Fits(const std::string& start,const std::string& name) { // <level>.land or <level>.<number>.land
  if (!name.starts_with(start+".") || !name.ends_with(".land")) return false;
  const auto number=name.size()>start.size()+5 ? name.substr(start.size()+1,name.size()-start.size()-6) : "";
  return number.find_first_not_of("0123456789")==std::string::npos;
}
} // namespace

bool Beside(const std::string& scenePath,const std::string& land) { return Fits(Start(scenePath),land); }

bool Name(Layout& layout,const std::string& scenePath) {
  const std::string start=Start(scenePath);
  std::set<std::string> taken;
  const auto fits=[&](const std::string& name) { return Fits(start,name); };
  bool changed=false;
  for (int pass=0;pass<2;++pass) for (auto& s : layout.shapes) { // first those that keep their name
    auto& r=s.terrain.relief;
    if (r.plan.empty()) { if (!pass && !r.land.empty()) taken.insert(r.land); continue; }
    const bool good=fits(r.land);
    if (!pass) continue;
    if (good && taken.insert(r.land).second) continue;
    std::string name=start+".land";
    for (int i=2;taken.contains(name) || (std::any_of(layout.shapes.begin(),layout.shapes.end(),[&](const auto& o) { return &o!=&s && o.terrain.relief.land==name; }));++i)
      name=start+"."+std::to_string(i)+".land";
    std::lock_guard lock(guard);
    if (auto i=last.find(r.land);i!=last.end()) { auto map=i->second; last[name]=std::move(map); }
    r.land=name;
    taken.insert(name);
    changed=true;
  }
  return changed;
}

bool SaveText(const MountainRelief& r,std::string& error) {
  const auto path=TextFile(r);
  if (const auto old=ReadTextFile(path);old && *old==r.plan) return true;
  if (WriteFileAtomic(path,r.plan)) return true;
  error="Cannot write "+path+".";
  return false;
}

bool SaveLand(const MountainRelief& r,std::string& error) {
  const auto map=Finished(r);
  if (!map) return true;
  std::lock_guard lock(guard);
  Map there;
  try { there=File(r.land); } catch (const std::runtime_error&) {}
  if (there && there->file.key==map->file.key) return true;
  const auto path=Full(r.land);
  try { map->file.Write(path.string()); }
  catch (const std::runtime_error& e) { error=e.what(); return false; }
  std::error_code ignored;
  files[r.land]={fs::last_write_time(path,ignored),map};
  return true;
}

std::string ReadText(MountainRelief& r) {
  if (r.plan.empty() || r.land.empty()) return {};
  const auto path=TextFile(r);
  const auto text=ReadTextFile(path);
  if (!text || *text==r.plan) return {};
  try { PlanKey(*text); r.plan=*text; }
  catch (const std::invalid_argument& e) { return fs::path(path).filename().string()+", "+e.what()+" The mountain stays as it was saved."; }
  return {};
}

} // namespace cave::carver::LandStore
