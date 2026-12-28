// What lies under water and along its edge, seen from above. x is the height of
// the ground over the surface at rest. y is 1 where solid ground reaches out of
// the water: the view starts just above the surface, so inside a rock or a wall
// it meets the back of a triangle first. A second image, seen from high above,
// keeps the top of whatever stands around the water. y is 1 where something does.
[[vk::binding(0,1)]] cbuffer Object : register(b0,space1) {
  float4x4 viewProj,model;
  float4 level; // height of the surface at rest, height given to the back of a triangle
};
struct Ground {
  float4 pos : SV_Position;
  float height : TEXCOORD0;
};
Ground VSMain([[vk::location(0)]] float3 position : TEXCOORD0) {
  const float4 world=mul(model,float4(position,1));
  Ground o;
  o.pos=mul(viewProj,world);
  o.height=world.y-level.x;
  return o;
}
float2 PSMain(Ground i,bool front : SV_IsFrontFace) : SV_Target0 {
  return front ? float2(clamp(i.height,-30,60),i.height>0 ? 1 : 0) : float2(level.y,1);
}
