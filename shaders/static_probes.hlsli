// Static GI stores one 4x4 RGBA8 tile per grid point. The first six
// texels are cosine-convolved +X,-X,+Y,-Y,+Z,-Z lobes. Slots 6..13
// hold two pairs of normalized depth moments each. Never filter across
// tiles or interpolate in the log domain. At most 5 loads per corner.
// Each lobe's alpha is the negative axis limit (0 = invalid). Slot 14
// supplies the positive limits. Both are encoded in units of 1.5 cells.
float4 StaticProbeTexel(int3 p, uint k) {
  return surfaceVolume.Load(int4(p.xy*4+int2(k&3u,k>>2),p.z,0));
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
  int3 grid=int3(width/4,height/4,depth);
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
    float3 delta=float3(p)-pos;
    float facing=dot(delta,normal);
    if(facing<=0) continue;
    float4 a=StaticProbeTexel(p,normal.x<0?1:0);
    if(a.a==0) continue;
    float3 dir=.16*normal-delta;
    uint bin=StaticDepthBin(dir);
    float4 packed=StaticProbeTexel(p,6+(bin>>1));
    float2 moments=(bin&1u)!=0?packed.ba:packed.rg;
    float variance=max(moments.y-moments.x*moments.x,.0004);
    float gap=max(0,length(dir)*.57735027-moments.x-.025);
    float visibility=variance/(variance+gap*gap);
    float3 tri=lerp(1-f,f,float3(bit));
    float w=tri.x*tri.y*tri.z*visibility*visibility*visibility*saturate(facing*6);
    if(w<.00001) continue;
    float4 b=StaticProbeTexel(p,normal.y<0?3:2);
    float4 c=StaticProbeTexel(p,normal.z<0?5:4);
    // Use the actual receiver for the slab test. Allow half a quantization
    // step plus roundoff so a wall can still receive its own side's light.
    float3 posLimit=StaticProbeTexel(p,14).rgb;
    if(any(delta>1.5*float3(a.a,b.a,c.a)+.004) || any(-delta>1.5*posLimit+.004)) continue;
    sum+=w*(axisWeight.x*DecodeProbe(a.rgb)+axisWeight.y*DecodeProbe(b.rgb)+axisWeight.z*DecodeProbe(c.rgb));
    total+=w;
  }
  // Do not amplify an isolated, almost entirely occluded contributor.
  result.coverage=saturate(total/.06);
  result.irradiance=sum/max(total,.00001)*frame.surfaceScale.w*frame.transport.x;
  return result;
}
