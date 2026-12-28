// How far it is to the shore, and which way. Waves follow it. The outline is a
// blurred one, so single rocks do not count. Distances come from jump flooding
// (Rong and Tan 2006, "Jump flooding in GPU").
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float4> last : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState lastState : register(s0,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] Texture2D<float2> groundMap : register(t1,space2);
[[vk::combinedImageSampler]][[vk::binding(1,2)]] SamplerState groundState : register(s1,space2);
[[vk::binding(0,3)]] cbuffer Step : register(b0,space3) {
  float4 step; // 0 finds land, 1 jumps, 2 measures, 3 smooths and turns into a direction; texels to jump; 1/texels; metres across
  float4 look; // mip of the ground map that shows land
};
float4 PSMain(float4 pos : SV_Position) : SV_Target0 {
  const float2 uv=pos.xy*step.z;
  const int side=int(round(1/step.z));
  const int2 p=int2(pos.xy);
  if(step.x<.5) return groundMap.SampleLevel(groundState,uv,look.x).x>0 ? float4(uv,0,1) : 0;
  if(step.x<1.5) {
    float4 best=0;
    float least=1e9;
    [unroll] for(int k=0;k<9;++k) {
      const int2 q=p+int(step.y)*int2(k%3-1,k/3-1);
      if(any(q<0) || any(q>=side)) continue;
      const float4 seed=last.Load(int3(q,0));
      const float d=dot(seed.xy-uv,seed.xy-uv);
      if(seed.w>0 && d<least) {least=d; best=seed;}
    }
    return best;
  }
  if(step.x<2.5) {
    const float4 seed=last.Load(int3(p,0));
    return seed.w>0 ? float4(length(seed.xy-uv)*step.w,0,0,1) : float4(step.w,0,0,0);
  }
  float2 sum=0,slope=0;
  float total=0;
  [unroll] for(int y=-2;y<=2;++y) [unroll] for(int x=-2;x<=2;++x) {
    const float4 v=last.Load(int3(clamp(p+int2(x,y),0,side-1),0));
    const float w=exp(-.3*(x*x+y*y));
    sum+=w*v.xw;
    slope+=w*float2(x,y)*v.x;
    total+=w;
  }
  // Towards the shore the distance falls.
  return float4(sum.x/total,-slope*rsqrt(max(dot(slope,slope),1e-8)),sum.y/total);
}
