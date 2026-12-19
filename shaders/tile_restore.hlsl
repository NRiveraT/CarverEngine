// Restore the static minimum at the exact pixel before dynamic depth tests.
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float> source : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState pointDepth : register(s0,space2);
[[vk::binding(0,3)]] cbuffer Offset : register(b0,space3) { int4 offset; };
float4 VSMain(uint id:SV_VertexID):SV_Position {
  return float4(float2((id<<1)&2,id&2)*2-1,1,1);
}
float PSMain(float4 pixel:SV_Position):SV_Depth {
  return source.Load(int3(int2(pixel.xy)+offset.xy,0));
}
