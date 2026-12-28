#pragma once
// Draws the clusters of a frame. Every view asks each cluster whether it is drawn, packs the
// commands of those that are, and submits them with one indirect call for each list.
// ClusterTree.h explains what clusters are, shaders/clusters.hlsli holds the rule.
#include "Gpu.h"
#include "RangeHeap.h"
#include <engine/scene/ClusterTree.h>
#include <glm/glm.hpp>
#include <span>
#include <unordered_map>

namespace cave {
// Who looks, and how large things appear to it. Works for a perspective and a flat view.
struct ClusterView {
  glm::mat4 vp{1};
  glm::vec4 eye{0}; // w is 0 without perspective
  glm::vec2 size{0};
  float scale=0;    // pixels a metre covers, one metre away where there is perspective
  static ClusterView From(const glm::mat4& vp,glm::vec2 size);
};
struct ClusterScene {
  // Both as in shaders/clusters.hlsli.
  struct Work {uint32_t slot=0,row=0,count=0,index=0;};
  struct List {uint32_t work=0,works=0,command=0,room=0;};
  static constexpr unsigned workRows=32,listWorks=64;
  // Lists that share buffers and every decision a pass has to make.
  struct Batch {
    unsigned item=0; // for its buffers
    List list;
    bool fixed=false,casts=false,solid=false,shell=false;
    glm::vec3 lo{0},hi{0};
    unsigned colour=0,colours=0; // its part of "colour"
  };
  struct Colour {unsigned item=0; List list;}; // one material of a batch
  enum : uint32_t {Hidden=1,Near=2,Shadow=4}; // cluster_cull.hlsl
  static constexpr uint32_t nothing=UINT32_MAX;

  // What the frame draws, set by Renderer. Lists refer to works, works to scene records.
  std::vector<Work> works;
  std::vector<unsigned> owners; // the draw item of every work
  std::vector<uint32_t> rooms;  // how many commands every work adds to its lists
  std::vector<Batch> batches;
  std::vector<Colour> colours;
  std::shared_ptr<const ClusterForest> forest;
  unsigned rowsShown=0;
  bool active=false; // this frame draws clusters
  bool failed=false;

  bool Init(Gpu& gpu);
  void Release(Gpu& gpu);
  // Room for these sets and lists, or false where memory is short. Then the frame has to
  // draw its items whole. Sets that no frame named for a while give their rows back.
  struct Demand {std::vector<std::shared_ptr<const ClusterSet>> sets; size_t works=0,commands=0;};
  bool Fit(Gpu& gpu,const Demand& demand,unsigned views);
  uint32_t Rows(uint64_t set) const {return entries_.at(set).first;}
  // The sets this frame draws completely. Rock is displaced around the eye, so it also needs
  // its bounds in the world. The groups of the forest follow from that.
  struct Shown {uint64_t set=0; bool rock=false; glm::vec3 lo{1e30f},hi{-1e30f}; bool near=false;};
  std::vector<Shown> shown;
  template<class Near> void Mark(Near&& near) {
    bool changed=marked_!=forest || markedRound_!=round_;
    for(auto& s:shown) {
      const bool now=s.rock && near(s.lo,s.hi);
      changed|=now!=s.near;
      s.near=now;
    }
    if(changed) MarkRows();
  }
  // Cuts the batches where the material changes.
  template<class Same> void SplitColours(Same&& same) {
    colours.clear();
    for(auto& b:batches) {
      b.colour=unsigned(colours.size());
      uint32_t command=b.list.command;
      for(uint32_t w=b.list.work;w<b.list.work+b.list.works;++w) {
        if(w==b.list.work || !same(colours.back().item,owners[w])) colours.push_back({owners[w],{w,0,command,0}});
        auto& list=colours.back().list;
        ++list.works;
        list.room+=rooms[w];
        command+=rooms[w];
      }
      b.colours=unsigned(colours.size())-b.colour;
    }
    listsDirty_=true;
  }
  bool Upload(Gpu& gpu,SDL_GPUCommandBuffer* cmd);
  struct Targets {SDL_GPUBuffer *scene,*depth,*totals;};
  // Decides for one view and packs its commands by batch, or by material.
  bool Cull(SDL_GPUCommandBuffer* cmd,const Targets& with,const ClusterView& from,float pixels,unsigned view,uint32_t flags,bool byColour,uint32_t total);
  void Draw(SDL_GPURenderPass* pass,unsigned view,unsigned batch) const;
  void DrawColour(SDL_GPURenderPass* pass,unsigned colour) const;
  unsigned Views() const {return views_;}
  size_t Bytes() const {return bytes_;}

private:
  void MarkRows();
  struct Entry {uint32_t first=0,count=0; uint64_t used=0; bool plain=false; std::shared_ptr<const ClusterSet> set;};
  std::unordered_map<uint64_t,Entry> entries_;
  RangeHeap heap_;
  std::vector<ClusterRow> mirror_;        // the rows as the GPU has them, or will after Upload
  std::vector<std::pair<uint32_t,uint32_t>> dirty_;
  SDL_GPUComputePipeline *cull_=nullptr,*pack_=nullptr;
  SDL_GPUBuffer *rows_=nullptr,*lists_=nullptr,*works_=nullptr,*masks_=nullptr,*commands_=nullptr,*counts_=nullptr;
  uint32_t rowRoom_=0,workRoom_=0,commandRoom_=0,listRoom_=0;
  unsigned views_=0;
  size_t bytes_=0;
  uint64_t round_=0;
  bool listsDirty_=true,counted_=false;
  std::shared_ptr<const ClusterForest> marked_;
  uint64_t markedRound_=0;
  std::vector<uint8_t> present_;
  std::vector<uint32_t> state_;
  uint32_t CountAt(unsigned view) const {return view*uint32_t(listRoom_);}
};
} // namespace cave
