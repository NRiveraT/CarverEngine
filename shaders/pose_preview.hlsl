[[vk::binding(0,1)]] cbuffer Preview : register(b0,space1) {float4x4 vp; float4x4 normalMatrix; float4 tint;};
struct InVertex {
  [[vk::location(0)]] float3 position : TEXCOORD0;
  [[vk::location(1)]] float3 normal : TEXCOORD1;
};
struct OutVertex {
  float4 position : SV_Position;
  [[vk::location(0)]] float3 color : TEXCOORD0;
};
OutVertex VSMain(InVertex v) {
  OutVertex o;
  o.position=mul(vp,float4(v.position,1));
  float3 n=mul(normalMatrix,float4(v.normal,0)).xyz;
  n*=rsqrt(max(dot(n,n),1e-8));
  float key=saturate(dot(n,float3(-.45,.65,.61)));
  float rim=pow(1-saturate(abs(n.z)),3);
  o.color=sqrt(saturate((.16+.8*key)*tint.rgb+.12*rim));
  return o;
}
float4 PSMain(OutVertex i):SV_Target0 {return float4(i.color,1);}
