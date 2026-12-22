// Included at the end of WorldLighting::SolveSurfels.
using Field=ReflectionField;
static_assert(Field::limit>=ReflectionProbe::limit);
auto field=std::make_shared<Field>();
field->data.resize(Field::header);
auto add=[&](const Transform& tr,bool manual,unsigned id=0,V origin={}) {
  auto p=manual ? tr.position:origin;
  if(field->count>=Field::limit || !glm::all(glm::lessThan(glm::abs(p),V(1e7f)))) return;
  const auto axes=RotationMatrix(tr.rotationDeg);
  const auto half=glm::clamp(tr.scale*.5f,V(.05f),V(10000));
  // A probe dropped on a prop may be enclosed by it. Look for exits
  // in multiple directions before moving the ray origin into nearby air.
  {
    auto exits=[&](V q,V& best,unsigned& owner) {
      int count=0;
      float shortest=3.f;
      for(int i=0;i<6;++i) {
        V d(0),n;
        d[i/2]=i%2?-1.f:1.f;
        float t=3.f;
        bool inside=false;
        uint32_t batch=0;
        if(!Trace(0,q,d,d,t,&n,nullptr,&inside,&batch) || !inside) continue;
        const auto& id=result->batches[batch]->owner;
        if(count==0) owner=id.source==SurfelSource::Standalone ? id.id : 0;
        else if(id.source!=SurfelSource::Standalone || owner!=id.id) owner=0;
        ++count;
        V candidate=q+d*(t+.15f);
        float clearance=.149f;
        V local=glm::transpose(axes)*(candidate-tr.position);
        if(t<shortest && glm::all(glm::lessThan(glm::abs(local),half)) &&
           !Occluded(q+d*(t+.001f),d,clearance)) {
          best=candidate;
          shortest=t;
        }
      }
      return count;
    };
    V candidate=p,unused=p;
    unsigned owner=0,ignored=0;
    if(exits(p,candidate,owner)>=4) {
      if(!manual || candidate==p || exits(candidate,unused,ignored)>=4) return;
      // A probe authored inside a compact prop captures the surroundings
      // of that prop. Keep room meshes, other instances and GI intact.
      Aabb bounds;
      if(owner) for(const auto& batch:result->batches)
        if(batch->owner.source==SurfelSource::Standalone && batch->owner.id==owner)
          bounds.Expand(batch->bounds);
      if(bounds.Valid() && glm::length(bounds.max-bounds.min)<=4.f)
        field->excludedOwner[field->count]=owner;
      p=candidate;
      ++field->relocated;
    }
  }
  field->probeId[field->count]=id;
  const unsigned base=field->count++*4;
  field->data[base]=glm::vec4(p,manual?1.f:0.f);
  for(int k=0;k<3;++k) field->data[base+k+1]=glm::vec4(axes[k]/half[k],tr.position[k]);
};
for(const auto& probe:env.captures) {
  if(stopped()) return {};
  if(probe.enabled) add(probe.transform,true,probe.id);
}

// Classify a bounded graph of supported air samples. This is recomputed
// only when refreshing captures, never in the frame loop.
if(env.automatic && field->count<Field::limit && !samples.empty()) {
  constexpr unsigned budget=192;
  using Space=Field::Space;
  using Site=CaveSdf::PassageSite;
  using Arcs=std::bitset<Site::limit>;
  static_assert(Site::limit<=budget/4);
  struct Demand { V point; float weight; };
  struct Candidate {
    V p,center,half;
    Space type;
    float quality;
    std::bitset<budget> visible;
    float yaw=0;
    unsigned route=0;
    Arcs arcs{};
    unsigned region=0;
    bool used=false,sphere=false;
  };
  static_assert(budget*(sizeof(Candidate)+sizeof(Demand)+2*sizeof(unsigned))+
                2*Site::limit*sizeof(Site)<32768);
  std::array<Site,Site::limit> sites{};
  unsigned siteCount=0;
  std::vector<Candidate> candidates;
  std::vector<Demand> targets;
  candidates.reserve(budget);
  targets.reserve(budget);
  auto reciprocal=[](V d) {
    V inv(0);
    for(int i=0;i<3;++i) if(d[i]!=0) inv[i]=1.f/d[i];
    return inv;
  };
  auto fit=[&](V p,const Site* site) {
    if(InRock(p,.5f)) return;
    const float yaw=site ? site->yaw : 0.f;
    const auto axes=site ? RotationMatrix(V(0,yaw,0)) : glm::mat3(1);
    V normal{},floor{};
    V lo{},hi{};
    unsigned sides=0;
    float clearance=1.4f;
    // Use the middle of five distances on each face. Looking through a
    // doorway or hitting a thin pole must not resize an entire room.
    for(unsigned i=0;i<6;++i) {
      const unsigned axis=i/2;
      const V dir=(i%2?-1.f:1.f)*axes[axis];
      const V inv=reciprocal(dir);
      bool inside=false;
      float depths[5]={9,9,9,9,9};
      const bool hit=Trace(0,p,dir,inv,depths[0],&normal,nullptr,&inside);
      if(inside || depths[0]<.32f || (i==3 && (!hit || depths[0]>4 || normal.y<.45f))) return;
      if(i==3) floor=p+dir*depths[0]+bias*normal;
      clearance=std::min(clearance,depths[0]);
      for(unsigned k=0;k<4;++k) {
        const unsigned side=(axis+1+k/2)%3;
        const V ray=dir+(k%2?-.24f:.24f)*axes[side];
        // Axis distance, not Euclidean distance, is the desired extent.
        Trace(0,p,ray,reciprocal(ray),depths[k+1],&normal);
      }
      // A single downward hit can balance a capture on a thin partition
      // and spuriously connect the rooms on its two sides. Require broad
      // support near the same height using four offset foot points.
      if(i==3) {
        unsigned support=0;
        for(float x:{-.28f,.28f}) for(float z:{-.28f,.28f}) {
          const V q=p+axes*V(x,0,z);
          float down=depths[0]+.45f;
          if(Clear(*this,p,q) && Trace(0,q,dir,inv,down,&normal) &&
             normal.y>=.45f && std::abs(down-depths[0])<.45f) ++support;
        }
        if(support<3) return;
      }
      std::sort(depths,depths+5);
      (i%2?lo:hi)[axis]=depths[2];
      if(depths[2]<9) ++sides;
    }
    const auto span=hi+lo;
    const float narrow=std::min(span.x,span.z),wide=std::max(span.x,span.z);
    if(span.y<1.6f || narrow<1.2f) return; // Avoid small holes in props.
    const Space type=site || (wide>1.8f*narrow && narrow<6) ? Space::Passage :
                     hi.y<9 && sides>=4 ? Space::Room : Space::Open;
    // Extend just past the fitted walls so the shader's outer fade
    // includes receivers on them. Cubemap depth still rejects occluded hits.
    const V margin=glm::min(V(1.5f),span*.15f);
    const V half=.5f*span+margin;
    candidates.push_back({p,p+axes*(.5f*(hi-lo)),half,type,.4f*sides+clearance,{},yaw,site?site->route:0});
    if(site) {
      sites[siteCount++]=*site;
      targets.push_back({floor,1.f});
    }
  };
  // Only validated anchors spend slots. Failed or absent passages leave
  // the original surface distribution and candidate statistics unchanged.
  for(const auto& site:passages_) {
    if(stopped()) return {};
    fit(site.p,&site);
  }
  auto propose=[&](const Sample& s) {
    const V n=s.surface->normal;
    V p=s.Origin(),normal{};
    float weight=1;
    const auto part=sources_.find(s.owner->owner);
    if(part!=sources_.end()) {
      const auto& m=materials_[part->second.material].params.pbr;
      weight+=4*glm::clamp(1-1.6f*m.x,0.f,1.f)+2*m.y;
    }
    targets.push_back({p,weight});
    if(s.owner->owner.source==SurfelSource::Carver) return;
    float t=3.f;
    Trace(0,p,n,reciprocal(n),t,&normal);
    if(t>=.7f) fit(p+n*std::min(1.4f,t*.45f),nullptr);
  };
  // At most half the slots sample distinct non-terrain owners. This lets
  // a small mirror compete with a floor. Distribute the remaining slots.
  size_t owners=0,offset=0;
  for(const auto& b:result->batches)
    if(!b->samples.empty() && b->owner.source!=SurfelSource::Carver) ++owners;
  // A fixed lattice in world space survives surfel density changes, paint
  // splits and edits to other chunks. Search only cells supported by real
  // Carver faces. A covered ceiling or wall is as useful as a floor.
  constexpr float pitch=Field::autoSpacing,radius=1.5f*pitch;
  constexpr size_t chunkCap=4096,gridCap=4*chunkCap;
  struct Cell { V p,q,n; float cost; };
  struct Grid {
    V p,q;
    Space type;
    float quality,distance;
    unsigned chunk;
  };
  using Entry=decltype(sources_)::value_type;
  constexpr size_t partCap=32768;
  static_assert(partCap*sizeof(const Entry*)+gridCap*sizeof(Grid)+64*sizeof(Cell)<(1u<<20));
  std::vector<const Entry*> parts;
  parts.reserve(std::min(sources_.size(),partCap));
  for(const auto& source:sources_)
    if(source.first.source==SurfelSource::Carver && parts.size()<partCap) parts.push_back(&source);
  auto key=[](const Entry* part) {
    const auto& o=part->first;
    return std::array{o.x,o.y,o.z};
  };
  std::sort(parts.begin(),parts.end(),[&](auto a,auto b) {
    return std::pair{key(a),a->first.id}<std::pair{key(b),b->first.id};
  });
  for(size_t i=0;i<parts.size();++i)
    if(!i || key(parts[i])!=key(parts[i-1])) ++field->rockChunks;
  std::vector<Grid> grid;
  // Give every chunk a fair share, even when the first chunk spans many cells.
  const auto share=std::min<size_t>(64,gridCap/std::max(1u,field->rockChunks));
  grid.reserve(std::min(gridCap,share*field->rockChunks));
  unsigned chunk=0;
  const V phase(0,1.4f,0);
  for(size_t i=0;i<parts.size() && chunk<chunkCap;++chunk) {
    std::array<Cell,64> cells;
    size_t count=0;
    const auto here=key(parts[i]);
    auto consider=[&](V point,V n) {
      const V air=point+1.4f*n;
      const V p=phase+pitch*glm::floor((air-phase)/pitch+V(.5f));
      const float cost=glm::dot(p-air,p-air);
      // Opposite sides of thin walls may round to the same cell.
      for(size_t j=0;j<count;++j) if(cells[j].p==p && glm::dot(cells[j].n,n)>.25f) {
        if(cost<cells[j].cost) cells[j]={p,point,n,cost};
        return;
      }
      if(count<cells.size()) cells[count++]={p,point,n,cost};
    };
    do {
      const auto& part=parts[i++]->second;
      for(unsigned j=0;j<part.end;++j) {
        if(!(j%256) && stopped()) return {};
        const auto t=At(part,j);
        if(t.airNormal==V(0)) continue;
        // Include the interior of large simplified triangles, even when
        // all three of their vertices lie in other cells.
        const V u=t.b-t.a,v=t.c-t.a;
        const float edge2=std::max({glm::dot(u,u),glm::dot(v,v),glm::dot(u-v,u-v)});
        const unsigned steps=edge2<=pitch*pitch*.25f?1u:
          unsigned(std::min(8.f,std::ceil(2*std::sqrt(edge2)/pitch)));
        for(unsigned a=0;a<steps;++a) for(unsigned b=0;a+b<steps;++b)
          consider(t.a+((a+1.f/3)*u+(b+1.f/3)*v)/float(steps),t.airNormal);
      }
    } while(i<parts.size() && key(parts[i])==here);
    std::stable_sort(cells.begin(),cells.begin()+count,[](const Cell& a,const Cell& b){return a.cost<b.cost;});
    const auto start=grid.size();
    for(size_t j=0;j<count && grid.size()-start<share;++j) {
      if(stopped()) return {};
      const auto& cell=cells[j];
      const V q=cell.q+bias*cell.n;
      auto accept=[&](V p) {
        if(glm::dot(p-q,cell.n)<.32f || !Clear(*this,q,p) || InRock(p,.5f)) return false;
        unsigned sides=0;
        bool ceiling=false;
        float clearance=1.4f;
        for(int a=0;a<6;++a) {
          V d(0),normal;
          d[a/2]=a%2?-1.f:1.f;
          float t=radius;
          bool inside=false;
          if(Trace(0,p,d,d,t,&normal,nullptr,&inside)) {
            if(inside || t<.32f) return false;
            clearance=std::min(clearance,t);
            ++sides;
            if(a==2) ceiling=true;
          }
        }
        const auto type=ceiling && sides>=4?Space::Room:Space::Open;
        grid.push_back({p,q,type,.4f*sides+clearance,1e30f,chunk});
        return true;
      };
      if(accept(cell.p)) continue;
      // The snapped point can be behind a partition or embedded. Keep
      // the same cell, but move the capture along its supporting normal.
      float t=3.2f;
      Trace(0,q,cell.n,reciprocal(cell.n),t);
      if(t>=.75f) accept(q+cell.n*std::min(1.4f,.45f*t));
    }
  }
  field->gridCandidates=unsigned(grid.size());
  // Reduce to the bounded visibility graph using farthest-first coverage.
  // Nearby sites merge only if the two air positions can see each other.
  auto separate=[&](V p) {
    for(auto& g:grid) if(g.distance>0) {
      const V delta=g.p-p;
      const float d2=glm::dot(delta,delta);
      if(d2<g.distance && (d2>radius*radius || Clear(*this,p,g.p)))
        g.distance=d2<.36f*pitch*pitch?0.f:d2;
    }
  };
  for(const auto& c:candidates) separate(c.p);
  const auto gridEnd=budget-std::min<size_t>(owners,budget/8);
  while(targets.size()<gridEnd) {
    if(stopped()) return {};
    Grid* best=nullptr;
    for(auto& g:grid) if(g.distance>0 && (!best ||
        std::tie(g.type,g.distance,g.quality)>std::tie(best->type,best->distance,best->quality))) best=&g;
    if(!best) break;
    targets.push_back({best->q,1.f});
    candidates.push_back({best->p,best->p,V(radius),best->type,best->quality,{}});
    candidates.back().sphere=true;
    separate(best->p);
  }
  const size_t ownerSlots=std::min({owners,size_t(budget/2),budget-targets.size()});
  size_t seen=0;
  for(const auto& b:result->batches) {
    if(stopped()) return {};
    if(!b->samples.empty() && b->owner.source!=SurfelSource::Carver) {
      if((seen+1)*ownerSlots/owners!=seen*ownerSlots/owners) {
        size_t best=offset;
        for(size_t j=offset+1;j<offset+b->samples.size();++j)
          if(samples[j].surface->normal.y>samples[best].surface->normal.y) best=j;
        propose(samples[best]);
      }
      ++seen;
    }
    offset+=b->samples.size();
  }
  const auto slots=std::min(samples.size(),budget-targets.size());
  for(size_t i=0;i<slots;++i) {
    if(stopped()) return {};
    propose(samples[(2*i+1)*samples.size()/(2*slots)]);
  }
  field->passageAttempted=unsigned(passages_.size());
  field->passageValid=siteCount;
  field->demand=unsigned(targets.size());
  field->candidates=unsigned(candidates.size());
  field->rejected=field->demand-field->candidates;
  std::sort(candidates.begin(),candidates.end(),[](const Candidate& a,const Candidate& b){
    return std::tie(a.p.x,a.p.y,a.p.z,a.route,a.yaw)<std::tie(b.p.x,b.p.y,b.p.z,b.route,b.yaw);
  });
  std::array<unsigned,budget> parent{},labels{};
  std::iota(parent.begin(),parent.end(),0u);
  auto root=[&](unsigned i) {
    while(i!=parent[i]) i=parent[i];
    return i;
  };
  for(unsigned i=0;i<candidates.size();++i) {
    if(stopped()) return {};
    auto& c=candidates[i];
    for(unsigned j=0;j<i;++j) {
      const auto a=root(i),b=root(j);
      if(a!=b && glm::distance(c.p,candidates[j].p)<18 && Clear(*this,c.p,candidates[j].p))
        parent[std::max(a,b)]=std::min(a,b);
    }
    const auto local=glm::transpose(RotationMatrix(V(0,c.yaw,0)));
    for(unsigned k=0;k<targets.size();++k) {
      const auto point=targets[k].point;
      const bool reaches=c.sphere ? glm::distance(c.p,point)<.95f*pitch :
          glm::all(glm::lessThan(glm::abs(local*(point-c.center)),c.half*.97f));
      if(reaches && Clear(*this,c.p,point))
        c.visible.set(k);
    }
    // Only count the useful body of the influence box. Near its edge the
    // shader fades to sky. An occluded bend always needs its own capture.
    for(unsigned k=0;k<siteCount;++k) {
      const auto point=sites[k].p;
      const bool reaches=c.sphere ? glm::distance(c.p,point)<.8f*radius :
          glm::all(glm::lessThan(glm::abs(local*(point-c.center)),c.half*.8f));
      if(reaches && Clear(*this,c.p,point))
        c.arcs.set(k);
    }
  }
  for(unsigned i=0;i<candidates.size();++i) {
    auto& label=labels[root(i)];
    if(!label) label=++field->regions;
    candidates[i].region=label;
  }
  std::bitset<budget> covered;
  std::bitset<budget+1> served;
  Arcs coveredArcs;
  std::bitset<Site::limit+1> assigned;
  auto insideBox=[&](unsigned k,V p,float edge=.95f) {
    const auto* rows=field->data.data()+k*4;
    if(rows[0].w<0) return glm::distance(p,V(rows[0]))<-edge*rows[0].w;
    const V local=p-V(rows[1].w,rows[2].w,rows[3].w);
    for(unsigned axis=1;axis<=3;++axis)
      if(std::abs(glm::dot(V(rows[axis]),local))>=edge) return false;
    return true;
  };
  auto mark=[&](unsigned k,std::bitset<budget> visible) {
    auto& info=field->placement[k];
    const auto fresh=visible & ~covered;
    info.added=unsigned(fresh.count());
    for(unsigned j=0;j<targets.size();++j) if(fresh[j] && targets[j].weight>1.5f) ++info.glossy;
    covered|=visible;
    field->covered=unsigned(covered.count());
  };
  for(unsigned k=0;k<field->count;++k) {
    if(stopped()) return {};
    std::bitset<budget> visible;
    for(unsigned j=0;j<targets.size();++j) if(insideBox(k,targets[j].point) &&
        Clear(*this,V(field->data[k*4]),targets[j].point)) visible.set(j);
    for(unsigned j=0;j<siteCount;++j) if(insideBox(k,sites[j].p,.8f) &&
        Clear(*this,V(field->data[k*4]),sites[j].p)) coveredArcs.set(j);
    mark(k,visible);
  }
  // Give uncovered routes first choice of at most half the remaining slots.
  // Then all sites compete on surface benefit and remaining visible length.
  const unsigned priorityEnd=field->count+(Field::limit-field->count+1)/2;
  unsigned compared=0;
  while(field->count<Field::limit) {
    if(stopped()) return {};
    Candidate* best=nullptr;
    std::tuple<bool,float,bool,float> score{};
    for(auto& c:candidates) {
      if(c.used) continue;
      for(unsigned k=compared;k<field->count;++k) {
        V origin(field->data[k*4]);
        if(!insideBox(k,c.p) || !Clear(*this,origin,c.p)) continue;
        served.set(c.region);
        if(glm::distance(c.p,origin)<2.f) c.used=true;
      }
    }
    for(auto& c:candidates) {
      if(c.used) continue;
      // The route obligation is independent of surface demand and graph
      // connectivity. A room can see a floor yet miss the air above it.
      float arc=0;
      if(c.route) for(unsigned j=0;j<siteCount;++j)
        if(c.arcs[j] && !coveredArcs[j] && sites[j].route==c.route) arc+=sites[j].metres;
      const auto fresh=c.visible & ~covered;
      if(fresh.none() && arc==0) continue;
      float benefit=0;
      for(unsigned j=0;j<targets.size();++j) if(fresh[j]) benefit+=targets[j].weight;
      const bool first=field->count<priorityEnd && arc>0 && !assigned[c.route];
      const float gain=benefit+c.quality+(served[c.region]?0.f:4.f);
      const auto rank=std::tuple{first,first?arc:0.f,c.type==Space::Room,gain+arc};
      if(!best || rank>score) {best=&c;score=rank;}
    }
    if(!best) break;
    compared=field->count;
    best->used=true;
    add({best->center,V(0,best->yaw,0),2.f*best->half},false,0,best->p);
    if(field->count==compared) continue;
    if(best->sphere) {
      field->data[4*compared].w=-radius;
      ++field->gridPlaced;
    }
    field->placement[compared]={best->type,best->region};
    served.set(best->region);
    coveredArcs|=best->arcs;
    if(best->route) assigned.set(best->route);
    mark(compared,best->visible);
  }
  field->passageCovered=unsigned(coveredArcs.count());
  // Report only chunks with at least one visible, supported surface
  // inside the useful influence of a published capture.
  std::bitset<chunkCap> reached;
  for(const auto& g:grid) if(!reached[g.chunk]) {
    if(stopped()) return {};
    for(unsigned k=0;k<field->count;++k) if(insideBox(k,g.q,.9f) &&
        Clear(*this,V(field->data[k*4]),g.q)) {
      reached.set(g.chunk);
      break;
    }
  }
  field->coveredChunks=unsigned(reached.count());
}

field->data.reserve(Field::header+size_t(field->count)*Field::stride);
const float giIntensity=std::clamp(env.reflectionGIIntensity,0.f,4.f);
// World-axis cubemaps. This ordering matches ReflectionUV in mesh.hlsl.
for(unsigned k=0;k<field->count;++k) {
  if(stopped()) return {};
  const V p(field->data[k*4]);
  // Orientation and extent affect projection only. Reuse world-axis rays
  // for identical centres when the lighting and geometry are unchanged.
  if(refresh && !captureGI && !env.forceCaptures && previous->reflections && previous->reflections->Valid()) {
    const auto& old=*previous->reflections;
    unsigned match=0;
    while(match<old.count && (V(old.data[4*match])!=p ||
          field->excludedOwner[k]!=old.excludedOwner[match])) ++match;
    if(match<old.count) {
      ++field->reused;
      field->carverHits[k]=old.carverHits[match];
      auto first=old.data.begin()+Field::header+Field::stride*match;
      field->data.insert(field->data.end(),first,first+Field::stride);
      continue;
    }
  }
  std::vector<uint8_t> exclude;
  if(const unsigned owner=field->excludedOwner[k]) {
    for(const auto& batch:result->batches)
      exclude.push_back(batch->owner.source==SurfelSource::Standalone && batch->owner.id==owner);
  }
  const float reach=reflectionBounds_.Valid() ?
    glm::length(glm::max(glm::abs(p-reflectionBounds_.min),glm::abs(p-reflectionBounds_.max)))+1.f : 1.f;
  for(unsigned face=0;face<6;++face) {
    const unsigned axis=face/2;
    size_t base=field->data.size();
    for(unsigned y=0;y<Field::side;++y) {
      if(stopped()) return {};
      for(unsigned x=0;x<Field::side;++x) {
        V d(0);
        d[axis]=face%2 ? -1.f : 1.f;
        d[(axis+1)%3]=(2.f*x+1)/Field::side-1;
        d[(axis+2)%3]=(2.f*y+1)/Field::side-1;
        d=glm::normalize(d);
        float t=reach;
        V n(0),radiance(0);
        uint32_t batch=0;
        SurfaceSample material{};
        if(!Trace(0,p,d,1.f/d,t,&n,nullptr,nullptr,&batch,exclude.empty()?nullptr:exclude.data(),
                  &material,true)) {
          radiance=d.y>=0 ? glm::mix(env.skyHorizon,env.skyTop,std::sqrt(d.y))
                          : glm::mix(env.skyHorizon,env.ground,std::min(1.f,-6*d.y));
          t=60000.f;
        } else if(n!=V(0)) {
          const bool hasBatch=batch<result->batches.size();
          if(hasBatch && result->batches[batch]->owner.source==SurfelSource::Carver) ++field->carverHits[k];
          const V point=p+d*t;
          if(captureGI || !hasBatch) {
            // The probe field is already cosine-convolved. Apply receiver
            // albedo once, with no donor lookup or recursive reflections.
            V indirect(0);
            if(captureGI && giIntensity>0) ReadStaticProbeGI(*captureGI,point,n,indirect);
            radiance=material.emission+material.diffuse*(captureDirect(point+bias*n,n)+giIntensity*indirect);
          } else {
            const auto j=index.Find(batch,point,n);
            if(j!=miss) {
              const auto& hit=samples[j];
              const auto& l=*hit.light;
              radiance=hit.surface->emission+hit.surface->diffuse*(l.direct+l.first+l.second);
            }
          }
        }
        field->data.emplace_back(glm::clamp(radiance,V(0),V(60000)),std::min(t,60000.f));
      }
    }
    for(unsigned size=Field::side;size>1;size/=2) {
      for(unsigned y=0;y<size;y+=2) for(unsigned x=0;x<size;x+=2) {
        size_t i=base+y*size+x;
        auto& v=field->data;
        v.push_back(.25f*(v[i]+v[i+1]+v[i+size]+v[i+size+1]));
      }
      base+=size*size;
    }
  }
  auto* cube=field->data.data()+Field::header+Field::stride*k;
  const float mean=probe::MeanLuminance(cube);
  if(!probe::Prefilter(cube,stopped)) return {};
  cube[REFLECTION_MEAN_INDEX].w=mean;
}
return field->Valid() ? field : nullptr;
