#include "rock_projection.hlsli"
#include "rock_math.hlsli"
#include "rock_detail.hlsli"
// Geometry and shading use the same triplanar projections and slope masks.
float3 RockWeather(float3 p)
{
  float a=sin(dot(p,float3(.31,.41,-.27)));
  float b=sin(dot(p,float3(-.55,.12,.39))+1.43*a);
  float c=sin(dot(p,float3(.82,-1.86,.67))+2.7*b+.95*a);
  return float3(a,b,c);
}
// Match TerrainWeights in Material.inl.
float2 TerrainWeights(float height,float up,float3 weather,float4 cliff,float4 snow)
{
  float rock=0;
  if (cliff.x<cliff.y) {
    float gust=dot(weather,float3(.22,.32,.46))*cliff.z;
    up+=gust*.72*min(cliff.y-cliff.x,.4)*smoothstep(0,.3,up);
    rock=1-smoothstep(cliff.x,cliff.y,up);
    height+=gust*.48*(snow.y-snow.x);
  }
  float cover=0;
  if (snow.x<snow.y)
    cover=smoothstep(snow.x,snow.y,height)*smoothstep(snow.z,snow.w,up);
  return float2(rock,cover);
}
float3 RockWeights(float3 n,bool geological)
{
  float3 w=abs(n);
  if (geological) w=max(w-.2,0);
  w*=w; w*=w;
  w/=max(dot(w,float3(1,1,1)),1e-8);
  // A projection below two percent does not show, but costs a full set of
  // reads. The weights still reach zero without a step.
  if (geological) { w=max(w-.02,0); w/=max(dot(w,float3(1,1,1)),1e-8); }
  return w;
}
float3 RockOrigin(float3 p,float3 weather,float variation)
{
  return p+weather*float3(.38,.17,.09)*max(0,-1-variation);
}

// One stable, level-wide height field for the opaque terrain shell. Shared
// vertices have the same SDF position and gradient even at a chunk boundary.
// Paint runs, primitive IDs, triangle derivatives and the detail cache must
// never influence vertex placement. The camera prepass uses these same VSs.
[[vk::combinedImageSampler]][[vk::binding(1,0)]] Texture2DArray<float4> shellPages : register(t1,space0);
[[vk::combinedImageSampler]][[vk::binding(1,0)]] SamplerState shellSampler : register(s1,space0);
[[vk::binding(1,1)]] cbuffer RockShell : register(b1,space1) {
  float4 shellEyeLimit, shellCliff, shellSnow;
  float4 shellBaseUV, shellCliffUV, shellBaseInfo, shellCliffInfo;
};
float ShellHeight(float3 p,float3 n,float3 weather,float4 uv,float4 info)
{
  if (info.x<=0) return 0;
  float3 origin=RockOrigin(p,weather,info.y);
  if (info.y<0) origin+=RockDetailOffset(p);
  // Use the resident height field at full resolution nearby. The same
  // world point gets the same mip even across a change of topology.
  float mip=info.w*smoothstep(2,8,distance(p,shellEyeLimit.xyz));
  float c=cos(uv.y),s=sin(uv.y);
  float2x2 rot=float2x2(c,-s,s,c)*uv.x;
  float3 weights=RockWeights(n,info.y<0);
  float height=0;
  [unroll] for (int j=0;j<3;++j) {
    [branch] if (weights[j]>0) {
      float2 coord=mul(rot,PlaneUV(origin,j))+uv.zw;
      height+=weights[j]*shellPages.SampleLevel(shellSampler,float3(coord,info.z),mip).a;
    }
  }
  return info.x*(saturate(height)-.5);
}

float4 RockClip(float4x4 vp,inout float4 wp,float3 normal,bool terrain,out float movement)
{
  movement=0;
  [branch] if (!terrain) return mul(vp,wp);
  float3 p=wp.xyz;
  float d=distance(p,shellEyeLimit.xyz);
  [branch] if (d<12) {
    float3 n=normal*rsqrt(max(dot(normal,normal),1e-12));
    float3 weather=RockWeather(p);
    float2 w=TerrainWeights(p.y,n.y,weather,shellCliff,shellSnow);
    float shift=0;
    [branch] if (w.x<1) shift+=(1-w.x)*ShellHeight(p,n,weather,shellBaseUV,shellBaseInfo);
    [branch] if (w.x>0) shift+=w.x*ShellHeight(p,n,weather,shellCliffUV,shellCliffInfo);
    // Camera depth, shadow casters and direct-light receivers share this
    // position. Material mapping and static GI keep the original anchor.
    movement=RockShellOffset(shift,shellEyeLimit.w,w.y,d);
    wp.xyz+=n*movement;
  }
  precise float4 clipPosition=mul(vp,wp);
  return clipPosition;
}
