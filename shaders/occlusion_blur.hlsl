// Averages one 4x4 noise block around each texel, within one surface.
#include "occlusion.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float2> source : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState sourceState : register(s0,space2);

float2 PSMain(float4 pos:SV_Position):SV_Target0 {
  const int2 p=int2(pos.xy),lo=int2(rect.xy)/int(options.x),hi=(int2(rect.zw)-1)/int(options.x);
  const float2 centre=source.Load(int3(p,0));
  if (centre.y>=Sky) return centre;
  float2 tap[5][5];
  [unroll] for (int y=0;y<5;++y) [unroll] for (int x=0;x<5;++x) {
    tap[y][x]=source.Load(int3(clamp(p+int2(x,y)-2,lo,hi),0));
    tap[y][x].y=1/tap[y][x].y;
  }
  // The inverse of distance is linear across a plane, so a floor seen at a
  // grazing angle still counts as one surface.
  const float here=1/centre.y;
  const float2 a=float2(tap[2][3].y,tap[3][2].y)-here,b=here-float2(tap[2][1].y,tap[1][2].y);
  const float2 slope=select(abs(a)<abs(b),a,b);
  float sum=0,total=0;
  [unroll] for (int j=0;j<5;++j) [unroll] for (int i=0;i<5;++i) {
    const float2 o=float2(i,j)-2;
    const float error=abs(tap[j][i].y-here-dot(slope,o))*centre.y;
    const float w=(abs(o.x)>1 ? .5 : 1)*(abs(o.y)>1 ? .5 : 1)*exp(-20*error);
    sum+=w*tap[j][i].x;
    total+=w;
  }
  return float2(sum/total,centre.y);
}
