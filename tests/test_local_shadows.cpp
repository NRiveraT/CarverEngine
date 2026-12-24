#include <doctest/doctest.h>
#include <engine/gpu/LocalShadows.h>
#include <engine/gpu/Renderer.h>
#include <engine/gpu/DrawBatch.h>
#include <engine/gpu/StaticLayout.h>
#include <engine/gpu/RangeHeap.h>
#include <random>

TEST_CASE("Instance batches preserve visible identities and split at the shader limit") {
  using namespace cave;
  GpuMesh mesh;
  mesh.indexCount=36;
  std::array<DrawItem,101> crates{};
  std::vector<DrawCandidate> visible;
  for (unsigned i=0;i<crates.size();++i) {
    auto& item=crates[i];
    item.mesh=&mesh;
    item.surfaceOwner=i+1;
    item.model[3].x=float(i)*.01f;
    if (i!=9) visible.push_back({1,&item});
  }
  std::vector<DrawBatch> draws;
  BatchStats stats;
  PlanVisible(visible,draws,stats);
  REQUIRE(draws.size()==7);
  CHECK(stats.instances==93);
  CHECK(stats.full==6);
  unsigned seen=0;
  for (const auto& draw:draws) {
    REQUIRE(draw.instances<=16);
    for(unsigned i=0;i<draw.instances;++i) {
      if (seen==9) ++seen;
      CHECK(visible[draw.start+i].item->surfaceOwner==++seen);
    }
  }
  CHECK(seen==101);
}

TEST_CASE("Opaque sorting respects mask pipeline, depth bands and material breaks") {
  using namespace cave;
  GpuMesh mesh;
  mesh.indexCount=12;
  DrawItem a;
  a.mesh=&mesh;
  auto b=a;
  b.materialName="paint";
  std::vector<DrawCandidate> visible={{81,&a},{3,&a},{5,&b},{1,&a},{2,&a,true},{1,&a,true}};
  std::vector<DrawBatch> draws;
  BatchStats stats;
  PlanVisible(visible,draws,stats);
  REQUIRE(draws.size()==5);
  CHECK(draws.front().instances==2);
  CHECK(draws.back().start==5);
  CHECK(stats.masks==2);
  CHECK(stats.state==1);
  DrawBatch caster{&a,12};
  b.model[3].x=7;
  CHECK_FALSE(caster.Instance(b));
  CHECK(caster.Instance(b,true));
}

TEST_CASE("Virtual surface pages prevent adjacent CSG owners sharing one draw") {
  using namespace cave;
  GpuMesh mesh;
  mesh.indexCount=6;
  DrawItem a;
  a.mesh=&mesh;
  a.staticSurface=true;
  a.surfaceOwner=1;
  a.rangeCount=3;
  auto b=a;
  b.firstIndex=3;
  b.surfaceOwner=2;
  for(bool virtualPages:{false,true}) {
    std::vector<DrawCandidate> visible={{1,&a},{1,&b}};
    std::vector<DrawBatch> draws;
    BatchStats stats;
    PlanVisible(visible,draws,stats,virtualPages);
    CHECK(draws.size()==(virtualPages ? 2 : 1));
    CHECK(stats.state==unsigned(virtualPages));
  }
}

TEST_CASE("Mesh pool ranges never overlap and merge again when freed") {
  using namespace cave;
  RangeHeap heap(1000);
  CHECK_FALSE(heap.Take(0));
  CHECK_FALSE(heap.Take(1001));
  std::vector<int> owner(1000,0);
  std::vector<std::pair<uint32_t,uint32_t>> live;
  uint32_t seed=7;
  const auto next=[&] {return (seed=seed*1664525u+1013904223u)>>16;};
  for(int step=0;step<5000;++step) {
    if(next()%3) {
      const uint32_t count=1+next()%90;
      if(auto first=heap.Take(count)) {
        REQUIRE(*first+count<=owner.size());
        for(uint32_t i=0;i<count;++i) REQUIRE(owner[*first+i]++==0);
        live.push_back({*first,count});
      }
    } else if(!live.empty()) {
      std::swap(live[next()%live.size()],live.back());
      const auto [first,count]=live.back();
      live.pop_back();
      for(uint32_t i=0;i<count;++i) --owner[first+i];
      heap.Give(first,count);
    }
    REQUIRE(heap.Free()==uint32_t(std::count(owner.begin(),owner.end(),0)));
  }
  for(auto [first,count]:live) heap.Give(first,count);
  CHECK(heap.Holes()==1);
  CHECK(heap.Take(1000)==0u);
}

TEST_CASE("Spatial upload pages preserve source offsets and respect hard limits") {
  using namespace cave;
  MeshData a;
  a.vertices.resize(3);
  for (auto& v:a.vertices) v.position={0,0,0};
  a.indices={2,0,1};
  auto b=a;
  b.vertices.front().position.x=50;
  std::vector<const MeshData*> meshes={&a,&b,&a};
  StaticLayout layout(meshes,true,0);
  CHECK(layout.parts[1].vSize==0);
  CHECK(layout.parts[0].vSize==6*sizeof(Vertex));
  CHECK(layout.parts[2].iStart==12);
  uint32_t indices[3]{};
  CHECK(layout.Rebase(2,a,indices));
  CHECK(indices[0]==5);
  CHECK(indices[1]==3);
  CHECK(indices[2]==4);
  CHECK(StaticLayout(meshes,true,StaticLayout::poolLimit-1).parts[0].vSize==0);
  CHECK(StaticLayout(meshes,false,0).parts[0].vSize==0);
  meshes.assign(9,&a);
  CHECK(StaticLayout(meshes,true,0).parts[8].vSize==0);
  a.indices[1]=3;
  CHECK_FALSE(layout.Rebase(2,a,indices));
}

TEST_CASE("A removed or camera-hidden range cannot be recovered by static batching") {
  using namespace cave;
  GpuMesh mesh;
  mesh.indexCount=12;
  mesh.pageFirst=15;
  DrawItem a;
  a.mesh=&mesh;
  a.rangeCount=3;
  auto b=a,c=a;
  b.firstIndex=3;
  c.firstIndex=9;
  std::vector<DrawCandidate> visible={{1,&c},{1,&a},{1,&b}};
  std::vector<DrawBatch> draws;
  BatchStats stats;
  PlanVisible(visible,draws,stats);
  REQUIRE(draws.size()==2);
  CHECK(FirstIndex(*draws[0].first)==15);
  CHECK(draws[0].count==6);
  CHECK(FirstIndex(*draws[1].first)==24);
  CHECK(draws[1].count==3);
  CHECK(stats.merged==1);
  CHECK(stats.geometry==1);
  CHECK_FALSE(draws[0].AppendOpaque(c,true));
}
#include <engine/gpu/ForwardGrid.h>
#include <engine/gpu/ClusterLod.h>
#include <random>
#include <set>

TEST_CASE("35L diagnostic remaps each command in a multi-range chunk")
{
  using namespace cave;
  constexpr DrivenScene::Layout size{SceneTable::minimum};
  SceneSpan multi{size.slots-4,4};
  CHECK_FALSE(multi.UsesRemap(false));
  CHECK(multi.UsesRemap(true));
  CHECK(multi.PerRange(true));
  CHECK_FALSE(multi.PerRange(false));
  for (unsigned j=0;j<multi.count;++j) {
    const auto one=multi.Range(j);
    REQUIRE(one.count==1);
    CHECK(one.UsesRemap(false));
    CHECK(one.first==size.slots-4+j);
    CHECK(one.first*16+15<size.IdBytes()/4);
    CHECK((one.first+1)*20<=size.ViewBytes());
  }
  CHECK(multi.Range(4).count==0);
  CHECK_FALSE(SceneSpan{}.UsesRemap(true));
}

TEST_CASE("Indirect remaps are disjoint and invalid input never changes the group") {
  cave::SceneTable table;
  table.records.resize(4);
  table.Begin(1);
  REQUIRE(table.Reserve(0,4));
  for (auto& row:table.records) row.group={1,0,123,0};
  unsigned duplicate[]={2,2};
  unsigned outside[]={1,4};
  unsigned visible[]={2,0,3};
  CHECK_FALSE(table.Link(duplicate,2));
  CHECK_FALSE(table.Link(outside,2));
  CHECK_FALSE(table.Link(visible,17));
  REQUIRE(table.Link(visible,3));
  CHECK(table.records[2].group==glm::uvec4(3,0,123,0));
  CHECK(table.records[0].group==glm::uvec4(0,3,123,0));
  CHECK(table.records[3].group.x==0);
  CHECK(table.records[1].group.x==1);
  CHECK_FALSE(table.Link(visible,3));
}

TEST_CASE("Scene records are bounded and do not partially allocate an overflowing cluster") {
  using namespace cave;
  SceneTable table;
  table.Begin(3);
  REQUIRE(table.Reserve(0,table.capacity-1));
  CHECK_FALSE(table.Reserve(1,2));
  CHECK(table.spans[1].count==0);
  CHECK(table.Reserve(2,1));
  CHECK(table.spans[2].first==table.capacity-1);
  table.Begin(3);
  CHECK(table.spans[2].count==0);
  CHECK_FALSE(table.Reserve(3,1));
  CHECK_FALSE(SceneTable::Coarse(5,.01f,800,1));
  CHECK(SceneTable::Coarse(10,.01f,800,1));
  CHECK_FALSE(SceneTable::Coarse(0,.01f,800,1));
  CHECK_FALSE(SceneTable::Coarse(50,0,800,1));
}

TEST_CASE("35X Carver proxies preserve dropped lighting features through both LOD levels") {
  using namespace cave;
  MeshData mesh;
  mesh.vertices={{{0,0,0}},{{1,0,0}},{{0,0,1}},{{.25f,0,.25f}}};
  mesh.indices={0,1,3,1,2,3,2,0,3};
  const std::array<uint32_t,3> proxy{0,1,2};
  CHECK_FALSE(TerrainProxy::Build(mesh,mesh.indices,proxy,sizeof(TerrainProxy)));
  auto test=TerrainProxy::Build(mesh,mesh.indices,proxy,4096);
  REQUIRE(test);
  REQUIRE(test->checks.size()==1);
  const auto& h=test->checks.front();
  CHECK(h.point==3);
  CHECK(h.u==16384);
  CHECK(h.v==16384);
  CHECK_FALSE(std::isfinite(test->error));
  std::array<ClusterRange,2> groups{};
  groups[0].depth=1;
  groups[0].parent=2;
  groups[0].lighting=test;
  groups[1].depth=2;
  groups[1].lighting=std::make_shared<TerrainProxy>();
  auto field=std::make_shared<SkyVolume>();
  field->layout=SurfaceLayout::BakedTiles;
  field->preciseBounce=true;
  field->pageCount=1;
  field->dims={120,120,10};
  field->cell=.32f;
  field->texels.resize(4*14400*10);
  const unsigned count=4;
  std::memcpy(field->texels.data()+4*terrainCountWord,&count,4);
  const size_t base=4*(8*14400+TerrainStart(*field));
  for(unsigned i=0;i<count;++i) field->texels[base+4*i+3]=254;
  ClusterLod::ValidateLighting(groups,field,0,count);
  CHECK(test->error==0);
  CHECK(groups[1].lighting->error==0);
  for(unsigned layer:{0u,1u}) {
    // Both bend tags carry linear-interpolated endpoints. Dropping a
    // ~0.001 feature in either band must defer both levels, while a
    // single packed code above black should leave the proxy eligible.
    auto dim=std::make_shared<SkyVolume>(*field);
    dim->texels[base+4*3+3]=253;
    const auto channel=base+4*(layer*14400+3);
    dim->texels[channel]=1;
    CHECK(test->Measure(*dim,0,count)==0);
    dim->texels[channel]=70;
    ClusterLod::ValidateLighting(groups,dim,0,count);
    CHECK(std::isfinite(test->error));
    CHECK(test->error>0);
    CHECK(groups[1].lighting->error==test->error);
    auto uniform=std::make_shared<SkyVolume>(*dim);
    for(unsigned i=0;i<3;++i) uniform->texels[base+4*(layer*14400+i)]=70;
    CHECK(test->Measure(*uniform,0,count)==0);
    auto lit=std::make_shared<SkyVolume>(*field);
    lit->texels[channel]=200;
    ClusterLod::ValidateLighting(groups,lit,0,count);
    CHECK_FALSE(std::isfinite(test->error));
    CHECK_FALSE(std::isfinite(groups[1].lighting->error));
  }
  ClusterLod::ValidateLighting(groups,field,0,count);
  CHECK(groups[1].lighting->error==0);
  CHECK_FALSE(std::isfinite(test->Measure(*field,1,count)));
  CHECK_FALSE(std::isfinite(test->Measure(*field,0,count-1)));
}

TEST_CASE("35O spatial terrain hierarchy covers each source triangle once and locks all cut edges") {
  using namespace cave;
  MeshData mesh;
  for(int y=0;y<=32;++y) for(int x=0;x<=32;++x)
    mesh.vertices.push_back({{float(x),float(y),0},{0,0,1}});
  for(unsigned y=0;y<32;++y) for(unsigned x=0;x<32;++x) {
    unsigned a=y*33+x;
    mesh.indices.insert(mesh.indices.end(),{a,a+1,a+33,a+1,a+34,a+33});
  }
  const auto original=mesh.indices;
  ClusterLod lod;
  lod.Build(mesh,ClusterLod::indexBudget);
  REQUIRE(lod.ranges.size()>16);
  CHECK(mesh.indices==original);
  auto at=[&](unsigned i){return i<original.size()?original.at(i):lod.extra.at(i-original.size());};
  auto edges=[&](unsigned offset,unsigned count){
    std::set<std::pair<unsigned,unsigned>> border;
    for(unsigned i=0;i<count;i+=3) for(unsigned j=0;j<3;++j) {
      auto a=at(offset+i+j),b=at(offset+i+(j+1)%3);
      auto edge=std::make_pair(std::min(a,b),std::max(a,b));
      if(!border.erase(edge)) border.insert(edge);
    }
    return border;
  };
  unsigned bytes=0,leaves=0;
  for(unsigned i=0;i<lod.ranges.size();++i) {
    const auto& r=lod.ranges[i];
    bytes+=r.extraBytes;
    if(r.parent) {
      REQUIRE(r.parent>i+1);
      REQUIRE(r.parent<=lod.ranges.size());
      const auto& parent=lod.ranges[r.parent-1];
      CHECK(parent.error>=r.error);
      CHECK(parent.depth==r.depth+1);
      CHECK(glm::all(glm::lessThanEqual(parent.lo,r.lo)));
      CHECK(glm::all(glm::greaterThanEqual(parent.hi,r.hi)));
    }
    if(!r.depth) {++leaves;continue;}
    REQUIRE(r.coarseCount>0);
    CHECK(r.coarseCount<r.count);
    REQUIRE(r.coarseFirst>=original.size());
    REQUIRE(r.coarseFirst+r.coarseCount<=original.size()+lod.extra.size());
    CHECK(edges(r.first,r.count)==edges(r.coarseFirst,r.coarseCount));
  }
  CHECK(bytes==lod.extra.size()*4);
  CHECK(leaves==16);
  // A CPU mirror of acceptParent. Vary the camera depth plane, projected
  // scale and near crossings. A shadow pass always uses the complete leaves.
  std::mt19937 rng(814);
  std::uniform_real_distribution<float> random(-1,1);
  unsigned smallest=leaves,largest=0;
  for(int k=0;k<180;++k) {
    const float distance=k==0?0.f:k==1?1000.f:140.f*(1+random(rng));
    glm::vec3 dir{random(rng),random(rng),1};
    const bool shadow=k%11==0;
    auto accepted=[&](const ClusterRange& r) {
      const auto v=glm::mix(r.lo,r.hi,glm::lessThan(dir,glm::vec3(0)));
      const auto nearW=distance+glm::dot(dir,v);
      return !shadow && r.depth && nearW>.1f && SceneTable::Coarse(nearW,r.error,800,1);
    };
    unsigned draws=0;
    std::vector<unsigned> seen(original.size()/3);
    for(const auto& r:lod.ranges) {
      if(r.depth && !accepted(r)) continue;
      if(r.parent && accepted(lod.ranges[r.parent-1])) continue;
      ++draws;
      for(unsigned i=0;i<r.count;i+=3) ++seen.at((r.first-original.size()+i)/3);
    }
    CHECK(std::all_of(seen.begin(),seen.end(),[](auto n){return n==1;}));
    if(shadow) CHECK(draws==leaves);
    largest=std::max(largest,draws);
    smallest=std::min(smallest,draws);
  }
  CHECK(smallest==1);
  CHECK(largest==leaves);
  struct Run { uint32_t first,count; };
  const uint32_t half=uint32_t(original.size()/2);
  std::vector<Run> runs={{0,half},{half,half}};
  for(auto budget:{size_t(0),size_t(8*half),ClusterLod::indexBudget}) {
    lod.BuildRuns(mesh,budget,runs);
    REQUIRE(lod.Bytes()<=budget);
    REQUIRE(lod.extra.size()*4<=lod.Bytes());
    CHECK(ClusterLod::Match(lod.ranges,0,2*half).empty());
    CHECK(ClusterLod::Match(lod.ranges,half/2,half).empty());
    for(const auto& run:runs) {
      auto group=ClusterLod::Match(lod.ranges,run.first,run.count);
      REQUIRE(!group.empty());
      std::multiset<unsigned> visible;
      for(const auto& r:group) {
        REQUIRE(r.parent<=group.size());
        if(r.depth) {
          CHECK(edges(r.first,r.count)==edges(r.coarseFirst,r.coarseCount));
          continue;
        }
        for(unsigned i=0;i<r.count;++i) visible.insert(at(r.first+i));
      }
      std::multiset<unsigned> expected(original.begin()+run.first,original.begin()+run.first+run.count);
      CHECK(visible==expected);
    }
  }
  runs.clear();
  for(unsigned i=0;i<128;++i) runs.push_back({i*48,48});
  lod.BuildRuns(mesh,ClusterLod::indexBudget,runs);
  CHECK(lod.ranges.empty());
  CHECK(lod.extra.empty());
  lod.Build(mesh,0);
  CHECK(lod.extra.empty());
  CHECK(lod.ranges.size()==leaves);
  CHECK(lod.ranges[0].coarseCount==0);
  mesh.indices.back()=99999;
  lod.Build(mesh,1024);
  CHECK(lod.ranges.empty());
}

TEST_CASE("35O scene table reserves complete clusters or falls back to singles") {
  using namespace cave;
  SceneTable table;
  table.Begin(4);
  table.records.resize(table.capacity);
  REQUIRE(table.Reserve(0,table.capacity-2));
  CHECK(table.ReserveDraw(1,12,1)==1);
  CHECK(table.ReserveDraw(2,1,0)==1);
  CHECK(table.ReserveDraw(3,1,0)==0);
  CHECK(table.used==table.capacity);
  table.records[1].group.x=table.records[2].group.x=1;
  table.records[1].hi.w=1;
  unsigned members[]={1,2};
  CHECK_FALSE(table.Link(members,2));
}

TEST_CASE("Spot grid excludes cells behind the lamp and retains every sampled receiver") {
  using namespace cave;
  LightCells<8,8> grid;
  grid.Insert({0,0,0},30,255,{0,0,1,.9f});
  CHECK(grid.cells[4+4*8+64][7]==0);
  for(int z=1;z<29;++z) for(int x=-12;x<=12;++x) {
    glm::vec3 p(x,.01f,z);
    if(glm::length(p)>=30 || glm::normalize(p).z<.9f) continue;
    auto c=glm::ivec3(glm::floor(p*.125f+4.f));
    CHECK((grid.cells[c.x+8*c.y+64*c.z][7]&0x80000000u)!=0);
  }
}

TEST_CASE("The scene buffers have room for every fixed indirect view") {
  using namespace cave;
  for(unsigned slots=SceneTable::minimum;slots<=SceneTable::maximum;slots*=2) {
    const DrivenScene::Layout size{slots};
    CHECK(DrivenScene::views*slots*sizeof(SDL_GPUIndexedIndirectDrawCommand)==size.CommandBytes());
    CHECK(size.IdBytes()==slots*instanceLimit*sizeof(uint32_t));
    // Commands per view and the late view, visibility, counts, then the map.
    CHECK(size.CountAt()==((DrivenScene::views+1)*5+1)*slots);
    CHECK(size.MapAt()==size.CountAt()+(DrivenScene::views+2)*slots);
    CHECK(size.TotalsAt()==size.MapAt()+2*slots);
    CHECK(size.MultiBytes()==4*size.TotalsAt()+2*3*4);
  }
}

TEST_CASE("The scene table grows with the level instead of dropping to CPU draws") {
  using namespace cave;
  CHECK(SceneTable::Fit(0)==SceneTable::minimum);
  CHECK(SceneTable::Fit(SceneTable::minimum)==SceneTable::minimum);
  CHECK(SceneTable::Fit(SceneTable::minimum+1)==2*SceneTable::minimum);
  CHECK(SceneTable::Fit(1u<<30)==SceneTable::maximum);
  // Slots are packed into the low 16 bits of a remap, and a run's index into
  // the high 16 bits of the count map. A full place never reads as "none".
  CHECK(SceneTable::maximum-1<=0xffffu);
  CHECK(DrivenScene::runLimit<0xffffu);
  SceneTable table;
  const unsigned draws=3*SceneTable::minimum;
  table.capacity=SceneTable::Fit(draws);
  table.Begin(draws);
  for(unsigned i=0;i<draws;++i) REQUIRE(table.ReserveDraw(i,1,draws-i-1)==1);
  CHECK(table.used==draws);
}
#include <engine/gpu/ShadowChanges.h>

TEST_CASE("Local shadows track vacated and occupied space independently of camera visibility") {
  cave::ShadowChanges changes;
  glm::mat4 origin(1),moved(1),remote(1),destination(1);
  moved[3].x=10;
  destination[3].x=-10;
  remote[3].y=20;
  CHECK_FALSE(changes.Touches(origin));
  changes.Include({-.1f,-.1f,.3f},{.1f,.1f,.7f},origin,moved);
  CHECK(changes.Touches(origin));
  CHECK(changes.Touches(destination));
  CHECK_FALSE(changes.Touches(remote));
  changes.unknown=true;
  CHECK(changes.Touches(remote));
}

TEST_CASE("A skinned mesh revision invalidates both poses but preserves unrelated local shadows") {
  cave::DynamicShadowBounds previous;
  previous.Capture({-100,-100,-100},{100,100,100}); // unchanged dynamic caster
  previous.Capture({-4.1f,-.1f,.3f},{-3.9f,.1f,.7f});
  glm::mat4 oldModel(1),newModel(1),origin(1),destination(1),remote(1);
  oldModel[3].x=4;
  newModel[3].x=8;
  destination[3].x=-10;
  remote[3].y=20;
  cave::ShadowChanges changes;
  changes.IncludeRevision(previous,1,false,{1.9f,-.1f,.3f},{2.1f,.1f,.7f},oldModel,newModel);
  CHECK(changes.Touches(origin));
  CHECK(changes.Touches(destination));
  CHECK_FALSE(changes.Touches(remote));
  CHECK_FALSE(changes.unknown);
}

TEST_CASE("Static revisions, missing pose history and unsafe bounds invalidate every local shadow") {
  cave::DynamicShadowBounds previous;
  const glm::vec3 lo(-.1f),hi(.1f);
  const glm::mat4 model(1);
  for (size_t i=0;i<=previous.boxes.size();++i) previous.Capture(lo,hi);
  CHECK(previous.count==previous.boxes.size());

  cave::ShadowChanges fixed,missing,badOld,badNew,transform;
  fixed.IncludeRevision(previous,0,true,lo,hi,model,model);
  missing.IncludeRevision(previous,previous.count,false,lo,hi,model,model);
  badNew.IncludeRevision(previous,0,false,hi,lo,model,model);
  previous.boxes[0].lo.x=-1e30f;
  badOld.IncludeRevision(previous,0,false,lo,hi,model,model);
  CHECK(fixed.unknown);
  CHECK(missing.unknown);
  CHECK(badOld.unknown);
  CHECK(badNew.unknown);
  // Unchanged revisions still permit transform-only updates beyond the cap.
  transform.Include(lo,hi,model,model);
  CHECK_FALSE(transform.unknown);
  CHECK(transform.changed);
}

TEST_CASE("Conservative opaque visibility respects silhouettes, winding, slots and reverse depth") {
  using namespace cave;
  MeshData wall;
  for (auto p:{glm::vec3(-.8f,-.8f,.75f),glm::vec3(.8f,-.8f,.75f),
               glm::vec3(.8f,.8f,.75f),glm::vec3(-.8f,.8f,.75f)})
    wall.vertices.push_back({p,{}});
  wall.indices={0,1,2,0,2,3};
  FaceSamples samples;
  samples.Build(wall);
  auto box=[](float x,float z) {
    return ScreenBounds::Project(glm::mat4(1),{x-.1f,-.1f,z},{x+.1f,.1f,z+.05f});
  };
  Visibility view(1920,1080);
  CHECK_FALSE(view.Hidden(box(0,.25f)));
  view.Add(samples,glm::mat4(1),0,6);
  CHECK(view.Hidden(box(0,.25f)));
  CHECK_FALSE(view.Hidden(box(.7f,.25f)));
  CHECK_FALSE(view.Hidden(box(0,.7f)));
  CHECK_FALSE(view.Hidden(box(0,.9f)));
  CHECK_FALSE(view.Hidden(box(0,.98f)));
  CHECK_FALSE(view.Hidden(box(0,-.01f)));
  Visibility split(1920,1080);
  split.Add(samples,glm::mat4(1),0,3);
  CHECK_FALSE(split.Hidden(box(0,.25f)));
  glm::mat4 flip(1);
  flip[0][0]=-1;
  split.Add(samples,flip,0,6);
  CHECK_FALSE(split.Hidden(box(0,.25f)));
  for(int i=0;i<100;i++) view.Add(samples,glm::mat4(1),0,6);
  CHECK(view.Count()==64);
  CHECK(box(.99f,.25f).Coverage()<box(0,.25f).Coverage());
}

TEST_CASE("Detail residency honors device limit and forgets inactive slots") {
  using namespace cave;
  DetailPool pool;
  TextureDemand demand;
  pool.Limit(2);
  demand.Add(0,false,.9f);
  demand.Add(0,true,.8f);
  demand.Add(1,false,.7f);
  for(int i=0;i<2;++i) {
    auto [page,slot]=pool.Next(demand);
    REQUIRE(slot==i);
    REQUIRE(page==i);
    pool.pages[slot]=page;
  }
  CHECK(pool.Next(demand).first==-1);
  pool.Limit(1);
  CHECK(pool.Slot(1)==-1);
  demand={};
  demand.Add(1,false,.1f);
  CHECK(pool.Next(demand).first==2);
  CHECK(pool.Next(demand).second==0);
  pool.Limit(999);
  CHECK(pool.capacity==22);
  CHECK(pool.Slot(1)==-1);
  CHECK(RenderQuality::Laptop().detailPages==6);
}

TEST_CASE("Laptop fog controls stay inside the fixed history and cover odd viewport edges") {
  cave::RenderQuality q;
  CHECK(q.ScreenSize(1920,1080)==glm::ivec2(960,540));
  q=cave::RenderQuality::Balanced();
  CHECK(q.ScreenSize(1920,1080)==glm::ivec2(640,360));
  q=cave::RenderQuality::Laptop();
  CHECK(q.ScreenSize(1919,1079)==glm::ivec2(480,270));
  CHECK(q.ScreenSize(1,1)==glm::ivec2(1,1));
  q.divisor=0;
  q.maxSteps=400;
  q.Sanitize();
  CHECK(q.divisor==2);
  CHECK(q.maxSteps==64);
  for(int stride:{2,3,4}) {
    q.divisor=stride;
    for(int n=0;n<stride*stride;n++) {
      int x=n%stride,y=n/stride;
      CHECK(x+stride*y==n);
    }
    const auto rays=q.ScreenSize(1001,673);
    CHECK(rays.x*stride>=1001);
    CHECK(rays.y*stride>=673);
    CHECK((rays.x-1)*stride<1001);
  }
}

TEST_CASE("Pane bounds include filter neighbours and conservatively handle eye crossings") {
  cave::PaneRegion region;
  glm::mat4 vp(1);
  region.Include(vp,{0,0,0},{0,0,1});
  CHECK(region.Rect()==glm::ivec4(58,32,62,36));
  region.Include(vp,{-1,.5f,0},{-.5f,1,1});
  CHECK(region.Rect()==glm::ivec4(0,0,62,36));
  vp[3][3]=0;
  region.Include(vp,{0,0,0},{1,1,1});
  CHECK(region.Rect()==glm::ivec4(0,0,120,68));
}

TEST_CASE("Forward clusters preserve all light bits, including boundary and donor cells") {
  cave::LightCells<8,8> grid{};
  for(unsigned i=0;i<256;++i) grid.Insert({0,0,0},.5f,i);
  for(int z:{3,4}) for(int y:{3,4}) for(int x:{3,4})
    for(auto word:grid.cells[x+8*y+64*z]) CHECK(word==0xffffffffu);
  CHECK(grid.cells[0][0]==0);
  cave::LightCells<8,8> edges{};
  edges.Insert({-33,-28,-28},1.1f,255);
  edges.Insert({28,28,28},1,32);
  CHECK(edges.cells[0][7]==0x80000000u);
  CHECK(edges.cells[511][1]==1u);
  CHECK(edges.cells[0][1]==0u);
  CHECK(edges.cells[511][7]==0u);
  for(unsigned i=0;i<256;++i) {
    glm::vec3 p(float(i%17)-8,float(i%11)-5,float(i%31)-15);
    float r=1.f+i%19;
    cave::LightCells<8,8> test{};
    test.Insert(p,r,i);
    for(int z=0;z<8;++z) for(int y=0;y<8;++y) for(int x=0;x<8;++x) {
      glm::vec3 q=glm::vec3(x,y,z)*8.f-28.f;
      if (glm::distance(q,p)<=r)
        REQUIRE((test.cells[x+8*y+64*z][i/32]&(1u<<(i%32)))!=0);
    }
  }
}

TEST_CASE("Opaque ranges only coalesce with matching geometry, ownership and material state") {
  cave::GpuMesh mesh;
  mesh.indexCount=12;
  cave::DrawItem first;
  first.mesh=&mesh;
  first.rangeCount=3;
  cave::DrawBatch batch{&first,3};
  auto next=first;
  next.firstIndex=3;
  CHECK(batch.AppendOpaque(next));
  CHECK(batch.count==6);
  CHECK_FALSE(batch.AppendOpaque(next));
  next.firstIndex=6;
  next.materialName="paint";
  CHECK_FALSE(batch.AppendOpaque(next));
  next.materialName.clear();
  next.surfaceOwner=7;
  CHECK_FALSE(batch.AppendOpaque(next));
  next.surfaceOwner=0;
  next.model[3].z=1;
  CHECK_FALSE(batch.AppendOpaque(next));
  next.model=first.model;
  next.rangeCount=9;
  CHECK_FALSE(batch.AppendOpaque(next));
  CHECK(batch.count==6);
}

TEST_CASE("Moving one spotlight preserves the other six point views") {
  cave::Light spot,point;
  spot.type=cave::LightType::Spot;
  cave::LocalShadows a,b;
  REQUIRE(a.Add(spot)==1);
  REQUIRE(a.Add(point)==2);
  a.Place();
  spot.position.x+=1;
  REQUIRE(b.Add(spot)==1);
  REQUIRE(b.Add(point)==2);
  b.Place(a);
  CHECK_FALSE(a.faces[0]==b.faces[0]);
  CHECK(a.faces[0].tile==b.faces[0].tile);
  for(int i=1;i<7;++i) CHECK(a.faces[i]==b.faces[i]);
}
#include <engine/gpu/Frustum.h>

TEST_CASE("Visibility uses valid slot bounds and conservatively falls back for legacy ranges") {
  cave::GpuMesh mesh;
  mesh.boundsMin={-5,-1,0};
  mesh.boundsMax={5,1,1};
  cave::DrawItem item;
  item.mesh=&mesh;
  auto f=cave::Frustum::FromViewProjection(glm::mat4(1));
  CHECK(f.Intersects(item.BoundsMin(),item.BoundsMax()));
  item.hasSlotBounds=true;
  item.slotMin={2,0,.5f};
  item.slotMax={3,1,.5f};
  CHECK_FALSE(f.Intersects(item.BoundsMin(),item.BoundsMax()));
  item.slotMax.x=6;
  CHECK(f.Intersects(item.BoundsMin(),item.BoundsMax()));
  item.slotMax.x=1;
  CHECK_FALSE(item.HasRangeBounds());
}

TEST_CASE("Local shadow view reuse includes the projection and tile placement") {
  cave::LocalShadows a,b;
  CHECK(a.faces==b.faces);
  b.faces[3].projection[3].x=.01f;
  CHECK_FALSE(a.faces==b.faces);
  b=a;
  b.faces[3].tile.x=256;
  CHECK_FALSE(a.faces==b.faces);
}
#include <engine/gpu/FogGrid.h>
#include <engine/gpu/SunLayout.h>
#include <engine/scene/RenderSettings.h>

TEST_CASE("The laptop's shadow maps stay within the memory set aside for them") {
  const auto laptop=cave::RenderQuality::Laptop();
  const auto square=[](uint64_t side) {return side*side;};
  const auto sun=2*cave::sun::Most*square(laptop.sunTexels);
  const auto lamps=4*(square(laptop.lampTexels)+square(laptop.lampTexels/2)); // with the tiles kept without moving bodies
  CHECK(sun+cave::sun::tintBytes+lamps<=40ull*1024*1024);
}

TEST_CASE("Glass transmission is opt in on existing levels") {
  cave::RenderSettings s;
  CHECK_FALSE(s.coloredSun);
  s.coloredSun=true;
  auto data=nlohmann::json(s);
  CHECK(data.get<cave::RenderSettings>().coloredSun);
  data.erase("coloredSun");
  CHECK_FALSE(data.get<cave::RenderSettings>().coloredSun);
}
TEST_CASE("Fog cell light indices are local, bounded and preserve priority") {
  cave::FogGrid grid{};
  grid.Insert({-2,-2,-2},.5f,42);
  CHECK(grid.cells.front().x==0);
  for (unsigned i=0;i<20;++i) {
    const auto dropped=grid.Insert({.5f,.5f,.5f},.25f,i);
    CHECK(dropped==(i>=12 ? 1u : 0u));
  }
  CHECK(grid.cells.front().x==12);
  CHECK(grid.cells.front().y==0x03020100u);
  CHECK(grid.cells.front().w==0x0b0a0908u);
  grid.Insert({15.5f,15.5f,15.5f},.25f,255);
  CHECK(grid.cells.back().x==1);
  CHECK(grid.cells.back().y==255);
  CHECK(grid.cells[1].x==0);
}

TEST_CASE("Fog overflow counts only accepted intersections that exceed cell capacity") {
  cave::FogGrid grid{};
  for (unsigned i=0;i<cave::FogGrid::Capacity;++i)
    REQUIRE(grid.Insert({1,.5f,.5f},.25f,i)==0);
  // A sphere's bounding box reaches both full cells but its corner misses them.
  CHECK(grid.Insert({1,1.2f,1.2f},.25f,12)==0);
  // This cone points away from both full cells.
  CHECK(grid.Insert({1,2,.5f},3,13,{0,1,0,.95f})==0);
  CHECK(grid.Insert({1,.5f,.5f},.25f,256)==0);
  CHECK(grid.Insert({1,.5f,.5f},.25f,255)==2);
  CHECK(grid.cells[0].w==0x0b0a0908u);
  CHECK(grid.cells[1].w==0x0b0a0908u);
}

TEST_CASE("Fog grid reach uses the same bounded active volumes as shader packing") {
  cave::RenderSettings rs;
  rs.fogZones.resize(cave::FogZone::limit+1);
  for (size_t i=0;i<cave::FogZone::limit;++i) rs.fogZones[i].enabled=false;
  rs.fogZones[1].enabled=true;
  rs.fogZones[1].density=0;
  const cave::ActiveFogZones empty(rs);
  CHECK(empty.count==0);
  CHECK(empty.GridReach(128,2,true)==130);
  CHECK(empty.GridReach(128,2,false)==128);
  rs.fogZones[1].density=.1f;
  rs.fogZones[3].enabled=true;
  const cave::ActiveFogZones active(rs);
  REQUIRE(active.count==2);
  CHECK(active.indices[0]==1);
  CHECK(active.indices[1]==3);
  CHECK(active.GridReach(128,2,true)==128);
}
#include <engine/gpu/Frustum.h>
#include <game/Player.h>
#include <carver/WorldLighting.h>
#include <cmath>
#include <algorithm>
#include <glm/gtc/matrix_access.hpp>

namespace shadow_math { // Shared shader functions compiled on CPU.
using std::clamp;
using std::max;
using std::min;
#include "../shaders/shadow_math.hlsli"
}

namespace fog_test {
using float3=glm::vec3;
using std::abs;
using std::exp;
using std::sqrt;
using std::min;
using std::max;
using std::clamp;
#include "../shaders/atmosphere.hlsli"
using float2=glm::vec2;
using float4=glm::vec4;
#include "../shaders/cloud_interval.hlsli"
}

TEST_CASE("Cloud integration clips to both sides of a mountain and handles horizontal views")
{
  using namespace fog_test;
  const glm::vec4 layer{10,20,100,1};
  const auto upward=CloudSpan(0,.5f,layer);
  CHECK(upward==glm::vec2(20,40));
  CHECK(CloudSpan(30,-.5f,layer)==upward);
  CHECK(CloudSpan(0,0,layer)==glm::vec2(0,0));
  CHECK(CloudSpan(15,0,layer)==glm::vec2(0,100));
  CHECK(CloudSpan(15,-.5f,layer)==glm::vec2(0,10));
  CHECK(CloudSpan(0,.01f,layer)==glm::vec2(100,100));
  CHECK(CloudIndex(upward.x,upward.y,15)==0);
  CHECK(CloudIndex(upward.x,upward.y,90)==1);
  for(int k=0;k<=11;++k) {
    const float u=float(k)/11.f;
    const auto distance=CloudDepth(upward.x,upward.y,u);
    CHECK(CloudIndex(upward.x,upward.y,distance)==doctest::Approx(u));
  }
}

TEST_CASE("Cloud settings stay with the scene and older skies default to clear")
{
  cave::RenderSettings settings;
  settings.clouds.enabled=true;
  settings.clouds.base=9.5f;
  settings.clouds.wind={.25f,.04f};
  settings.clouds.seed=68;
  auto data=nlohmann::json(settings);
  const auto clouds=data.get<cave::RenderSettings>().clouds;
  CHECK(clouds.enabled);
  CHECK(clouds.base==settings.clouds.base);
  CHECK(clouds.wind==settings.clouds.wind);
  CHECK(clouds.seed==settings.clouds.seed);
  data.erase("clouds");
  CHECK_FALSE(data.get<cave::RenderSettings>().clouds.enabled);
}

using namespace cave;

namespace {
glm::vec3 Project(const LocalShadows::Face& face, glm::vec3 p)
{
  const auto clip = face.projection * glm::vec4(p, 1);
  REQUIRE(clip.w > 0);
  return glm::vec3(clip) / clip.w;
}
}

TEST_CASE("Point light faces cover the sphere and overlap across seams")
{
  LocalShadows atlas;
  Light point;
  point.position = {4, -3, 9};
  const int first = atlas.Add(point) - 1;
  REQUIRE(first == 0);
  REQUIRE(atlas.Count() == 6);
  atlas.Place();
  const glm::vec3 dirs[] = {{1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}};
  for (int i = 0; i < 6; ++i) {
    const auto& face = atlas.faces[first + i];
    const auto p = point.position + dirs[i];
    const auto center = Project(face, p);
    CHECK(glm::length(glm::vec2(center)) < 0.0001f);
    CHECK(center.z > 0);
    CHECK(center.z < Project(face, point.position + dirs[i] * 3.f).z);
    const auto frustum = Frustum::FromViewProjection(face.projection);
    CHECK(frustum.Intersects(p - .1f, p + .1f));
    const auto back = point.position - dirs[i];
    CHECK_FALSE(frustum.Intersects(back - .1f, back + .1f));
    for (auto d : dirs) {
      if (glm::dot(d, dirs[i]) != 0) continue;
      const auto edge = Project(face, p + d);
      const float margin = (1 - std::max(std::abs(edge.x), std::abs(edge.y))) * face.tile.z * .5f;
      CHECK(margin >= 1.5f);
    }
  }
}

TEST_CASE("Player flashlight follows the camera and honors the shadow switch")
{
  PlayerLight lamp;
  lamp.rotationDeg = {0,0,0};
  lamp.spotAngleDeg = 40;
  auto light = CameraLight(lamp, {4,5,6}, 90, 0);
  REQUIRE(light.castShadows);
  REQUIRE(light.type == LightType::Spot);
  LocalShadows atlas;
  REQUIRE(atlas.Add(light, 1000) == 1);
  atlas.Place();
  const auto& face = atlas.faces.front();
  CHECK(face.tile.z == 1024);
  const auto center = Project(face, light.position + glm::vec3(-1,0,0));
  CHECK(glm::length(glm::vec2(center)) < .0001f);
  const auto edge = Project(face, light.position + glm::vec3(-1, std::tan(glm::radians(20.f)), 0));
  CHECK(edge.y < 1);
  CHECK(edge.y > .97f);
  lamp.castShadows = false;
  ActorAsset asset;
  asset.components.push_back(lamp);
  auto loaded = json(asset).get<ActorAsset>();
  REQUIRE(Find<PlayerLight>(loaded));
  light = CameraLight(*Find<PlayerLight>(loaded), {}, 0, 0);
  CHECK_FALSE(light.castShadows);
  CHECK(atlas.Add(light) == 0);
  CHECK_FALSE(json(light).get<Light>().castShadows);
  auto legacy = json(light);
  legacy.erase("castShadows");
  CHECK(legacy.get<Light>().castShadows);
}

TEST_CASE("Shadow budget is bounded and point lights never receive partial maps")
{
  LocalShadows atlas;
  Light point, spot;
  spot.type = LightType::Spot;
  spot.enabled = false;
  CHECK(atlas.Add(spot) == 0);
  spot.enabled = true;
  for (int i = 0; i < 5; ++i) CHECK(atlas.Add(spot) == i + 1);
  for (int i = 0; i < 7; ++i) CHECK(atlas.Add(point) == 6 + 6 * i);
  CHECK(atlas.Add(point) == 0);
  CHECK(atlas.skipped == 1);
  for (int i = 0; i < 5; ++i) CHECK(atlas.Add(spot) > 0);
  CHECK(atlas.Add(spot) == 0);
  CHECK(atlas.Count() == LocalShadows::Capacity);
}

namespace {
// Every face has a square of its own inside the atlas, a power of two wide.
void CheckTiles(const LocalShadows& atlas)
{
  const auto size = LocalShadows::Size(atlas.cells);
  const int columns = size.x / LocalShadows::Cell;
  REQUIRE(columns * (size.y / LocalShadows::Cell) == atlas.cells);
  std::vector<char> used(size_t(atlas.cells));
  for (const auto& lamp : atlas.lamps) for (int k = 0; k < lamp.count; ++k) {
    const glm::ivec4 t(atlas.faces[size_t(lamp.first + k)].tile);
    REQUIRE(t.z == LocalShadows::Cell << lamp.level);
    REQUIRE(t.x % t.z == 0);
    REQUIRE(t.y % t.z == 0);
    REQUIRE(t.x + t.z <= size.x);
    REQUIRE(t.y + t.z <= size.y);
    for (int y = t.y; y < t.y + t.z; y += LocalShadows::Cell)
      for (int x = t.x; x < t.x + t.z; x += LocalShadows::Cell) {
        auto& cell = used[size_t(y / LocalShadows::Cell * columns + x / LocalShadows::Cell)];
        REQUIRE_FALSE(cell);
        cell = 1;
      }
  }
}
// The width of each lamp's tiles.
std::vector<int> Widths(const LocalShadows& atlas)
{
  std::vector<int> widths;
  for (const auto& lamp : atlas.lamps) widths.push_back(LocalShadows::Cell << lamp.level);
  return widths;
}
LocalShadows Atlas(int cells, std::initializer_list<std::pair<LightType, float>> lamps, const LocalShadows& last = {})
{
  LocalShadows atlas;
  atlas.cells = cells;
  Light light;
  for (const auto& [type, wanted] : lamps) {
    light.type = type;
    atlas.Add(light, wanted);
  }
  atlas.Place(last);
  CheckTiles(atlas);
  return atlas;
}
}

TEST_CASE("Lamps get a texel to a pixel while the atlas has room, then the least needed one gives way")
{
  const auto point = LightType::Point, spot = LightType::Spot;
  using Sizes = std::vector<int>;
  CHECK(Widths(Atlas(256, {{point, 90}})) == Sizes{256});
  CHECK(Widths(Atlas(256, {{point, 500}})) == Sizes{512});
  CHECK(Widths(Atlas(256, {{point, 1200}})) == Sizes{1024});
  // One face can fill an atlas. Six of the next size do not fit.
  CHECK(Widths(Atlas(256, {{spot, 9000}})) == Sizes{4096});
  CHECK(Widths(Atlas(128, {{spot, 9000}})) == Sizes{2048});
  CHECK(Widths(Atlas(256, {{point, 9000}})) == Sizes{1024});
  CHECK(Widths(Atlas(64, {{point, 9000}, {spot, 900}})) == Sizes{512, 1024});
  CHECK(Widths(Atlas(256, {{point, 3000}, {point, 3000}})) == Sizes{1024, 1024});
  CHECK(Widths(Atlas(256, {{point, 1100}, {point, 900}, {point, 1000}})) == Sizes{1024, 512, 1024});
  // No lamp stays small beside room it could use.
  std::mt19937 random(11);
  std::uniform_real_distribution<float> unit(0, 1);
  for (int k = 0; k < 300; ++k) {
    LocalShadows some;
    some.cells = 64 << k % 5;
    Light lamp;
    for (int i = 0; i < 1 + k % 12; ++i) {
      lamp.type = unit(random) < .5f ? spot : point;
      some.Add(lamp, 150 * std::exp2(5 * unit(random)));
    }
    some.Place();
    CheckTiles(some);
    int room = some.cells;
    for (const auto& one : some.lamps) room -= one.count * one.Cells();
    for (const auto& one : some.lamps)
      if (one.wanted > 1.42f * float(LocalShadows::Cell << one.level)) REQUIRE(3 * one.count * one.Cells() > room);
  }
  // The smallest atlas holds the smallest tile for every face there is.
  LocalShadows full;
  Light light;
  for (int i = 0; i < 8; ++i) REQUIRE(full.Add(light, 9000) > 0);
  light.type = spot;
  for (int i = 0; i < 4; ++i) REQUIRE(full.Add(light, 9000) > 0);
  full.Place();
  CheckTiles(full);
  // What is asked for: half the range away from the lamp, a texel has the width of a pixel.
  light.range = 10;
  light.spotAngleDeg = 90;
  CHECK(LocalShadows::Texels(light, .01f) == doctest::Approx(2 * 5 / .01f));
  light.type = point;
  CHECK(LocalShadows::Texels(light, .01f) == doctest::Approx(2 * 5 / .01f));
}

TEST_CASE("The lamps' atlas is as large as they need and no larger")
{
  CHECK(LocalShadows::Size(0) == glm::ivec2(0));
  CHECK(LocalShadows::Size(64) == glm::ivec2(2048));
  CHECK(LocalShadows::Size(128) == glm::ivec2(4096, 2048));
  CHECK(LocalShadows::Size(1024) == glm::ivec2(8192));
  CHECK(LocalShadows{}.Wanted({}, 1024) == LocalShadows::Least);
  std::mt19937 random(3);
  std::uniform_real_distribution<float> unit(0, 1);
  int sizes = 0;
  for (int k = 0; k < 400; ++k) {
    std::vector<float> wanted(size_t(1 + k % 9));
    for (auto& w : wanted) w = 150 * std::exp2(4 * unit(random));
    const auto frame = [&](int cells) {
      LocalShadows atlas;
      atlas.cells = cells;
      for (size_t i = 0; i < wanted.size(); ++i) {
        Light light;
        light.type = (k >> i % 5 & 1) ? LightType::Spot : LightType::Point;
        atlas.Add(light, wanted[i]);
      }
      return atlas;
    };
    const int cells = frame(LocalShadows::Least).Wanted({}, 1024);
    sizes |= cells;
    // No lamp is much smaller than it asked for.
    const auto fine = [&](const LocalShadows& atlas, float most) {
      return std::all_of(atlas.lamps.begin(), atlas.lamps.end(), [&](const LocalShadows::Lamp& l) {
        return l.wanted < most * float(LocalShadows::Cell << l.level);
      });
    };
    auto enough = frame(cells);
    enough.Place();
    CheckTiles(enough);
    if (cells < 1024) REQUIRE(fine(enough, 1.415f));
    if (cells > LocalShadows::Least) {
      auto less = frame(cells / 2);
      less.Place();
      REQUIRE_FALSE(fine(less, 1.414f));
    }
    // It is not asked to grow again while nothing changes.
    REQUIRE(frame(cells).Wanted(enough, 1024) <= cells);
    REQUIRE(frame(cells).Wanted({}, 128) <= 128);
  }
  CHECK(sizes == 1024 + 512 + 256 + 128 + 64);
}

TEST_CASE("A lamp between two sizes keeps the one it has")
{
  LocalShadows last;
  int changes = 0;
  const auto run = [&](float wanted) {
    auto atlas = Atlas(256, {{LightType::Point, wanted}}, last);
    changes += !last.lamps.empty() && Widths(atlas) != Widths(last);
    last = std::move(atlas);
    return Widths(last)[0];
  };
  // Growing and shrinking turn over at different places.
  for (float w = 300; w < 1000; w += 3) if (run(w) == 1024) {CHECK(w > 850); break;}
  CHECK(changes == 2);
  for (float w = 900; w > 280; w -= 3) if (run(w) == 512) {CHECK(w < 620); break;}
  CHECK(changes == 3);
  // Standing at the border does nothing.
  run(724);
  const int before = changes;
  for (int i = 0; i < 50; ++i) run(i % 2 ? 700.f : 750.f);
  CHECK(changes == before);
  // Nor do two lamps take turns with the last large tile.
  last = Atlas(256, {{LightType::Point, 1000}, {LightType::Point, 1000}, {LightType::Point, 990}});
  const auto sizes = Widths(last);
  for (int i = 0; i < 20; ++i) {
    last = Atlas(256, {{LightType::Point, i % 2 ? 990.f : 1000.f}, {LightType::Point, 1000}, {LightType::Point, i % 2 ? 1000.f : 990.f}}, last);
    CHECK(Widths(last) == sizes);
  }
}

TEST_CASE("Tiles stay put while lamps come and go, and move only when they have to")
{
  std::mt19937 random(5);
  std::uniform_real_distribution<float> unit(0, 1);
  struct Source { Light light; float wanted; bool on; };
  int moved = 0, kept = 0;
  for (const int cells : {64, 128, 256, 1024}) {
    std::vector<Source> sources(14);
    for (auto& s : sources) {
      s.light.type = unit(random) < .4f ? LightType::Spot : LightType::Point;
      s.light.position = {30 * unit(random), 0, 30 * unit(random)};
      s.wanted = 200 * std::exp2(4 * unit(random));
      s.on = unit(random) < .6f;
    }
    LocalShadows last;
    for (int frame = 0; frame < 400; ++frame) {
      if (unit(random) < .1f) {
        auto& s = sources[size_t(unit(random) * 13.99f)];
        s.on = !s.on;
      }
      LocalShadows atlas;
      atlas.cells = cells;
      for (size_t i = 0; i < sources.size(); ++i) {
        auto& s = sources[i];
        s.wanted *= std::exp2(.04f * (unit(random) - .5f));
        if (s.on) atlas.Add(s.light, s.wanted, int(i));
      }
      atlas.Place(last);
      CheckTiles(atlas);
      int same = 0, elsewhere = 0;
      for (const auto& lamp : atlas.lamps) for (const auto& old : last.lamps) {
        if (old.source != lamp.source) continue;
        for (int k = 0; k < lamp.count; ++k) {
          // The number a face had before leads to the same view of the same lamp.
          REQUIRE(atlas.before[size_t(lamp.first + k)] == old.first + k);
          if (old.level != lamp.level) continue;
          ++(last.faces[size_t(old.first + k)] == atlas.faces[size_t(lamp.first + k)] ? same : elsewhere);
        }
      }
      // Either nothing moves or all of it was packed again.
      if (elsewhere) ++moved;
      else kept += same > 0;
      last = std::move(atlas);
    }
  }
  CHECK(kept > 1000);
  CHECK(moved < 60);
}

TEST_CASE("Local depth inversion and texel rays agree with the actual atlas projections")
{
  using namespace shadow_math;
  LocalShadows maps;
  Light point;
  point.position = {12, 3, -2};
  point.range = 25;
  Light spot = point;
  spot.type = LightType::Spot;
  spot.spotAngleDeg = 47;
  spot.rotationDeg = {-37, 62, 15};
  REQUIRE(maps.Add(spot) == 1);
  REQUIRE(maps.Add(point) == 2);
  maps.Place();
  const float nearZ = LocalNear(point.range);
  for (const auto& face : maps.faces) {
    if (!face.tile.z) continue;
    const auto& matrix = face.projection;
    const auto forward = glm::vec3(glm::row(matrix, 3));
    const auto right = glm::vec3(glm::row(matrix, 0));
    const auto up = glm::vec3(glm::row(matrix, 1));
    const float slope = face.tile.z * face.tile.w * 0.5f;
    for (glm::vec2 ndc : {glm::vec2(0), glm::vec2(.98f,-.94f), glm::vec2(-.8f,.5f)}) {
      const auto ray = glm::normalize(forward + slope * slope * (right * ndc.x + up * ndc.y));
      const auto projected = Project(face, point.position + ray * 8.f);
      CHECK(glm::length(glm::vec2(projected) - ndc) < .00001f);
      const float axial = glm::dot(forward, ray) * 8.f;
      CHECK(std::abs(ShadowDepth(axial, nearZ, point.range) - projected.z) < .00001f);
      CHECK(std::abs(ShadowDistance(projected.z, nearZ, point.range) - axial) < .002f);
    }
  }
}

TEST_CASE("Reads that can pass a cube edge are always seen coming")
{
  using namespace shadow_math;
  for (float reach : {.003f, .024f, .09f}) {
    CHECK(LocalDiscCrossesFace(0.f, reach));
    CHECK_FALSE(LocalDiscCrossesFace(1.5f * reach, reach));
    // Sweep toward an edge, with a read that aims straight at the other face.
    int crossings = 0, interior = 0;
    for (int step = 0; step <= 256; ++step) {
      const auto dir = glm::normalize(glm::vec2(1.f, 1.f - step / 1024.f));
      const auto tap = dir + glm::vec2(-dir.y, dir.x) * reach;
      const bool crosses = LocalDiscCrossesFace(dir.x - dir.y, reach);
      if (tap.y >= tap.x) { ++crossings; CHECK(crosses); }
      if (!crosses) { ++interior; CHECK(tap.x > tap.y); }
    }
    CHECK(crossings > 0);
    CHECK(interior > 0);
  }
}

TEST_CASE("The emitter radius survives authoring")
{
  PlayerLight lamp;
  lamp.emitterRadius = .12f;
  ActorAsset asset;
  asset.components.push_back(lamp);
  const auto loaded = json(asset).get<ActorAsset>();
  REQUIRE(Find<PlayerLight>(loaded));
  const Light light = CameraLight(*Find<PlayerLight>(loaded), {}, 0, 0);
  CHECK(light.emitterRadius == .12f);
  CHECK(json(light).get<Light>().emitterRadius == .12f);
  auto legacy = json(light);
  legacy.erase("emitterRadius");
  CHECK(legacy.get<Light>().emitterRadius == .05f);
}

TEST_CASE("Placed and attached lights share relief independently of shadow maps")
{
  using namespace cave;
  for (auto type : {LightType::Point,LightType::Spot}) {
    PlayerLight lamp;
    lamp.lightType=type;
    lamp.spotAngleDeg=120.f;
    lamp.spotSoftness=0.f;
    lamp.castShadows=false;
    lamp.heightFieldShadows=true;
    ActorAsset asset;
    asset.components.push_back(lamp);
    const auto saved=json(asset).get<ActorAsset>();
    REQUIRE(Find<PlayerLight>(saved));
    const auto attached=CameraLight(*Find<PlayerLight>(saved),{},0,0);
    const auto placed=json(attached).get<Light>();
    CHECK(placed.type==type);
    CHECK(placed.heightFieldShadows);
    CHECK_FALSE(placed.castShadows);
    CHECK(placed.spotAngleDeg==120.f);
    CHECK(placed.spotSoftness==0.f);
    auto old=json(placed);
    old.erase("heightFieldShadows");
    CHECK_FALSE(old.get<Light>().heightFieldShadows);
  }
}

TEST_CASE("Grazing Carver receivers converge to the tangent at the PCSS slope limit")
{
  using shadow_math::SunFacetWeight;
  const float limit=1.f/std::sqrt(17.f);
  CHECK(SunFacetWeight(-.1f)==0);
  CHECK(SunFacetWeight(0.f)==0);
  CHECK(SunFacetWeight(limit*.5f)==doctest::Approx(.5f));
  CHECK(SunFacetWeight(limit)==doctest::Approx(1.f));
  CHECK(SunFacetWeight(.75f)==1);
}

TEST_CASE("Moving flashlight cone gates indirect light and point lights stay omnidirectional")
{
  using namespace shadow_math;
  CHECK(BounceCone(-1, -2, 0) == 1);
  CHECK(BounceCone(1, 0.8f, 0.95f) == 1);
  CHECK(BounceCone(0.7f, 0.8f, 0.95f) == 0);
  CHECK(BounceCone(0.9f, 0.9f, 0.9f) == 1);
  CHECK(BounceCone(0.875f, 0.8f, 0.95f) == doctest::Approx(0.5));
  CHECK(BounceAttenuation(5, 5, 1) == 0);
  CHECK(BounceAttenuation(2, 5, 1) > BounceAttenuation(2, 5, 2));
}

TEST_CASE("Sun depth alone separates a sealed Carver chamber, a CSG opening and a standalone lid")
{
  using namespace cave::carver;
  Layout layout;
  Chamber room;
  room.id = layout.NewId();
  room.pos = {-12,0,0};
  room.radius = 4;
  room.height = 5;
  room.shell.mode = RockMode::Buried;
  layout.chambers.push_back(room);
  CaveMesher mesher;
  mesher.Update(layout);
  REQUIRE_FALSE(mesher.Chunks().empty());
  Scene scene;
  auto box = [&](BrushType type, float y, glm::vec3 scale) {
    Object o;
    o.id = scene.NewId();
    o.brushType = type;
    o.transform.position = {0,y,0};
    o.transform.scale = scale;
    scene.objects.push_back(o);
  };
  box(BrushType::Standalone,-0.5f,{8,1,8});
  box(BrushType::Additive,4,{8,1,8});
  box(BrushType::Subtractive,4,{2,2,2});
  for (bool covered : {false,true}) {
    if (covered) box(BrushType::Standalone,5,{3,0.1f,3});
    WorldLighting world(scene,mesher.Chunks());
    // Build the triangle BVH. No sky probes are generated or read.
    REQUIRE(world.SolveSurfels(1.f,SurfelLighting{}));
    for (float x : {-12.f,0.f,2.f}) {
      int lit = 0;
      for (int i = -2; i <= 2; ++i)
        for (int j = -2; j <= 2; ++j) {
          // First intersection from the sun, just like a depth texel.
          const glm::vec3 start(x+0.02f*i+0.003f,10.f,0.02f*j+0.007f);
          float distance = 20;
          glm::vec3 normal{}, color{};
          REQUIRE(world.ClosestSurface(start,{0,-1,0},distance,normal,color));
          REQUIRE(distance < 20);
          // The floor is ten metres down. Anything nearer to the sun shades it.
          const bool reaches = distance > 10 - .005f;
          // Sample the air one metre above the floor under the same map.
          // The cut admits sunlight until the standalone lid covers it.
          if (x>=0) {
            float air=fog_test::FogVisibility(9.f/20,distance/20,.005f/20);
            CHECK(air==(x==0 && !covered ? 1.f : 0.f));
            CHECK(air==(reaches ? 1.f : 0.f));
          }
          lit += reaches;
        }
      CHECK(lit == (x == 0 && !covered ? 25 : 0));
    }
  }
}

TEST_CASE("Hybrid lighting crossfades placed emitters while preserving flashlight bounce")
{
  using namespace shadow_math;
  CHECK(SurfaceWeight(0) == 0);
  CHECK(SurfaceWeight(1) == 1);
  const float partial = SurfaceWeight(0.13f);
  CHECK(partial == doctest::Approx(0.5));
  for (const auto coverage : {0.f,partial,1.f}) {
    CHECK(DynamicBounceWeight(coverage,0,1,3) == 1);
    CHECK(DynamicBounceWeight(coverage,1,1,3) + coverage == doctest::Approx(1));
    CHECK(DynamicBounceWeight(coverage,2,1,3) + coverage == doctest::Approx(1));
    CHECK(DynamicBounceWeight(coverage,3,1,3) == 1);
  }
}
TEST_CASE("Fine and coarse masks retain independent donor and receiver membership") {
  auto grid=std::make_unique<cave::ForwardGrid>();
  grid->Insert({1,1,1},.8f,255,{0,0,0,-2});
  grid->Insert({5,1,1},.8f,31,{0,0,0,-2});
  constexpr int center=8+16*8+256*8;
  CHECK(grid->fine.cells[center][7]==0x80000000u);
  CHECK(grid->fine.cells[center][0]==0);
  CHECK(grid->fine.cells[center+2][0]==0x80000000u);
  CHECK(grid->fine.cells[center+2][7]==0);
  CHECK(grid->coarse.cells[center][0]==0x80000000u);
  CHECK(grid->coarse.cells[center][7]==0x80000000u);
  grid->Insert({-64,-64,-64},.1f,32,{0,0,0,-2});
  CHECK(grid->coarse.cells[0][1]==1);
}

TEST_CASE("Fog rejects backward cones before spending a packed slot") {
  cave::FogGrid grid{};
  for(unsigned i=0;i<12;++i) grid.Insert({8,8,8},10,i,{0,0,1,.95f});
  grid.Insert({8,8,8},10,255,{0,0,-1,.95f});
  auto cell=grid.cells[8+16*8+256*4];
  CHECK(cell.x==1);
  CHECK(cell.y==255);
  CHECK(grid.cells[8+16*8+256*12].x==12);
}

TEST_CASE("Local receiver pruning preserves seams, donor reach and original face numbers") {
  cave::LocalReceivers receivers;
  glm::vec4 sphere(0,0,0,10);
  receivers.Include(4,true,sphere,{5,0,0},{6,1,1},0);
  REQUIRE(receivers.needed[4]);
  for(int i=5;i<10;++i) CHECK_FALSE(receivers.needed[i]);
  receivers.Include(4,true,sphere,{5,4.6f,0},{5,4.6f,0},0);
  CHECK(receivers.needed[6]);
  receivers.Include(4,true,sphere,{0,0,-12},{1,1,-11},0);
  CHECK_FALSE(receivers.needed[9]);
  receivers.Include(4,true,sphere,{0,0,-12},{1,1,-11},3);
  CHECK(receivers.needed[9]);
  cave::LocalShadows atlas;
  std::fill_n(atlas.needed.begin()+4,6,true);
  receivers.needed[20]=true; // of no lamp
  CHECK(receivers.Prune(atlas)==3);
  CHECK(atlas.Count()==3);
  CHECK(atlas.needed[9]);
  CHECK_FALSE(atlas.needed[5]);
  CHECK_FALSE(atlas.needed[20]);
}

TEST_CASE("The cache of static tiles keeps its hits, never overlaps and gives up when it is full") {
  constexpr int cells=16; // of a texture 1024 wide
  cave::StaticTiles cache;
  const auto rest=[&] {for(auto& slot:cache.slots) slot.busy=false;};
  CHECK(cache.Reserve(3,4,cells,true)==-1); // nothing is drawn yet
  CHECK(cache.Reserve(3,4,cells,false)==0);
  CHECK(cache.Reserve(7,1,cells,false)==4);
  CHECK(cache.Reserve(8,4,cells,false)==8);
  CHECK(cache.Reserve(9,4,cells,false)==12);
  CHECK(cache.Reserve(10,4,cells,false)==-1);
  CHECK(cache.Reserve(11,1,cells,false)==5);
  CHECK(cache.Reserve(12,64,cells,false)==-1);
  rest();
  // Only the same size is a hit. The first idle place gives way, not one in use.
  CHECK(cache.Reserve(3,1,cells,true)==-1);
  CHECK(cache.Reserve(3,4,cells,true)==0);
  CHECK(cache.Reserve(10,4,cells,false)==4);
  CHECK(cache.slots[7].cell==-1);
  CHECK(cache.slots[11].cell==-1);
  CHECK(cache.slots[8].cell==8);
  // Free cells go first.
  rest();
  cache.slots[8]={};
  CHECK(cache.Reserve(20,1,cells,false)==8);
  CHECK(cache.slots[3].cell==0);
  // Corners follow the runs of cells.
  for(int run:{1,4,16}) for(int at=0;at<64;at+=run) {
    const int width=cave::LocalShadows::Cell*(run==1 ? 1 : run==4 ? 2 : 4);
    const auto corner=cave::LocalShadows::Corner(at);
    CHECK(corner.x%width==0);
    CHECK(corner.y%width==0);
    for(int k=0;k<run;++k) {
      const auto in=cave::LocalShadows::Corner(at+k)-corner;
      CHECK(glm::all(glm::greaterThanEqual(in,glm::ivec2(0))));
      CHECK(glm::all(glm::lessThan(in,glm::ivec2(width))));
    }
  }
}

TEST_CASE("Floor mist integrates in either direction and across split steps") {
  using fog_test::MistAverage;
  CHECK(MistAverage(0,0)==1);
  CHECK(MistAverage(2,2)==doctest::Approx(std::exp(-2.f)));
  CHECK(MistAverage(0,10)==doctest::Approx((1.f-std::exp(-10.f))/10.f));
  CHECK(MistAverage(10,0)==MistAverage(0,10));
  CHECK(MistAverage(1,3)==doctest::Approx(.5f*(MistAverage(1,2)+MistAverage(2,3))));
}

TEST_CASE("Only fixed imported geometry and terrain reserve standalone cluster commands") {
  using namespace cave;
  GpuMesh mesh;
  mesh.indexCount=1200;
  mesh.clusters=std::make_shared<std::vector<ClusterRange>>();
  DrawItem item;
  item.mesh=&mesh;
  item.staticImport=true;
  item.model[3].x=15;
  item.surfaceOwner=42;
  CHECK(ClusterCandidate(item,true));
  CHECK_FALSE(ClusterCandidate(item,false));
  auto other=item;
  other.model[3].x=18;
  for(bool imports:{false,true}) {
    std::vector<DrawCandidate> input{{10,&item},{12,&other}};
    std::vector<DrawBatch> out;
    BatchStats stats;
    PlanVisible(input,out,stats,true,true,imports);
    CHECK(out.size()==(imports?2:1));
    CHECK(out.front().instances==(imports?1:2));
  }
  item.staticImport=false;
  CHECK_FALSE(ClusterCandidate(item,true));
  item.staticSurface=item.solidBehind=true;
  item.model=glm::mat4(1);
  CHECK(ClusterCandidate(item,false));
}

TEST_CASE("35Q split only mapped camera clusters at their leaf to parent boundary") {
  using namespace cave;
  SceneTable table;
  table.records.resize(5);
  table.Begin(1);
  REQUIRE(table.Reserve(0,5));
  SceneSpan span{1,4};
  for(unsigned j=0;j<5;++j) {
    auto& r=table.records[j];
    r.hi.w=j<3?1.f:float(j-1);
    r.group.w=SceneTable::linked | SceneTable::ClusterFlags(true,true,true) |
              (SceneTable::TerrainCode(41,8700)<<2);
    CHECK((r.group.w>>2)+8703-SceneTable::vertexBias==44);
  }
  CHECK(table.TerrainSplit(span,true)==2);
  CHECK(table.TerrainSplit(span,false)==0);
  CHECK(table.TerrainSplit({1,2},true)==0);
  CHECK(table.TerrainSplit({3,2},true)==0);
  CHECK(table.TerrainSplit({3,3},true)==0);
  table.records[1].group.w|=SceneTable::ClusterFlags(true,true);
  CHECK(table.TerrainSplit(span,true)==0);
  table.records[1].group.w&=~SceneTable::keepLeaves;
  table.records[4].hi.w=1.f;
  CHECK(table.TerrainSplit(span,true)==0);
}

TEST_CASE("Persistent scene records tell a rewrite in place from a rebuild") {
  using namespace cave;
  using Change=ItemMemory::Change;
  GpuMesh mesh;
  mesh.indexCount=6;
  mesh.vertexCount=4;
  mesh.shadowRevision=1;
  mesh.boundsMax=glm::vec3(1);
  SunCover cover;
  DrawItem item;
  item.mesh=&mesh;
  item.materialName="Stone";
  ItemMemory memory;
  memory.Store(item,0,0,&cover);
  CHECK(memory.Compare(item,0,0,&cover)==Change::None);
  auto moved=item;
  moved.model[3].x=2;
  CHECK(memory.Compare(moved,0,0,&cover)==Change::Look);
  moved=item;
  moved.albedo.x=.1f;
  CHECK(memory.Compare(moved,0,0,&cover)==Change::Look);
  // A new material, class or shadow role changes the run it belongs to.
  moved=item;
  moved.materialName="Moss";
  CHECK(memory.Compare(moved,0,0,&cover)==Change::Shape);
  moved=item;
  moved.castShadows=false;
  CHECK(memory.Compare(moved,0,0,&cover)==Change::Shape);
  CHECK(memory.Compare(item,1,0,&cover)==Change::Shape);
  // Skinning rewrites the same buffers. A replaced mesh may share the address.
  mesh.shadowRevision=2;
  CHECK(memory.Compare(item,0,0,&cover)==Change::Look);
  mesh.pageFirst=3;
  CHECK(memory.Compare(item,0,0,&cover)==Change::Shape);
}
