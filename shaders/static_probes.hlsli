// Static GI stores one 4x4 RGBA8 tile per grid point. The first six
// texels are cosine-convolved +X,-X,+Y,-Y,+Z,-Z lobes. Slots 6..13
// hold two pairs of normalized depth moments each. Never filter across
// tiles or interpolate in the log domain. At most 5 loads per corner.
// Each lobe's alpha is the negative axis limit (0 = invalid). Slot 14
// supplies the positive limits. Both are encoded in units of 1.5 cells.
float4 StaticProbeTexel(int3 p, uint k) {
  return surfaceVolume.Load(int4(p.xy*4+int2(k&3u,k>>2),p.z,0));
}
// Compact fields have an RGBA8 address table followed by 24-texel
// records. RG is one-based, B is +Y clearance, A is axial relocation.
// Each depth bin carries +X and +Z to keep both paths at five reads.
float4 ProbeAt(uint i) {
  return surfaceVolume.Load(int4(i&255u,(i>>8)&255u,i>>16,0));
}
uint StaticDepthBin(float3 direction) {
  float2 q=direction.xy/max(dot(abs(direction),float3(1,1,1)),1e-6);
  if(direction.z<0) q=(1-abs(q.yx))*float2(q.x<0?-1:1,q.y<0?-1:1);
  uint2 b=min(uint2(saturate(q*.5+.5)*4),uint2(3,3));
  return b.x+4*b.y;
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
  // All offsets are cell-relative. The geometric hemisphere gate uses
  // the unbiased position, so a bias cannot reach through a sheet.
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
    uint address=0;
    [branch] if(indexed) {
      header=ProbeAt((p.z*grid.y+p.y)*grid.x+p.x);
      uint2 code=uint2(round(header.rg*255));
      uint slot=code.x+256*code.y;
      if(!slot) {result.reconstruction=max(result.reconstruction,1u); continue;}
      address=grid.x*grid.y*grid.z+24*(slot-1);
    } else header=StaticProbeTexel(p,14);
    float3 delta=float3(p)-pos;
    [branch] if(header.a>0) {
      uint code=uint(round(header.a*255))-1;
      uint kAxis=code/40;
      float amount=(code%40+1)*((kAxis&1u)?-.01125:.01125);
      delta+=float3(uint3(0,1,2)==(kAxis>>1))*amount;
    }
    float facing=dot(delta,normal);
    if(facing<=0) continue;
    result.reconstruction=max(result.reconstruction,1u);
    float3 dir=.16*normal-delta;
    uint bin=StaticDepthBin(dir);
    float4 a;
    float2 moments;
    float3 posLimit;
    [branch] if(indexed) {
      a=ProbeAt(address+axis.x);
      float4 hit=ProbeAt(address+6+bin);
      moments=hit.rg;
      posLimit=float3(hit.b,header.b,hit.a);
    } else {
      a=StaticProbeTexel(p,axis.x);
      if(a.a==0) continue;
      float4 packed=StaticProbeTexel(p,6+(bin>>1));
      moments=(bin&1u)!=0?packed.ba:packed.rg;
      posLimit=header.rgb;
    }
    result.reconstruction=max(result.reconstruction,2u);
    float variance=max(moments.y-moments.x*moments.x,.0004);
    float gap=max(0,length(dir)*.57735027-moments.x-.025);
    float visibility=variance/(variance+gap*gap);
    float3 tri=lerp(1-f,f,float3(bit));
    float w=tri.x*tri.y*tri.z*visibility*visibility*visibility*saturate(facing*6);
    if(w<.00001) continue;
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
  result.irradiance=sum/max(total,.00001)*frame.surfaceScale.w;
  return result;
}
