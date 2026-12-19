// Sun projection is orthographic and uses conventional Z in both stages.
// The camera's reverse-Z convention never applies to this depth texture.
float2 SunUV(float2 clipXY)
{
  return clipXY*float2(.5,-.5)+.5;
}

float ReadSunDepth(float2 centre,float2 size)
{
  return shadowMap.SampleLevel(shadowSampler,centre/size,0);
}

// 0 = full scene, 1 = inner tile, 2 = middle tile.
// All three use the same light-space Z. Fade before the PCSS footprint
// reaches a tile edge, including in fog and diagnostic views.
float3 SunClip(float3 p,int layer)
{
  if(!layer) return mul(frame.lightViewProj,float4(p,1)).xyz;
  float3 c=mul(frame.nearVP,float4(p,1)).xyz;
  if(layer==2) c.xy=c.xy*frame.middleXY.z+frame.middleXY.xy;
  return c;
}
float TileWeight(float3 p,int layer)
{
  if(frame.nearParams.x<=0 || (layer==2 && frame.middleXY.w==0)) return 0;
  float2 xy=abs(SunClip(p,layer).xy);
  return 1-smoothstep(.84,.96,max(xy.x,xy.y));
}
float SunBias(int layer) {
  return layer==2 ? frame.middleParams.w : layer==1 ? frame.nearParams.w : frame.shadow.y;
}
float2 SunStep(int layer) {
  return layer==2 ? frame.middleParams.xx : layer==1 ? frame.nearParams.yy : frame.sunFilter.xy;
}
float TileDepth(float2 uv,int layer)
{
  float edge=.5/max(frame.nearParams.x,1);
  uv=clamp(uv,edge,1-edge);
  return nearSun.SampleLevel(nearSampler,float2((uv.x+layer-1)*.5,uv.y),0);
}
// Return receiver depth, stored depth, visibility and projection validity.
// A fog sample has no receiver plane or geometric normal to offset.
float4 AirShadow(float3 p,float2 size)
{
  float3 c=mul(frame.lightViewProj,float4(p,1)).xyz;
  if (frame.shadow.x<.5 || any(abs(c.xy)>1) || c.z<0 || c.z>1) return 0;
  // Most froxels are inside a single tile. Avoid two redundant depth
  // reads there, retaining the same cascade weights at transitions.
  float fine=TileWeight(p,1);
  float mid=TileWeight(p,2);
  if(fine>=1 || (fine<=0 && mid>=1)) {
    int layer=fine>=1 ? 1 : 2;
    float z=TileDepth(SunUV(SunClip(p,layer).xy),layer);
    return float4(c.z,z,FogVisibility(c.z,z,SunBias(layer)),1);
  }
  float2 centre=clamp(floor(SunUV(c.xy)*size),0,size-1)+.5;
  float stored=ReadSunDepth(centre,size);
  float lit=FogVisibility(c.z,stored,frame.shadow.y);
  [unroll] for(int layer=2;layer>=1;--layer) {
    float weight=layer==2 ? mid : fine;
    if(weight>0) {
      float z=TileDepth(SunUV(SunClip(p,layer).xy),layer);
      lit=lerp(lit,FogVisibility(c.z,z,SunBias(layer)),weight);
      if(weight>=.5) stored=z;
    }
  }
  return float4(c.z,stored,lit,1);
}

float3 PaneAt(float3 p,int tile)
{
  float3 clip=SunClip(p,tile);
  if(any(abs(clip.xy)>1) || clip.z<=0 || clip.z>1) return 1;
  float edge=.5/frame.transmit.x;
  float2 uv=clamp(SunUV(clip.xy),edge,1-edge);
  float4 pane=transmission.SampleLevel(transmitSampler,float2((uv.x+tile)*.5,uv.y),0);
  return clip.z>pane.a+frame.transmit.y ? pane.rgb : 1;
}
float3 SunTint(float3 p)
{
  if(frame.transmit.x<=0) return 1;
  float fine=TileWeight(p,1);
  if(fine>=1) return PaneAt(p,1);
  float3 coarse=PaneAt(p,0);
  if(fine<=0) return coarse;
  return lerp(coarse,PaneAt(p,1),fine);
}

float3 FogRay(float2 uv)
{
  float4 world=mul(frame.invViewProj,float4(uv*float2(2,-2)+float2(-1,1),.5,1));
  return normalize(world.xyz/world.w-frame.cameraPos.xyz);
}