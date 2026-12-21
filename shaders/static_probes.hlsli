// PackProbeSampler arranges the persisted records for filtering. Each
// corner needs one header, one filtered distance pair and three lobes.
// Compact addresses and 4x4 distance tiles share one tile-major ordering.
float4 StaticProbeTexel(int3 p, uint k) {
  return surfaceVolume.Load(int4(p.xy*4+int2(k&3u,k>>2),p.z,0));
}
float4 ProbeAt(uint i) {
  uint t=i>>4;
  return surfaceVolume.Load(int4((t&63u)*4+(i&3u),((t>>6)&63u)*4+((i>>2)&3u),t>>12,0));
}
float2 StaticDepthUV(float3 direction) {
  float2 q=direction.xy/max(dot(abs(direction),float3(1,1,1)),1e-6);
  if(direction.z<0) q=(1-abs(q.yx))*float2(q.x<0?-1:1,q.y<0?-1:1);
  // Texel-centred octahedral directions. Clamp to this probe's footprint.
  return clamp(q*2+1.5,0.0,3.0);
}
float StaticProbeWeight(float3 delta,float3 normal,float distanceToPoint,float2 moments,float3 tri) {
  // DDGI order: filtered moments, visibility, wrapped facing, compression,
  // then trilinear interpolation. A completely blocked record stays blocked.
  if(moments.y==0 && moments.x==0 && distanceToPoint>0) return 0;
  float variance=abs(moments.y-moments.x*moments.x);
  float gap=max(0,distanceToPoint-moments.x);
  float v=gap>0 ? variance/max(variance+gap*gap,1e-12) : 1;
  float wrap=0.5+0.5*dot(delta,normal)*rsqrt(max(dot(delta,delta),1e-12));
  float w=(wrap*wrap+.2)*max(.05,v*v*v);
  float scale=saturate(w/.2);
  return w*scale*scale*tri.x*tri.y*tri.z;
}
float3 DecodeProbe(float3 value) {
  return (exp2(16*value)-1)/256;
}
SurfaceBounce StaticDiffuse(float3 world,float3 normal) {
  SurfaceBounce result=(SurfaceBounce)0;
  result.accessibility=1;
  uint width,height,depth;
  surfaceVolume.GetDimensions(width,height,depth);
  const bool indexed=frame.surfaceScale.y<0;
  const uint sizes=uint(abs(frame.surfaceScale.y));
  int3 grid=indexed?int3(sizes&1023u,sizes>>10,uint(frame.surfaceScale.z)):int3(width/4,height/4,depth);
  uint3 axis=uint3(0,2,4)+uint3(normal<0);
  float3 pos=(world-frame.surfaceMin.xyz)*frame.surfaceScale.x;
  // Keep measured blocker tests at the unbiased position.
  // Centre the interpolation footprint half a grid step into free space.
  // At a tangent grid line the nearest probe can be inside rock or almost
  // edge-on. Use a smaller offset for the visibility ray to keep corners.
  float3 q=pos+.50*normal;
  int3 base=int3(floor(q));
  float3 f=frac(q);
  float3 axisWeight=normal*normal;
  float3 sum=0;
  float total=0;
  [loop] for(uint k=0;k<8;++k) {
    int3 bit=int3(k&1u,(k>>1)&1u,k>>2);
    int3 p=base+bit;
    if(any(p<0) || any(p>=grid)) continue;
    float4 header;
    uint address=0,slot=0;
    [branch] if(indexed) {
      header=ProbeAt((p.z*grid.y+p.y)*grid.x+p.x);
      uint2 code=uint2(round(header.rg*255));
      slot=code.x+256*code.y;
      if(!slot) {result.reconstruction=max(result.reconstruction,1u); continue;}
      address=grid.x*grid.y*grid.z+8*(slot-1);
    } else header=StaticProbeTexel(p,6);
    float3 delta=float3(p)-pos;
    [branch] if(header.a>0) {
      uint code=uint(round(header.a*255))-1;
      uint kAxis=code/40;
      float amount=(code%40+1)*((kAxis&1u)?-.01125:.01125);
      delta+=float3(uint3(0,1,2)==(kAxis>>1))*amount;
    }
    result.reconstruction=max(result.reconstruction,1u);
    float3 dir=.16*normal-delta;
    float2 uv=StaticDepthUV(dir);
    float3 invDims=rcp(float3(width,height,depth));
    float4 a;
    float2 moments;
    float3 posLimit;
    [branch] if(indexed) {
      a=ProbeAt(address+axis.x);
      uint t=depth*4096u-slot;
      float3 start=float3((t&63u)*4,((t>>6)&63u)*4,t>>12);
      float4 hit=surfaceVolume.SampleLevel(surfaceSampler,(start+float3(uv,0)+.5)*invDims,0);
      moments=hit.rg;
      posLimit=float3(hit.b,header.b,hit.a);
    } else {
      a=StaticProbeTexel(p,axis.x);
      if(a.a==0) continue;
      float y=min(1.0,min(uv.y,3.0-uv.y));
      float3 at=float3(p.xy*4,p.z)+float3(uv.x,2+y,0);
      float4 pair=surfaceVolume.SampleLevel(surfaceSampler,(at+.5)*invDims,0);
      moments=lerp(pair.rg,pair.ba,saturate(uv.y-1));
      posLimit=header.rgb;
    }
    result.reconstruction=max(result.reconstruction,2u);
    float3 tri=max(.001,lerp(1-f,f,float3(bit)));
    float w=StaticProbeWeight(delta,normal,length(dir)*.57735027,moments,tri);
    if(w<=0) continue;
    result.reconstruction=max(result.reconstruction,3u);
    float4 b,c;
    [branch] if(indexed) {
      b=ProbeAt(address+axis.y);
      c=ProbeAt(address+axis.z);
    } else {
      b=StaticProbeTexel(p,axis.y);
      c=StaticProbeTexel(p,axis.z);
    }
    // A bound of one is the no-plane sentinel. Relocated origins can
    // legitimately be farther than the old 1.5 cell encoding range.
    float3 negLimit=float3(a.a,b.a,c.a);
    if(any((negLimit<1) & (delta>1.5*negLimit+.004)) ||
       any((posLimit<1) & (-delta>1.5*posLimit+.004))) continue;
    [branch] if(any(axisWeight==1) && dot(abs(normal),float3(1,1,1))==1)
      sum+=w*DecodeProbe(axisWeight.x*a.rgb+axisWeight.y*b.rgb+axisWeight.z*c.rgb);
    else sum+=w*(axisWeight.x*DecodeProbe(a.rgb)+axisWeight.y*DecodeProbe(b.rgb)+axisWeight.z*DecodeProbe(c.rgb));
    total+=w;
  }
  // Confidence is diagnostic. Normalize accepted samples once. Applying
  // confidence as a second attenuation creates black bands at tangencies.
  result.coverage=saturate(total/.06);
  result.irradiance=sum/(total>0 ? total : 1)*frame.surfaceScale.w;
  return result;
}
