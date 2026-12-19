// The depth test retains the first pane along the sun ray. A receiver
// closer than that pane must remain white, including fog in front of it.
[[vk::binding(0,1)]] cbuffer Projection : register(b0,space1) {float4x4 lightModel;};
[[vk::binding(0,3)]] cbuffer Pane : register(b0,space3) {float4 glass;};
float4 VSMain([[vk::location(0)]] float3 p:TEXCOORD0):SV_Position
{
  return mul(lightModel,float4(p,1));
}
float4 PSMain(float4 p:SV_Position):SV_Target0
{
  return float4(glass.rgb*(1-glass.a),saturate(p.z));
}
