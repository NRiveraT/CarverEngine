#pragma once
#include <cstdint>
#include <cmath>
#include <fstream>
#include <string>

namespace cave::bakefile {
// The scene loader can recover old authoring settings from this header.
// Only the lighting worker can validate geometry, payload and checksum.
constexpr uint64_t legacy=0x43415256544c0013ull;
constexpr uint64_t curved=0x43415256544c0014ull;
constexpr uint64_t layered=0x43415256544c0016ull;
constexpr uint64_t sheets=0x43415256544c0017ull;
constexpr uint64_t filtered=0x43415256544c0018ull;
constexpr uint64_t mapped=0x43415256544c0019ull;
constexpr uint64_t precise=0x43415256544c001aull;
constexpr uint64_t curves=0x43415256544c001bull;
constexpr uint64_t brushes=0x43415256544c001cull;
constexpr uint64_t walls=0x43415256544c001dull;
constexpr uint64_t contact=0x43415256544c001eull;
constexpr uint64_t guided=0x43415256544c001full;
constexpr uint64_t continuous=0x43415256544c0020ull;
constexpr uint64_t wideTerrain=0x43415256544c0021ull;
constexpr uint64_t current=wideTerrain;
struct Header {
  uint64_t version,key,digest;
  uint32_t count,pages,conflicts,complete;
  float spacing;
  uint32_t paths,depth,reserved;
};
static_assert(sizeof(Header)==56);
inline bool ReadHeader(const std::string& path, Header& h)
{
  std::ifstream in(path,std::ios::binary|std::ios::ate);
  if(!in) return false;
  const auto size=in.tellg();
  in.seekg(0);
  if(!in.read(reinterpret_cast<char*>(&h),sizeof(h)) ||
     (h.version!=current && h.version!=continuous && h.version!=guided && h.version!=contact && h.version!=walls && h.version!=brushes && h.version!=curves && h.version!=precise && h.version!=mapped && h.version!=filtered && h.version!=sheets && h.version!=layered && h.version!=curved && h.version!=legacy) || h.complete!=1 ||
     !h.pages || h.pages>8640 || !h.count || h.count>64*h.pages ||
     !(h.spacing>=.04999f && h.spacing<=10.f) || !h.paths || h.paths>4096 ||
     !h.depth || h.depth>12) return false;
  const size_t expected=sizeof(Header)+16ull*h.count+4ull*120*120*(8+3*((h.pages+143)/144));
  return size==std::streamoff(expected);
}
} // namespace cave::bakefile
