// Shadow maps of up to four lamps, one colour channel each, for opaque pixels.
// Inside mesh.hlsl the same filter slows the whole surface shader down, also
// where no lamp shines.
#define FAST_SHADOWS
#include "occlusion.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float> depthIn : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState depthState : register(s0,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] Texture2D<float> localAtlas : register(t1,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] SamplerState localSampler : register(s1,space2);
#ifndef HALF_RESOLUTION
[[vk::combinedImageSampler]][[vk::binding(2,2)]] Texture2D<float4> halfIn : register(t2,space2);
[[vk::combinedImageSampler]][[vk::binding(2,2)]] SamplerState halfState : register(s2,space2);
#endif
#include "occlusion_depth.hlsli"
#include "local_light.hlsli"
// Mirrors Renderer::RunLampMask. Faces are packed, six for each lamp.
[[vk::binding(1,3)]] cbuffer Lamps : register(b1,space3) {
  float4x4 world;   // from the axes above
  float4 settings;  // lamps, fewer samples, half resolution first, depth tolerance
  GpuLight lamps[4];
  float4x4 faces[24];
  float4 tiles[24];
  float4 atlas;     // xy = 1 / its texels, z = CopyError for every metre of distance, w = texels a caster may lie off
};
LocalFace ReadFace(uint i) {
  LocalFace face;
  face.projection=faces[i];
  face.tile=tiles[i];
  return face;
}
bool CompactShadows() {return settings.y>0;}
float2 AtlasTexel() {return atlas.xy;}
#include "local_pcss.hlsli"

typedef float4 ShadowValue;
bool HalfFirst() {return settings.z>0;}
float4 Shadows(int2 pixel,float4 wanted,out float4 width) {
  const float3 P=At(pixel);
  const float3 p=mul(world,float4(P,1)).xyz;
  const float3 n=normalize(mul((float3x3)world,Normal(pixel,P)));
  const float spacing=SampleWidth(P);
  const float2 noise=ShadowNoise(p,n,spacing);
  // Lamps past the last one have an empty channel, not a missing one.
  float4 result=1;
  width=0;
  [loop] for (int i=0;i<int(settings.x);++i) {
    if (wanted[i]<=0) continue;
    const GpuLight lamp=lamps[i];
    const float3 way=lamp.positionRange.xyz-p;
    const float d2=dot(way,way);
    if (d2>=lamp.positionRange.w*lamp.positionRange.w) continue;
    const float3 l=way*rsqrt(max(d2,1e-8));
    if (lamp.direction.w>-1 && dot(-l,lamp.direction.xyz)<=lamp.direction.w) continue;
    const ShadowEdge edge=LocalShadow(lamp,p,n,n,saturate(dot(n,l)),noise,float2(atlas.z*(Flat() ? 1 : P.z),atlas.w));
    result[i]=edge.lit;
    width[i]=edge.width/spacing;
  }
  return result;
}
#include "shadow_image.hlsli"
