// Sunlight that the small waves gather on the ground below them. A net of light
// rays is drawn where it lands: where the net tightens, light gets brighter,
// and folds add up. One layer per depth, repeating like the waves.
[[vk::combinedImageSampler]][[vk::binding(0,0)]] Texture2DArray<float4> fields : register(t0,space0);
[[vk::combinedImageSampler]][[vk::binding(0,0)]] SamplerState fieldState : register(s0,space0);
[[vk::binding(0,1)]] cbuffer Net : register(b0,space1) {
  float4 net; // metres the image covers, metres of water, gain of the waves, mip of the waves
};
struct Ray {
  float4 pos : SV_Position;
  float2 from : TEXCOORD0; // where the ray entered, in images
};
static const uint Side=32,Across=10;
Ray VSMain(uint vertex : SV_VertexID,uint block : SV_InstanceID) {
  // Eight squares span the image. One more on each side covers what drifts in.
  const float2 cell=float2(vertex%(Side+1),vertex/(Side+1))/Side;
  Ray o;
  o.from=(float2(block%Across,block/Across)-1+cell)/8;
  // Water bends light by a quarter of the slope (1 - 1/1.333).
  const float2 slope=net.z*fields.SampleLevel(fieldState,float3(o.from,5),net.w).xy;
  const float2 lands=o.from+.25*net.y/net.x*slope;
  o.pos=float4(lands*float2(2,-2)+float2(-1,1),0,1);
  return o;
}
float PSMain(Ray i) : SV_Target0 {
  uint width=512;
  const float2 dx=ddx(i.from),dy=ddy(i.from);
  return min(abs(dx.x*dy.y-dx.y*dy.x)*width*width,24);
}
