#include "BakePages.h"
#include <filesystem>
#include <random>
#include <stdexcept>

namespace cave::carver {
namespace {
FILE* Scratch()
{
#ifdef _WIN32
  const auto directory=std::filesystem::temp_directory_path();
  std::random_device random;
  for(int retry=0;retry<8;++retry) {
    const auto name=directory/("CarverBake-"+std::to_string(random())+".tmp");
    FILE* f=nullptr;
    // Exclusive creation and delete on close, including worker failure.
    if(!_wfopen_s(&f,name.c_str(),L"w+bxD")) return f;
  }
  return nullptr;
#else
  return std::tmpfile();
#endif
}

uint64_t Check(const BakePage& page)
{
  auto* p=reinterpret_cast<const uint8_t*>(page.faces.data());
  uint64_t h=14695981039346656037ull;
  for(size_t i=0;i<page.faces.size()*sizeof(BakeFace);++i) h=(h^p[i])*1099511628211ull;
  return h;
}
}

void BakePages::Allocate(BakeCounts& p,BakeLimits limits)
{
  const auto ram=std::min(limits.resident,BakeLimits{}.resident);
  const auto disk=std::min(limits.disk,BakeLimits{}.disk);
  if(p.metadata>ram) throw std::length_error("Bake instance and hierarchy budget exceeded");
  const auto available=ram-p.metadata;
  const auto working=Cost(p.unique);
  p.resident=p.metadata+working;
  if(working>available) {
    slots=std::min<uint64_t>(p.pages,available/Cost(capacity));
    if(!slots) throw std::length_error("Bake memory cannot fit a geometry page");
    p.resident=p.metadata+slots*Cost(capacity);
    p.disk=p.unique*sizeof(BakeFace);
    if(p.disk>disk) throw std::length_error("Bake temporary geometry exceeds disk budget");
    file.reset(Scratch());
    if(!file) throw std::runtime_error("Cannot create temporary bake cache");
  }
  entries.reserve(p.pages);
}

void BakePages::Append(BakePage&& page)
{
  auto& e=entries.emplace_back();
  e.count=uint32_t(page.faces.size());
  if(!file) {
    e.page=std::make_unique<BakePage>(std::move(page));
    return;
  }
  e.offset=std::ftell(file.get());
  e.checksum=Check(page);
  if(e.offset<0 || std::fwrite(page.faces.data(),sizeof(BakeFace),e.count,file.get())!=e.count)
    throw std::runtime_error("Bake scratch write failed. Check free disk space.");
}

bool BakePages::Prepare(const std::atomic<bool>* cancel)
{
  if(ready) return true;
  if(file && std::fflush(file.get())) throw std::runtime_error("Bake scratch flush failed");
  for(auto& e:entries) {
    if(cancel && cancel->load()) return false;
    if(e.page) e.page->Build();
  }
  ready=true;
  return true;
}

const BakePage& BakePages::Get(uint32_t index) const
{
  const auto& e=entries[index];
  if(!file) return *e.page;
  ++clock;
  if(index==newest) return *e.page;
  // Intrusive LRU links keep cache hits and evictions allocation-free.
  auto unlink=[&](uint32_t id) {
    const auto& entry=entries[id];
    if(entry.previous!=UINT32_MAX) entries[entry.previous].next=entry.next;
    else oldest=entry.next;
    if(entry.next!=UINT32_MAX) entries[entry.next].previous=entry.previous;
    else newest=entry.previous;
  };
  if(!e.page) {
    // Abort a pathological random-access bake rather than thrashing the disk.
    if(++misses>entries.size()*4+8192 && misses*2>clock)
      throw std::runtime_error("Bake geometry cache budget exhausted by repeated page misses");
    if(loaded==slots) {
      entries[oldest].page.reset();
      unlink(oldest);
    } else ++loaded;
    auto page=std::make_unique<BakePage>();
    page->faces.resize(e.count);
    if(std::fseek(file.get(),e.offset,SEEK_SET) ||
       std::fread(page->faces.data(),sizeof(BakeFace),e.count,file.get())!=e.count ||
       Check(*page)!=e.checksum) throw std::runtime_error("Bake geometry page missing or damaged");
    if(ready) page->Build();
    e.page=std::move(page);
  } else unlink(index);
  e.previous=newest;
  e.next=UINT32_MAX;
  if(newest!=UINT32_MAX) entries[newest].next=index;
  else oldest=index;
  newest=index;
  return *e.page;
}
} // namespace cave::carver
