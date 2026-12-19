// Inject scattering and extinction per cell before integrating along each ray.
#include "common.hlsli"
[[vk::binding(0,2)]] cbuffer Frame : register(b0,space2) { FrameUniforms frame; };
[[vk::binding(3,2)]] cbuffer Ground : register(b3,space2) { float4 coverGround[256]; };
#include "sun_cover.hlsli"

struct Lamp { float4 positionRange, colorIntensity, direction, extra; };
struct Zone {
  float4x4 inverseBox;
  float4 tintDensity, profile, wind;
};
[[vk::binding(1,2)]] cbuffer LocalMaps : register(b1,space2) { float4x4 projections[52]; };
[[vk::binding(2,2)]] cbuffer Medium : register(b2,space2) {
  float4 settings; // zone count, local count, sun gain, lamps changed

  Zone zones[4];
  float4 lowerFloors[128];
  float4x4 previousVP;
  float4 previousEye;
  float4 temporal; // frame, valid history, sun g, lamp g
  float4 enclosure; // x: eye inside sealed Carver air, y: device step ceiling
  float4 region; // half-open froxel bounds
};
[[vk::combinedImageSampler]][[vk::binding(0,0)]] Texture2D<float> shadowMap : register(t0,space0);
[[vk::combinedImageSampler]][[vk::binding(0,0)]] SamplerState shadowSampler : register(s0,space0);
[[vk::combinedImageSampler]][[vk::binding(1,0)]] Texture2D<float> atlas : register(t1,space0);
[[vk::combinedImageSampler]][[vk::binding(1,0)]] SamplerState atlasSampler : register(s1,space0);
[[vk::combinedImageSampler]][[vk::binding(3,0)]] Texture3D<float4> skyGrid : register(t3,space0);
[[vk::combinedImageSampler]][[vk::binding(3,0)]] SamplerState skyFilter : register(s3,space0);
[[vk::image_format("rgba16f")]][[vk::binding(0,1)]] RWTexture3D<float4> lighting : register(u0,space1);

// The first 1024 words are 256 lights. The remaining words are cell lists.
[[vk::combinedImageSampler]][[vk::binding(5,0)]] Texture2D<float4> transmission : register(t5,space0);
[[vk::combinedImageSampler]][[vk::binding(5,0)]] SamplerState transmitSampler : register(s5,space0);
[[vk::binding(6,0)]] StructuredBuffer<uint4> gridData : register(t6,space0);
uint4 FogCell(float3 p)
{
  int3 c=int3(floor((p-frame.fogGrid.xyz)*frame.fogGrid.w));
  if(settings.y==0 || any(c<0) || any(c>=16)) return 0;
  return gridData[1024+c.x+16*(c.y+16*c.z)];
}
uint LampBase(uint4 cell,uint slot)
{
  return ((cell[1+slot/4]>>(8*(slot%4)))&255)*4;
}
Lamp CellLight(uint4 cell,uint slot)
{
  uint base=LampBase(cell,slot);
  Lamp l;
  l.positionRange=asfloat(gridData[base]);
  l.colorIntensity=asfloat(gridData[base+1]);
  l.direction=asfloat(gridData[base+2]);
  l.extra=asfloat(gridData[base+3]);
  return l;
}
float Hash(float3 p)
{
  p=frac(p*float3(.1031,.1030,.0973));
  p+=dot(p,p.yzx+33.33);
  return frac((p.x+p.y)*p.z);
}
float MistNoise(float3 p)
{
  float3 q=floor(p),t=frac(p);
  t=t*t*(3-2*t);
  float2 rows;
  [unroll] for(int k=0;k<2;++k) {
    float3 v=q+float3(0,0,k);
    rows[k]=lerp(lerp(Hash(v),Hash(v+float3(1,0,0)),t.x),
                 lerp(Hash(v+float3(0,1,0)),Hash(v+float3(1,1,0)),t.x),t.y);
  }
  return lerp(rows.x,rows.y,t.z);
}
float Height(uint z,uint k)
{
  uint row=(z%2)*64+k/4;
  return z<2 ? lowerFloors[row][k%4] : frame.upperFloors[row][k%4];
}
float FloorAt(uint z,float2 uv)
{
  float2 pixel=saturate(uv)*15;
  uint2 corner=min(uint2(pixel),14u);
  float2 f=pixel-corner;
  uint k=16*corner.y+corner.x;
  return lerp(lerp(Height(z,k),Height(z,k+1),f.x),lerp(Height(z,k+16),Height(z,k+17),f.x),f.y);
}
float4 SampleMedium(float3 p,float hazeFraction)
{
  float density=hazeFraction*frame.fog.a*exp(clamp((frame.fogHeight.x-p.y)*frame.fogHeight.y,-20.,20.));
  float4 medium=float4(frame.fog.rgb,1)*density;
  [loop] for(uint i=0;i<(uint)settings.x;++i) {
    float3 local=mul(zones[i].inverseBox,float4(p,1)).xyz+.5;
    float3 edge=min(local,1-local);
    if (any(edge<=0)) continue;
    float4 profile=zones[i].profile;
    float amount=smoothstep(0,profile.x,min(edge.y,min(edge.x,edge.z)));
    if (profile.y>0) {
      float h=local.y-FloorAt(i,local.xz);
      if (h<0) continue;
      amount*=exp(-h*profile.y);
    }
    if (profile.z>0)
      amount*=lerp(1,2*MistNoise((p-zones[i].wind.xyz*frame.cameraPos.w)*profile.w),profile.z);
    float4 tint=zones[i].tintDensity;
    medium+=float4(tint.rgb,1)*(tint.a*amount);
  }
  return medium;
}
[[vk::combinedImageSampler]][[vk::binding(4,0)]] Texture2D<float> nearSun : register(t4,space0);
[[vk::combinedImageSampler]][[vk::binding(4,0)]] SamplerState nearSampler : register(s4,space0);
#include "sun_depth.hlsli"
float SunVis(float3 p,float2 size)
{
  if (Contained(p,frame.sunDir.xyz,frame.sunFilter.w)) return 0;
  return AirShadow(p,size).z;
}
float3 LampShaft(uint4 cell,uint slot,float3 p,float3 dir)
{
  // Grid cells conservatively overlap light spheres. Test the sphere
  // before fetching direction, atlas metadata or radiance.
  uint base=LampBase(cell,slot);
  float4 sphere=asfloat(gridData[base]);
  float3 delta=p-sphere.xyz;
  float d2=dot(delta,delta);
  float ratio=d2/(sphere.w*sphere.w);
  if (ratio>=1 || d2<.000001) return 0;
  Lamp light;
  light.positionRange=sphere;
  light.colorIntensity=asfloat(gridData[base+1]);
  light.direction=asfloat(gridData[base+2]);
  light.extra=asfloat(gridData[base+3]);
  float cone=1;
  uint index=uint(max(1.,light.extra.y))-1;
  if (light.direction.w<-1) {
    float3 a=abs(delta);
    if(a.x>=a.y && a.x>=a.z) index+=delta.x>=0 ? 0 : 1;
    else if(a.y>=a.z) index+=delta.y>=0 ? 2 : 3;
    else index+=delta.z>=0 ? 4 : 5;
  } else cone=smoothstep(light.direction.w,light.extra.x,dot(delta*rsqrt(d2),light.direction.xyz));
  if (cone<=0 || index>=52) return 0;
  if (light.extra.y>0) {
  float4 clip=mul(projections[index],float4(p,1));
  if(clip.w<=0 || any(abs(clip.xy)>clip.w) || clip.z<0 || clip.z>clip.w) return 0;
  float4 tile=frame.localTiles[index];
  float2 uv=clip.xy/clip.w*float2(.5,-.5)+.5;
  float2 pixel=tile.xy+clamp(floor(uv*tile.z),0,tile.z-1)+.5;
  if(FogVisibility(clip.z/clip.w,atlas.SampleLevel(atlasSampler,pixel/2048.,0),light.extra.z)==0) return 0;
  }
  float w=1-ratio*ratio;
  return frame.fogTuning.z*FogPhase(dot(dir,-delta*rsqrt(d2)),temporal.w)*light.colorIntensity.rgb*light.colorIntensity.w*(w*w*cone/(1+d2));
}

// First slab carries sky visibility premultiplied by probe validity.
// This influences ambient haze only. Direct shafts use shadow maps.
float AmbientSky(float3 p)
{
  if(enclosure.x>0) return frame.skyParams.x;
  float layers=frame.skyVolumeMin.w;
  float3 uv=(p-frame.skyVolumeMin.xyz)*frame.skyVolumeScale.xyz;
  if(layers<.5 || any(uv<0) || any(uv>1)) return 1;
  uint w,h,d;
  skyGrid.GetDimensions(w,h,d);
  float inset=.5*layers/d;
  uv.z=clamp(uv.z,inset,1-inset)/layers;
  float4 v=skyGrid.SampleLevel(skyFilter,uv,0);
  return max(frame.skyParams.x,saturate(v.r/max(v.a,.001)));
}

float SliceOffset(uint3 id)
{
  float2 xy=float2(id.xy)+5.588238*temporal.x;
  return frac(52.9829189*frac(dot(xy,float2(.06711056,.00583715)))+.618034*id.z);
}
