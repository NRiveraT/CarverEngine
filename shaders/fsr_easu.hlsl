// AMD FSR 1, full-precision path. The active input starts at (0,0) in a
// window-sized allocation. Clamp gathers to that subrect when docked.
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float4> colorIn : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState edgeClamp : register(s0,space2);
[[vk::binding(0,3)]] cbuffer Fsr : register(b0,space3) {
  float4 inputRect; // active size, allocation size
  float4 outputRect; // origin in display pixels, active size
  float4 controls;
};
#define A_GPU 1
#define A_HLSL 1
#define A_NO_16_BIT_CAST 1
#include "../third_party/ffx-fsr/ffx_a.h"
#define FSR_EASU_F 1
#include "../third_party/ffx-fsr/ffx_fsr1.h"

// The right and bottom taps of the last gather could read another dock.
// Repeat the last active column and row in gather order (BL, BR, TR, TL).
float4 ClampGather(float4 v,float2 p) {
  bool2 last=p*inputRect.zw>=inputRect.xy-.5;
  if(last.x) v=v.xxww;
  if(last.y) v=v.wzzw;
  return v;
}
AF4 FsrEasuRF(AF2 p) {return ClampGather(colorIn.GatherRed(edgeClamp,min(p,inputRect.xy/inputRect.zw)),p);}
AF4 FsrEasuGF(AF2 p) {return ClampGather(colorIn.GatherGreen(edgeClamp,min(p,inputRect.xy/inputRect.zw)),p);}
AF4 FsrEasuBF(AF2 p) {return ClampGather(colorIn.GatherBlue(edgeClamp,min(p,inputRect.xy/inputRect.zw)),p);}

float4 PSMain(float4 pos:SV_Position):SV_Target0 {
  uint4 c0,c1,c2,c3;
  FsrEasuCon(c0,c1,c2,c3,inputRect.x,inputRect.y,inputRect.z,inputRect.w,outputRect.z,outputRect.w);
  float3 rgb;
  FsrEasuF(rgb,uint2(pos.xy),c0,c1,c2,c3);
  return float4(saturate(rgb),1);
}
