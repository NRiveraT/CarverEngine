#include "common.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float4> colorIn : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState edgeClamp : register(s0,space2);
[[vk::binding(0,3)]] cbuffer Fsr : register(b0,space3) {
  float4 inputRect;
  float4 outputRect;
  float4 controls; // linear sharpness, apply sharpening
};
#define A_GPU 1
#define A_HLSL 1
#define A_NO_16_BIT_CAST 1
#include "../third_party/ffx-fsr/ffx_a.h"
#define FSR_RCAS_F 1
#define FSR_RCAS_DENOISE 1
#include "../third_party/ffx-fsr/ffx_fsr1.h"

AF4 FsrRcasLoadF(ASU2 p) {return colorIn.Load(int3(clamp(p,0,int2(outputRect.zw)-1),0));}
void FsrRcasInputF(inout AF1 r,inout AF1 g,inout AF1 b) {}

float4 PSMain(float4 pos:SV_Position):SV_Target0 {
  int2 p=int2(pos.xy)-int2(outputRect.xy);
  float3 rgb;
  [branch] if (controls.y>0 && controls.x>0) {
    uint4 con;
    FsrRcasCon(con,-log2(max(controls.x,.0001)));
    FsrRcasF(rgb.r,rgb.g,rgb.b,uint2(p),con);
  } else rgb=FsrRcasLoadF(p).rgb;
  return float4(controls.y>0 ? DitherDisplay(rgb,pos.xy) : rgb,1);
}
