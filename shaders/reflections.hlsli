#include "reflection_layout.hlsli"
// Layout matches ReflectionField. Directions stay in world space even
// for rotated influence boxes. Blend at most two nearby reflections.
// Read mask bits as integers, including bit patterns that encode NaNs.
[[vk::binding(17,2)]] StructuredBuffer<uint4> captures : register(t17,space2);
float4 ProbeData(uint index) {return asfloat(captures[index]);}
uint4 ProbeCandidates(float3 world,uint count) {
  if(count<=REFLECTION_DIRECT_COUNT) return uint4((1u<<count)-1u,0,0,0);
  uint grid=REFLECTION_HEADER+count*REFLECTION_STRIDE;
  float3 local=(world-ProbeData(grid).xyz)*ProbeData(grid+1).xyz;
  uint3 cell=uint3(clamp(local,0,float(REFLECTION_GRID_SIDE-1u)));
  return captures[grid+2+cell.x+REFLECTION_GRID_SIDE*(cell.y+REFLECTION_GRID_SIDE*cell.z)];
}
uint ReflectionUV(uint probe,float3 d,out float2 uv) {
  uint face=PointFace(d);
  uint axis=face/2;
  uv=saturate(.5+.5*float2(d[(axis+1)%3],d[(axis+2)%3])/max(1e-6,abs(d[axis])));
  return REFLECTION_HEADER+probe*REFLECTION_STRIDE+face*REFLECTION_FACE_SIZE;
}
// Sky has no finite box intersection. Use the uncorrected direction
// for sky texels at the mirror mip, including mixed silhouette taps.
float3 ProbeTap(uint index,uint level,float3 sky) {
  float4 tap=ProbeData(index);
  return level==0 && tap.w>=60000 ? sky : tap.rgb;
}
// Same cyclic axes as probe::SampleLevel. Only the outer half texel
// needs a neighbour. At a corner the missing tap averages three faces.
uint Adjacent(uint base,uint face,int2 xy,int size) {
  int edge=(face&1)?0:size-1;
  int2 q=clamp(xy,0,size-1);
  if(xy.x<0 || xy.x>=size) {
    uint next=2*((face/2+1)%3)+(xy.x<0?1:0);
    return base+(next-face)*REFLECTION_FACE_SIZE+edge*size+q.y;
  }
  if(xy.y<0 || xy.y>=size) {
    uint next=2*((face/2+2)%3)+(xy.y<0?1:0);
    return base+(next-face)*REFLECTION_FACE_SIZE+q.x*size+edge;
  }
  return base+q.y*size+q.x;
}
void CubeFootprint(uint start,float2 uv,uint level,out uint4 taps,out float4 w) {
  int size=int(32u>>level);
  uint base=start+((1024-size*size)*4)/3;
  float2 p=uv*size-.5;
  int2 a=int2(floor(p));
  float2 t=frac(p);
  w=float4(1-t.x,t.x,1-t.x,t.x)*float4(1-t.y,1-t.y,t.y,t.y);
  bool2 outside=(a<0)|(a+1>=size);
  [branch] if(!any(outside)) {
    taps=base+a.y*size+a.x+uint4(0,1,size,size+1);
  } else {
    uint face=((start-REFLECTION_HEADER)/REFLECTION_FACE_SIZE)%6;
    taps=uint4(Adjacent(base,face,a,size),Adjacent(base,face,a+int2(1,0),size),
               Adjacent(base,face,a+int2(0,1),size),Adjacent(base,face,a+1,size));
    if(all(outside)) {
      uint missing=(a.x<0?0:1)+(a.y<0?0:2);
      w+=w[missing]/3;
      w[missing]=0;
    }
  }
}
float3 RadianceMip(uint start,float2 uv,uint level,float3 sky) {
  uint4 taps;
  float4 w;
  CubeFootprint(start,uv,level,taps,w);
  return w.x*ProbeTap(taps.x,level,sky)+w.y*ProbeTap(taps.y,level,sky)
        +w.z*ProbeTap(taps.z,level,sky)+w.w*ProbeTap(taps.w,level,sky);
}
// A probe stores radial distance. At grazing incidence the four rays in
// one footprint can hit the same plane metres apart. Compare each depth
// against its own ray-plane intersection, including across cube edges.
float4 ProbeReceiverDepth(uint probe,uint4 taps,float3 delta,float3 normal,float distanceM) {
  float plane=-dot(delta,normal);
  float4 depth=distanceM;
  if(plane<=.001) return depth;
  [unroll] for(int k=0;k<4;++k) {
    uint key=taps[k]-(REFLECTION_HEADER+probe*REFLECTION_STRIDE);
    uint face=key/REFLECTION_FACE_SIZE, axis=face/2, pixel=key%REFLECTION_FACE_SIZE;
    float2 uv=(float2(pixel%32,pixel/32)+.5)/16-1;
    float cosine=-((face&1 ? -1 : 1)*normal[axis]+
                   uv.x*normal[(axis+1)%3]+uv.y*normal[(axis+2)%3]);
    if(cosine>.001) depth[k]=plane*sqrt(1+dot(uv,uv))/cosine;
  }
  return depth;
}
float3 LocalReflection(float3 world,float3 normal,float3 ray,float rough,float3 fallback,float3 sky,float bakedCoverage,out float contribution) {
  float2 weights=0,coverage=0;
  uint2 ids=0;
  float4 ranks=0;
  uint4 order=0;
  float manualCoverage=0;
  uint count=min(REFLECTION_CAPACITY,uint(frame.lightAudit.z));
  uint4 candidates=ProbeCandidates(world,count);
  // Walking set bits in order preserves authored precedence and tie order.
  [loop] while(any(candidates!=0)) {
    uint lane=candidates.x ? 0u : candidates.y ? 1u : candidates.z ? 2u : 3u;
    uint bits=candidates[lane];
    uint i=32u*lane+firstbitlow(bits);
    candidates[lane]=bits&(bits-1u);
    if(i>=count) break;
    float4 origin=ProbeData(i*4);
    bool placed=origin.w>0;
    // Authored boxes precede automatic probes. The latter only fill gaps.
    if(!placed && manualCoverage>=1) break;
    float3 delta=world-origin.xyz;
    bool sphere=origin.w<0;
    float distanceSq=dot(delta,delta);
    if(sphere && distanceSq>=origin.w*origin.w) continue;
    // Grid captures fade radially around their origin. Use the enclosing
    // box for parallax only. Room, route and authored boxes keep their fade.
    float edge;
    [branch] if(sphere) {
      edge=sqrt(distanceSq)/(-origin.w);
    } else {
      float4 x=ProbeData(i*4+1),y=ProbeData(i*4+2),z=ProbeData(i*4+3);
      float3 p=mul(float3x3(x.xyz,y.xyz,z.xyz),world-float3(x.w,y.w,z.w));
      edge=max(abs(p.x),max(abs(p.y),abs(p.z)));
    }
    if(edge>=1) continue;
    float w=1-smoothstep(.7,1,edge);
    if(placed) {
      manualCoverage=max(manualCoverage,w);
      if(w<=weights.y) continue;
      ids=w>weights.x ? uint2(i,ids.x) : uint2(ids.x,i);
      weights=w>weights.x ? float2(w,weights.x) : float2(weights.x,w);
      coverage=weights;
      continue;
    }
    // Keep the strongest possible automatic contributions before doing
    // any depth lookups. Equal scores retain their capture order.
    // Rank before truncating to four. A capture on the solid side of
    // a cave wall must never displace a visible one. Dynamic props may
    // legitimately have their probe on either side of the shading point.
    float facing=1;
    if(materialFlags.z>.5)
      facing=ProbeFacing(-dot(normal,delta)*rsqrt(max(.0001,distanceSq)));
    float rank=w*(1-manualCoverage)*facing/(1+.1*distanceSq);
    if(rank<=max(weights.y,ranks.w)) continue;
    if(rank>ranks.x) {
      ranks=float4(rank,ranks.xyz);
      order=uint4(i,order.xyz);
    } else if(rank>ranks.y) {
      ranks=float4(ranks.x,rank,ranks.yz);
      order=uint4(order.x,i,order.yz);
    } else if(rank>ranks.z) {
      ranks=float4(ranks.xy,rank,ranks.z);
      order=uint4(order.xy,i,order.z);
    } else {
      ranks.w=rank;
      order.w=i;
    }
  }
  [loop] for(uint k=0;k<4;++k) {
    float rank=ranks[k];
    if(rank<=weights.y) break;
    uint i=order[k];
    float3 delta=world-ProbeData(i*4).xyz;
    float distanceSq=dot(delta,delta);
    float distanceM=sqrt(distanceSq);
    float2 uv;
    uint base=ReflectionUV(i,delta,uv);
    // Filter visibility comparisons, never interpolate through a wall.
    uint4 taps;
    float4 kernel;
    CubeFootprint(base,uv,0,taps,kernel);
    float4 hits=float4(ProbeData(taps.x).w,ProbeData(taps.y).w,ProbeData(taps.z).w,ProbeData(taps.w).w);
    float tolerance=max(.1,.05*distanceM);
    [branch] if(any(hits<60000)) {
      float4 expected=ProbeReceiverDepth(i,taps,delta,normal,distanceM);
      // A neighbouring ray can meet the tangent plane far beyond the
      // receiver at grazing angles. Test only the segment to this point.
      if(materialFlags.z>.5) expected=min(expected,distanceM);
      float support=dot(kernel,smoothstep(0,tolerance,hits-expected+tolerance));
      rank*=materialFlags.z>.5 ? ProbeSupport(support) : support;
    }
    if(rank<=weights.y) continue;
    // Distance ranks competing captures, not the energy of the result.
    float w=rank*(1+.1*distanceSq);
    ids=rank>weights.x ? uint2(i,ids.x) : uint2(ids.x,i);
    coverage=rank>weights.x ? float2(w,coverage.x) : float2(coverage.x,w);
    weights=rank>weights.x ? float2(rank,weights.x) : float2(weights.x,rank);
  }
  float3 sum=0;
  float mip=rough*5;
  [unroll] for(uint j=0;j<2;++j) if(weights[j]>0) {
    uint i=ids[j];
    float4 origin=ProbeData(i*4);
    float3 delta=world-origin.xyz;
    float4 x=ProbeData(i*4+1),y=ProbeData(i*4+2),z=ProbeData(i*4+3);
    float3x3 axes=float3x3(x.xyz,y.xyz,z.xyz);
    float3 p=mul(axes,world-float3(x.w,y.w,z.w));
    float3 d=mul(axes,ray);
    float3 t=(1-sign(d)*p)/max(abs(d),1e-6);
    float3 corrected=delta+ray*min(t.x,min(t.y,t.z));
    float2 uv;
    uint base=ReflectionUV(i,corrected,uv);
    uint lo=min(5u,uint(mip));
    float3 c=RadianceMip(base,uv,lo,sky);
    [branch] if(lo<5 && frac(mip)>0)
      c=lerp(c,RadianceMip(base,uv,lo+1,sky),frac(mip));
    // Distant captures can see bright rooms around a bend. Match the
    // low frequencies to the receiver before blending the two probes.
    // Preserve authored probes, raw diagnostics and mirror reflections.
    [branch] if(origin.w<=0 && rough>.38 && bakedCoverage>0 && frame.lightAudit.x>=0) {
      float mean=ProbeData(REFLECTION_HEADER+i*REFLECTION_STRIDE+REFLECTION_MEAN_INDEX).w;
      float local=dot(max(0,fallback),float3(.2126,.7152,.0722));
      c*=ProbeEnergy(mean,local,rough,bakedCoverage);
    }
    sum+=weights[j]*c;
  }
  float total=weights[0]+weights[1];
  contribution=saturate(coverage[0]+coverage[1])*(1-smoothstep(.85,1,rough));
  return lerp(fallback,sum/max(1e-6,total),contribution);
}

[[vk::combinedImageSampler]][[vk::binding(9,2)]] Texture2D<float4> priorScene : register(t9,space2);
[[vk::combinedImageSampler]][[vk::binding(9,2)]] SamplerState priorSampler : register(s9,space2);
// Reconstruct color only after a hit. Never smooth the depth used to
// decide whether a ray crossed a silhouette.
float3 HistoryColor(float2 uv,int2 size,float4 hit,float thickness) {
  float2 p=clamp(uv*size-.5,0,float2(size-1));
  int2 a=int2(p), b=min(a+1,size-1);
  float2 t=frac(p);
  float4 w=float4(1-t.x,t.x,1-t.x,t.x)*float4(1-t.y,1-t.y,t.y,t.y);
  float3 sum=0;
  float total=0;
  [unroll] for(int k=0;k<4;k++) {
    int2 pixel=int2((k&1)?b.x:a.x,(k&2)?b.y:a.y);
    float4 s=priorScene.Load(int3(pixel,0));
    float weight=s.w>0 ? w[k]*(1-smoothstep(.25,1,abs(s.w-hit.w)/thickness)) : 0;
    sum+=s.rgb*weight;
    total+=weight;
  }
  return total>1e-5 ? sum/total : hit.rgb;
}
float3 ScreenReflection(float3 start,float3 ray,float rough,float3 fallback,out float contribution) {
  contribution=0;
  float4 origin=mul(reflectionVP,float4(start,1));
  float4 delta=mul(reflectionVP,float4(ray,0));
  bool front=false;
  float last=0;
  int crossings=0;
  int2 size=min(int2(960,540),int2(ceil(.5/frame.fogViewport.zw-.0001)));
  [loop] for(int i=1;i<=16;++i) {
    float distanceM=.05*i*i+.04;
    float4 p=origin+distanceM*delta;
    if(p.w<=0 || any(abs(p.xy)>=p.w)) break;
    float2 uv=p.xy/p.w*float2(.5,-.5)+.5;
    int2 pixel=clamp(int2(uv*size),0,size-1);
    float4 hit=priorScene.Load(int3(pixel,0));
    float gap=p.w-hit.w;
    if(front && hit.w>0 && gap>=0) {
      ++crossings;
      float lo=last,hi=distanceM;
      [unroll] for(int j=0;j<5;++j) {
        float mid=.5*(lo+hi);
        float4 q=origin+mid*delta;
        float2 st=q.xy/q.w*float2(.5,-.5)+.5;
        float4 v=priorScene.Load(int3(clamp(int2(st*size),0,size-1),0));
        if(v.w>0 && q.w>=v.w) {hi=mid;hit=v;gap=q.w-v.w;uv=st;}
        else lo=mid;
      }
      float2 border=min(uv,1-uv);
      float thickness=.06+.012*hit.w;
      // A valid intersection can land anywhere within the last depth interval.
      float residual=max(0,gap-abs(delta.w)*(hi-lo));
      float confidence=saturate(12*min(border.x,border.y))*(1-smoothstep(.1,1,residual/thickness));
      // A silhouette may bracket a depth discontinuity instead of a hit.
      // Allow one further crossing without extending the ray or its step count.
      if(residual>=thickness && crossings<2) {
        front=false;
        last=distanceM;
        continue;
      }
      confidence*=1-smoothstep(.12,.38,rough);
      contribution=.85*confidence;
      return lerp(fallback,HistoryColor(uv,size,hit,thickness),contribution);
    }
    // Empty depth is open space. Preserve a shallow front bracket so
    // adjacent rays do not lose a crossing just before a coarse step.
    front=hit.w<=0 || gap<0;
    last=distanceM;
  }
  return fallback;
}
