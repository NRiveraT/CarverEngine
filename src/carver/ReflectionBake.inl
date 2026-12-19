// Included at the end of WorldLighting::SolveSurfels.
using Field=ReflectionField;
static_assert(Field::limit==ReflectionProbe::limit);
auto field=std::make_shared<Field>();
field->data.reserve(Field::header+Field::stride*Field::limit);
field->data.resize(Field::header);
auto add=[&](const Transform& tr,bool manual,unsigned id=0) {
  auto p=tr.position;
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
for(const auto& probe:env.captures) if(probe.enabled) add(probe.transform,true,probe.id);

// Select uncovered air spaces. An intervening wall breaks proximity,
// so adjacent rooms can receive separate captures.
if(env.automatic) {
  const size_t step=std::max<size_t>(1,(samples.size()+191)/192);
  std::vector<V> candidates;
  for(size_t i=0;i<samples.size();i+=step) {
    if(stopped()) return {};
    const auto& s=samples[i];
    auto n=s.surface->normal;
    auto p=s.Origin();
    float t=3.f;
    if(Occluded(p,n,t)) {
      // Occluded only promises any hit. Use nearest for placement.
      V normal,color;
      t=3.f;
      ClosestSurface(p,n,t,normal,color);
    }
    if(t<.6f) continue;
    p+=n*std::min(1.4f,t*.45f);
    if(!InRock(p,.5f)) candidates.push_back(p);
  }
  const unsigned target=Field::limit;
  std::vector<float> separation(candidates.size(),1e6f);
  unsigned compared=0;
  while(field->count<target && !candidates.empty()) {
    if(stopped()) return {};
    size_t best=0;
    for(size_t i=0;i<candidates.size();++i) {
      for(unsigned k=compared;k<field->count;++k) {
        V q(field->data[k*4]);
        float d=glm::distance(q,candidates[i]);
        if(d<separation[i] && Clear(*this,q,candidates[i])) separation[i]=d;
      }
      if(separation[i]>separation[best]) best=i;
    }
    if(separation[best]<1.5f) break;
    compared=field->count;
    separation[best]=0;
    add({candidates[best],V(0),V(18)},false);
    if(field->count==compared) {
      candidates.erase(candidates.begin()+best);
      separation.erase(separation.begin()+best);
    }
  }
}

// World-axis cubemaps. This ordering matches ReflectionUV in mesh.hlsl.
for(unsigned k=0;k<field->count;++k) {
  const V p(field->data[k*4]);
  // Orientation and extent affect projection only. Reuse world-axis rays
  // for identical centres when the lighting and geometry are unchanged.
  if(refresh && previous->reflections && previous->reflections->Valid()) {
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
  const float reach=farDistance+glm::distance(p,bounds_.min);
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
        if(!Trace(0,p,d,1.f/d,t,&n,nullptr,nullptr,&batch,exclude.empty()?nullptr:exclude.data())) {
          radiance=d.y>=0 ? glm::mix(env.skyHorizon,env.skyTop,std::sqrt(d.y))
                          : glm::mix(env.skyHorizon,env.ground,std::min(1.f,-6*d.y));
          t=60000.f;
        } else if(n!=V(0) && batch<result->batches.size() && !result->batches[batch]->samples.empty()) {
          if(result->batches[batch]->owner.source==SurfelSource::Carver) ++field->carverHits[k];
          const auto j=index.Find(batch,p+d*t,n);
          if(j!=miss) {
            const auto& hit=samples[j];
            const auto& l=*hit.light;
            radiance=hit.surface->emission+hit.surface->diffuse*(l.direct+l.first+l.second);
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
  if(!probe::Prefilter(cube,stopped)) return {};
}
return field->Valid() ? field : nullptr;
