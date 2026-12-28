// Draws the plants that plant_place.hlsl left. There is no vertex buffer: the shape follows from the
// vertex number and the plant's record. All light is worked out per vertex, so the pixel shader only
// adds the air between the plant and the eye and a new driver compiles it at once.
#include "common.hlsli"
[[vk::binding(1,0)]] StructuredBuffer<uint4> cover : register(t1,space0);
#include "plant.hlsli"
[[vk::binding(0,0)]] StructuredBuffer<PlantRecord> plants : register(t0,space0);
[[vk::binding(2,0)]] StructuredBuffer<float> cloudSun : register(t2,space0);
// Mirrors plant::Draw in src/engine/gpu/Plants.h.
[[vk::binding(0,1)]] cbuffer Draw : register(b0,space1) {
  float4x4 viewProj;
  float4 eye;        // xyz, w distance from which blades show their flat side
  float4 sunDir;     // towards the sun, w strength
  float4 sunColor;   // w how much the meadow shades itself
  float4 skyTop;     // w ambient strength
  float4 lowLight;   // light from below, w metres a pixel covers one metre away
  float4 cloudBand;  // as cloudLayer in mesh.hlsl
  float4 cloudPlace; // as cloudFootprint there
  uint4 list;        // first record, vertices of a plant, list, show the lists in colour
  float4 limits;     // metres to the last blade of the usual height
};

[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture3D<float4> fogField : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState fogSampler : register(s0,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] Texture3D<float4> cloudField : register(t1,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] SamplerState cloudSampler : register(s1,space2);
[[vk::binding(0,3)]] cbuffer Frame : register(b0,space3) { FrameUniforms frame; };
[[vk::binding(1,3)]] cbuffer Clouds : register(b1,space3) { float4 cloudLayer,cloudGrid,cloudFootprint; };
#include "fog_read.hlsli"
#include "cloud_read.hlsli"
#include "cloud_sun.hlsli"

struct VSOut {
  precise float4 pos : SV_Position;
  float3 color : TEXCOORD0;
  float3 world : TEXCOORD1;
};

VSOut VSMain(uint vertex:SV_VertexID,uint instance:SV_InstanceID)
{
  const PlantRecord plant=plants[list.x+instance*PlantGroup+vertex/list.y];
  const float2 lean=UnpackHalves(plant.lean);
  const uint kind=KindOf(plant);
  const PlantStyle style=ReadPlantStyle(LookOf(plant));
  const float4 petals=style.flower[IsBloom(kind) ? kind-PlantBloom : 0u];
  const uint form0=uint(petals.w);
  const PlantVertex v=PlantCorner(plant,form0,vertex%list.y,list.z,lean,eye.xyz,eye.w,lowLight.w);
  const float3 look=UnpackLook(plant.look);
  const float4 light=UnpackBytes(plant.light);
  VSOut o;
  o.world=v.world;
  o.pos=mul(viewProj,float4(v.world,1));

  // Colour. The foot of a blade is paler and drier than its middle, the tip fresher.
  float3 albedo=PlantGreen(style,saturate(look.z+.22*(v.height-.5)));
  if(kind==PlantDry) albedo=lerp(style.straw,albedo,.22+.2*look.x);
  if(kind==PlantStalk) albedo=lerp(albedo,lerp(style.straw*.8,float3(.25,.14,.10),look.x),saturate(v.height*2.2-.5));
  if(kind==PlantHerb) albedo=style.herb*lerp(.62,1.45,look.z)*lerp(.8,1.12,v.height);
  float3 through=kind==PlantDry ? albedo*float3(.62,.55,.38) : PlantThrough(albedo);
  if(v.part==1) {
    albedo=petals.rgb*lerp(.82,1.16,look.z);
    through=albedo*.55;
  } else if(v.part==2) {
    albedo=form0==PlantDaisy ? float3(.62,.36,.012) : form0==PlantButtercup ? float3(.52,.33,.015) : petals.rgb*.4;
    through=0;
  }

  // Lit from both sides: the side in view sends the sun back if it faces it, and lets it through if not.
  const float3 view=normalize(eye.xyz-v.world);
  float3 n=v.normal;
  if(dot(n,view)<0) n=-n;
  const float facing=dot(n,sunDir.xyz);
  // The meadow shades itself. The way through the stems is longer the lower the sun stands above the slope.
  const float2 tilt=light.xy*2-1;
  const float3 ground=float3(tilt.x,sqrt(saturate(1-dot(tilt,tilt))),tilt.y);
  const float depth=v.part!=0 ? 0 : IsBloom(kind) ? .9*(1-v.height) : kind==PlantHerb ? .75*(1-v.height) : 1-v.height;
  const float shade=exp(-sunColor.w*depth*.85/max(dot(ground,sunDir.xyz),.3));
  const float open=lerp(.32,1,saturate(1-depth*(.6+.4*depth)));
  const float sun=lerp(light.z,light.w,v.height)*CloudSunlight(v.world,sunDir.xyz,cloudBand,cloudPlace)*shade;
  const float3 beam=sunColor.rgb*(sunDir.w*sun);
  float3 color=beam*(albedo*saturate(facing)+through*saturate(-facing));
  // Leaves scatter what they let through mostly onward, so they glow when seen against the sun.
  const float toward=saturate(dot(-view,sunDir.xyz));
  color+=beam*through*(.55*toward*toward*toward*saturate(.35-facing));
  const float3 above=lerp(lowLight.rgb,skyTop.rgb,n.y*.5+.5),behind=lerp(lowLight.rgb,skyTop.rgb,.5-n.y*.5);
  color+=(albedo*above+through*.6*behind)*(skyTop.w*open);
  // Blades are waxy: a broad, weak shine on the side that faces the sun.
  if(v.part==0) {
    const float3 middle=normalize(view+sunDir.xyz);
    color+=beam*(.055*pow(saturate(dot(n,middle)),14)*v.height);
  }
  // Far away the blade turns into the meadow as the ground below shows it.
  if(list.z==PlantFar && v.part==0) {
    const float3 meadow=lerp(PlantGreen(style,look.z),style.straw,.62*look.y*style.dry);
    const float3 seen=MeadowSeen(meadow,ground,view,sunDir.xyz)*
      (beam/max(shade,1e-3)*saturate(dot(ground,sunDir.xyz))+lerp(lowLight.rgb,skyTop.rgb,ground.y*.5+.5)*skyTop.w);
    color=lerp(color,seen*(.8+.4*v.height),PlantMelt(PlantReach(limits.x,style.height),distance(eye.xyz,plant.root)));
  }
  if(list.w!=0u) color=list.z==PlantNear ? float3(.8,.1,.05) : list.z==PlantMiddle ? float3(.1,.7,.1) : list.z==PlantFar ? float3(.1,.2,.9) : float3(.9,.8,.1);
  o.color=color;
  return o;
}

float4 PSMain(VSOut i):SV_Target0
{
  const float3 to=i.world-frame.cameraPos.xyz;
  const float away=length(to);
  const float3 dir=to/max(away,1e-4);
  return float4(ThroughClouds(Fogged(i.color,dir,away,i.pos.xy),dir,away,i.pos.xy),1);
}
