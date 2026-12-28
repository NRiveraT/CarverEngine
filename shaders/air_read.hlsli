// The atmosphere as the surfaces, the water, the plants and the sky read it. air.hlsl made it for this
// frame. It lies behind the clouds in cloudField, which the includer declares with cloudSampler.
// frame.ground.w is 0 while the level has a gradient sky, else 2 plus the cosine between the zenith and
// the line where land and sky meet.
#include "air.hlsli"

float3 AirLayer(float2 texel,int layer)
{
  return cloudField.SampleLevel(cloudSampler,float3(texel/float2(AirFieldWide,AirFieldHigh),(layer+.5)/AirLayers),0).rgb;
}

// The haze between the eye and a point: what it takes away and what it adds.
float3 ThroughAir(float3 color,float metres,float2 pixel)
{
  const float slice=sqrt(saturate(metres*(.001/AirReach)))*AirSlices-1;
  const float2 uv=(pixel-frame.fogViewport.xy)*frame.fogViewport.zw;
  const float2 at=clamp(uv*AirTile,.5,AirTile-.5);
  const int low=clamp(int(floor(slice)),0,AirSlices-1),high=min(low+1,AirSlices-1);
  const float2 a=float2(low%8,low/8)*AirTile+at,b=float2(high%8,high/8)*AirTile+at;
  const float between=saturate(slice-low);
  float3 glow=lerp(AirLayer(a,AirGlow),AirLayer(b,AirGlow),between);
  float3 clear=lerp(AirLayer(a,AirClear),AirLayer(b,AirClear),between);
  const float begun=saturate(slice+1); // closer than the first slice
  return color*lerp(1,clear,begun)+glow*begun;
}

// The sky without the disc of the sun. Below the horizon the land beyond the level.
float3 AirSky(float3 dir)
{
  const float2 a=normalize(dir.xz+float2(1e-7,0)),b=normalize(frame.sunDir.xz+float2(1e-7,0));
  return AirLayer(AirSkyPlace(dir.y,dot(a,b),frame.ground.w-2),AirPicture);
}

// Light of the sky and of the land around on a white surface with this normal, in a level of either kind
// of sky. Multiply it by how much sky the point sees.
float3 SkyIrradiance(float3 n)
{
  [branch] if(frame.ground.w<=0) return lerp(frame.ground.rgb,frame.skyTop.rgb,n.y*.5+.5)*frame.params.y;
  const float2 at=clamp(AirFold(n)*AirLightSide,.5,AirLightSide-.5);
  return AirLayer(float2(at.x,AirLightTop+at.y),AirClear);
}

// What a mirror shows in a direction, without the sun: sharp at roughness 0, the light of a whole
// hemisphere at 1.
float3 SkyRadiance(float3 dir,float roughness)
{
  [branch] if(frame.ground.w<=0) {
    const float3 sharp=dir.y>=0 ? lerp(frame.skyHorizon.rgb,frame.skyTop.rgb,sqrt(dir.y)) : lerp(frame.skyHorizon.rgb,frame.ground.rgb,saturate(-6*dir.y));
    return lerp(sharp*frame.params.y,SkyIrradiance(dir),roughness*roughness);
  }
  return lerp(AirSky(dir),SkyIrradiance(dir),roughness*roughness);
}
