// Shadow maps of up to four lamps, one colour channel each, for opaque pixels.
// Inside mesh.hlsl the same filter slows the whole surface shader down, also
// where no lamp shines.
#include "occlusion.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float> depthIn : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState depthState : register(s0,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] Texture2D<float> localAtlas : register(t1,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] SamplerState localSampler : register(s1,space2);
#include "occlusion_depth.hlsli"
#include "local_light.hlsli"
// Mirrors Renderer::LampMask. Faces are packed, six for each lamp.
[[vk::binding(1,3)]] cbuffer Lamps : register(b1,space3) {
  float4x4 world;   // from the axes above
  float4 settings;  // lamps, fewer samples, half resolution first, depth tolerance
  GpuLight lamps[4];
  float4x4 faces[24];
  float4 tiles[24];
};
LocalFace ReadFace(uint i) {
  LocalFace face;
  face.projection=faces[i];
  face.tile=tiles[i];
  return face;
}
bool CompactShadows() {return settings.y>0;}
#define FAST_SHADOWS
#include "local_pcss.hlsli"

float4 Shadows(int2 pixel,float4 wanted) {
  const float3 P=At(pixel);
  const float3 p=mul(world,float4(P,1)).xyz;
  const float3 n=normalize(mul((float3x3)world,Normal(pixel,P)));
  float4 result=1;
  [loop] for (int i=0;i<int(settings.x);++i) {
    if (wanted[i]<=0) continue;
    const GpuLight lamp=lamps[i];
    const float3 way=lamp.positionRange.xyz-p;
    const float d2=dot(way,way);
    if (d2>=lamp.positionRange.w*lamp.positionRange.w) continue;
    const float3 l=way*rsqrt(max(d2,1e-8));
    if (lamp.direction.w>-1 && dot(-l,lamp.direction.xyz)<=lamp.direction.w) continue;
    result[i]=LocalVisibility(lamp,p,n,n,saturate(dot(n,l)));
  }
  return result;
}

#ifdef HALF_RESOLUTION
// Every second pixel of every second row.
float4 PSMain(float4 pos:SV_Position):SV_Target0 {
  const int2 pixel=int2(rect.xy)+2*int2(pos.xy);
  if (depthIn.Load(int3(pixel,0))<=0) return 1;
  return Shadows(pixel,1);
}
#else
[[vk::combinedImageSampler]][[vk::binding(2,2)]] Texture2D<float4> halfIn : register(t2,space2);
[[vk::combinedImageSampler]][[vk::binding(2,2)]] SamplerState halfState : register(s2,space2);
// Smaller of the two steps, so an outline on one side does not count.
float Step(int2 p,int2 way,float centre) {
  const float a=depthIn.Load(int3(min(p+way,int2(rect.zw)-1),0))-centre;
  const float b=centre-depthIn.Load(int3(max(p-way,int2(rect.xy)),0));
  return abs(a)<abs(b) ? a : b;
}
// Blends the half resolution results where they lie on this pixel's surface and
// agree. Shadow edges and outlines run the filter again, so they stay sharp.
float4 PSMain(float4 pos:SV_Position):SV_Target0 {
  const int2 pixel=int2(pos.xy);
  const float centre=depthIn.Load(int3(pixel,0));
  if (centre<=0) return 1;
  if (settings.z<=0) return Shadows(pixel,1);
  const int2 at=pixel-int2(rect.xy),base=at>>1,odd=at&1;
  // This pixel is one of the samples.
  if (!any(odd)) return halfIn.Load(int3(base,0));
  // Depth is linear across a plane.
  const float2 slope=float2(Step(pixel,int2(1,0),centre),Step(pixel,int2(0,1),centre));
  const int2 last=(int2(rect.zw)-int2(rect.xy)-1)>>1;
  float4 low=1,high=0,sum=0;
  float found=0;
  [loop] for (int i=0;i<4;++i) {
    const int2 side=int2(i&1,i>>1);
    if (any(side>odd) || any(base+side>last)) continue;
    const int2 away=2*side-odd;
    const float z=depthIn.Load(int3(pixel+away,0));
    if (abs(z-centre-dot(slope,float2(away)))>settings.w*centre) continue;
    const float4 value=halfIn.Load(int3(base+side,0));
    low=min(low,value);
    high=max(high,value);
    sum+=value;
    ++found;
  }
  const float4 unsure=found<1 ? 1 : float4(high-low>.4);
  [branch] if (any(unsure*step(float4(.5,1.5,2.5,3.5),settings.x)>0)) {
    const float4 exact=Shadows(pixel,unsure);
    return select(unsure>0,exact,sum/max(found,1));
  }
  return sum/max(found,1);
}
#endif
