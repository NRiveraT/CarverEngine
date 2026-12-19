// Layout matches ReflectionField. Directions stay in world space even
// for rotated influence boxes. Blend at most two nearby reflections.
[[vk::binding(12,2)]] StructuredBuffer<float4> captures : register(t12,space2);
uint ReflectionUV(uint probe,float3 d,out float2 uv) {
  uint face=PointFace(d);
  uint axis=face/2;
  uv=saturate(.5+.5*float2(d[(axis+1)%3],d[(axis+2)%3])/max(1e-6,abs(d[axis])));
  return 48+probe*8190+face*1365;
}
// Sky has no finite box intersection. Use the uncorrected direction
// for sky texels at the mirror mip, including mixed silhouette taps.
float3 ProbeTap(uint index,uint level,float3 sky) {
  float4 tap=captures[index];
  return level==0 && tap.w>=60000 ? sky : tap.rgb;
}
// Same cyclic axes as probe::SampleLevel. Only the outer half texel
// needs a neighbour. At a corner the missing tap averages three faces.
uint Adjacent(uint base,uint face,int2 xy,int size) {
  int edge=(face&1)?0:size-1;
  int2 q=clamp(xy,0,size-1);
  if(xy.x<0 || xy.x>=size) {
    uint next=2*((face/2+1)%3)+(xy.x<0?1:0);
    return base+(next-face)*1365+edge*size+q.y;
  }
  if(xy.y<0 || xy.y>=size) {
    uint next=2*((face/2+2)%3)+(xy.y<0?1:0);
    return base+(next-face)*1365+q.x*size+edge;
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
    uint face=((start-48)/1365)%6;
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
float3 LocalReflection(float3 world,float3 ray,float rough,float3 fallback,float3 sky,out float contribution) {
  float weights[2]={0,0};
  float coverage[2]={0,0};
  uint ids[2]={0,0};
  float3 directions[2]={ray,ray};
  float manualCoverage=0;
  [loop] for(uint i=0;i<min(12u,uint(frame.lightAudit.z));++i) {
    float4 origin=captures[i*4];
    bool placed=origin.w>0;
    // Authored boxes precede automatic probes. The latter only fill gaps.
    if(!placed && manualCoverage>=1) break;
    float3 delta=world-origin.xyz;
    float3x3 axes=float3x3(captures[i*4+1].xyz,captures[i*4+2].xyz,captures[i*4+3].xyz);
    float3 center=float3(captures[i*4+1].w,captures[i*4+2].w,captures[i*4+3].w);
    float3 p=mul(axes,world-center);
    float edge=max(abs(p.x),max(abs(p.y),abs(p.z)));
    if(edge>=1) continue;
    float w=1-smoothstep(.7,1,edge);
    float preference=1;
    if(placed) {
      manualCoverage=max(manualCoverage,w);
    } else {
      float distanceM=length(delta);
      w*=1-manualCoverage;
      preference=rcp(1+.1*distanceM*distanceM);
      if(w*preference<=weights[1]) continue;
      float2 uv;
      uint base=ReflectionUV(i,delta,uv);
      // Filter visibility comparisons, never interpolate through a wall.
      uint4 taps;
      float4 kernel;
      CubeFootprint(base,uv,0,taps,kernel);
      float4 hits=float4(captures[taps.x].w,captures[taps.y].w,captures[taps.z].w,captures[taps.w].w);
      float tolerance=max(.1,.05*distanceM);
      w*=dot(kernel,smoothstep(0,tolerance,hits-distanceM+tolerance));
    }
    // Distance ranks competing captures, not the energy of the result.
    float rank=w*preference;
    if(rank<=weights[1]) continue;
    float3 d=mul(axes,ray);
    float3 t=(1-sign(d)*p)/max(abs(d),1e-6);
    float3 corrected=delta+ray*min(t.x,min(t.y,t.z));
    uint slot=rank>weights[0]?0:1;
    if(slot==0) {ids[1]=ids[0];directions[1]=directions[0];weights[1]=weights[0];coverage[1]=coverage[0];}
    weights[slot]=rank;
    coverage[slot]=w;
    directions[slot]=corrected;
    ids[slot]=i;
  }
  float3 sum=0;
  float mip=rough*5;
  [unroll] for(uint j=0;j<2;++j) if(weights[j]>0) {
    float2 uv;
    uint base=ReflectionUV(ids[j],directions[j],uv);
    uint lo=min(5u,uint(mip));
    float3 c=RadianceMip(base,uv,lo,sky);
    [branch] if(lo<5 && frac(mip)>0)
      c=lerp(c,RadianceMip(base,uv,lo+1,sky),frac(mip));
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
