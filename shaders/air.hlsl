// The sky and the haze of this frame, from the two tables Atmosphere.cpp made (Hillaire 2020). Writes the
// layers behind the clouds in their texture: a picture of the sky, what the air adds to and takes from
// everything drawn at any distance, and the light the sky gives a surface.
#include "common.hlsli"
#include "air.hlsli"

[[vk::combinedImageSampler]][[vk::binding(0,0)]] Texture2D<float4> tables : register(t0,space0);
[[vk::combinedImageSampler]][[vk::binding(0,0)]] SamplerState tableSampler : register(s0,space0);
[[vk::image_format("rgba16f")]][[vk::binding(0,1)]] RWTexture3D<float4> field : register(u0,space1);
[[vk::binding(0,2)]] cbuffer Frame : register(b0,space2) { FrameUniforms frame; };
[[vk::binding(1,2)]] cbuffer Air : register(b1,space2) {
  AirShape shape;
  float4 space;         // the sun above the atmosphere, height of the camera (km)
  float4 light[9];      // of the sky on a white surface, spherical harmonics
};

float3 TableAt(float2 texel) {return tables.SampleLevel(tableSampler,texel/float2(AirThroughWide,AirThroughHigh+AirManySide),0).rgb;}
float3 AirThroughAt(float2 texel) {return TableAt(texel);}
float3 AirManyAt(float2 texel) {return TableAt(texel+float2(0,AirThroughHigh));}
#include "air_march.hlsli"

float3 SkyLightOn(float3 n)
{
  const float3 sum=light[0].rgb*.282095+light[1].rgb*(.488603*n.y)+light[2].rgb*(.488603*n.z)+light[3].rgb*(.488603*n.x)+
    light[4].rgb*(1.092548*n.x*n.y)+light[5].rgb*(1.092548*n.y*n.z)+light[6].rgb*(.315392*(3*n.z*n.z-1))+
    light[7].rgb*(1.092548*n.x*n.z)+light[8].rgb*(.546274*(n.x*n.x-n.y*n.y));
  return max(sum,0);
}

float4 Stored(float3 color,float a) {return float4(min(color,60000),a);}

// One ray through the middle of a tile, from the camera outwards. Every slice keeps the sum up to its end.
void March(uint2 column)
{
  const float2 uv=(float2(column)+.5)/AirTile;
  const float4 world=mul(frame.invViewProj,float4(uv*float2(2,-2)+float2(-1,1),.5,1));
  const float3 dir=normalize(world.xyz/world.w-frame.cameraPos.xyz);
  const float nu=clamp(dot(dir,frame.sunDir.xyz),-1.,1.);
  const float thin=AirThinPhase(nu),dust=AirHazePhase(nu);
  const float eye=frame.cameraPos.y*.001+shape.land.w;
  AirRay ray;
  ray.light=0;
  ray.through=1;
  float from=0;
  [loop] for(int k=0;k<AirSlices;++k) {
    const float to=AirSliceEnd(k+1);
    [unroll] for(int i=0;i<2;++i) {
      const float length=.5*(to-from),t=from+(i+.5)*length;
      // The level is flat, so its layers of haze are flat too.
      const float h=max(eye+dir.y*t,shape.land.w-.4);
      ray=AirStep(ray,h,frame.sunDir.y,thin,dust,length,1,shape);
    }
    from=to;
    const uint3 at=uint3(uint2(k%8,k/8)*AirTile+column,AirGlow);
    field[at]=Stored(ray.light*space.rgb,1);
    field[at+uint3(0,0,AirClear-AirGlow)]=float4(ray.through,1);
  }
}

[numthreads(8,8,1)]
void CSMain(uint3 id:SV_DispatchThreadID)
{
  const float low=shape.land.w,height=max(space.w,low+.002);
  if(id.x<uint(AirSkyWide)) {
    if(id.y>=uint(AirSkyHigh)) return;
    const float2 ray=AirSkyRay(float2(id.xy)+.5,AirHorizon(height,low));
    const float flat=sqrt(max(1-ray.x*ray.x,0)),sunFlat=sqrt(max(1-frame.sunDir.y*frame.sunDir.y,0));
    const float nu=clamp(ray.x*frame.sunDir.y+flat*sunFlat*ray.y,-1.,1.);
    field[uint3(id.xy,AirPicture)]=Stored(AirToEdge(height,ray.x,frame.sunDir.y,nu,32,shape).light*space.rgb,1);
    return;
  }
  const uint2 at=uint2(id.x-AirSkyWide,id.y);
  if(all(at<uint(AirTile))) March(at);
  const uint2 texel=uint2(at.x,at.y-AirTile);
  if(at.y>=uint(AirTile) && all(texel<uint(AirLightSide)))
    field[uint3(texel.x,AirLightTop+texel.y,AirClear)]=Stored(SkyLightOn(AirUnfold((float2(texel)+.5)/AirLightSide)),1);
}
