// Moves the push window of plant_push.hlsli on by one frame. A foot presses plants away from itself.
// When it is gone they swing back past their rest a few times, and stay a little bent for seconds.
#include "plant_push.hlsli"
[[vk::binding(0,1)]] RWStructuredBuffer<uint4> pushed : register(u0,space1);
// Mirrors plant::Push in src/engine/gpu/Plants.h.
[[vk::binding(0,2)]] cbuffer Push : register(b0,space2) {
  float4 window;       // corner in cells now, corner one frame earlier
  float4 settings;     // seconds, metres a cell, feet, forget everything
  float4 feet[64];     // position, radius
  float4 moves[64];    // metres per second along X and Z
};

[numthreads(8,8,1)]
void CSMain(uint3 id:SV_DispatchThreadID)
{
  // The one place of the window that this cell stands for.
  const int side=int(PushSide);
  const int2 corner=int2(window.xy),old=int2(window.zw);
  const int2 cell=corner+int2((uint2(int2(id.xy)-corner))&uint(side-1));
  const uint slot=PushSlot(cell);
  PushCell c=(PushCell)0;
  if(settings.w<=0 && all(cell>=old) && all(cell<old+side)) c=ReadPush(pushed[slot]);
  const float2 p=(float2(cell)+.5)*settings.y;
  const float seconds=settings.x;

  // Swing back: 1.25 times a second, losing half of the swing each time.
  const float quick=2*3.14159265*1.25;
  const uint steps=max(1u,uint(ceil(seconds/.012)));
  const float step0=seconds/float(steps);
  [loop] for(uint k=0;k<min(steps,16u);++k) {
    c.speed+=(quick*quick*(c.tired-c.bend)-2*.17*quick*c.speed)*step0;
    c.bend+=c.speed*step0;
  }
  c.tired*=exp(-seconds/2.6);

  [loop] for(uint i=0;i<uint(settings.z);++i) {
    const float2 to=p-feet[i].xz;
    const float reach=feet[i].w,far=length(to);
    if(far>=reach) continue;
    // Away from the foot, and along with it.
    const float2 away=normalize(to/max(far,1e-3)+moves[i].xy*.35+1e-4);
    const float2 goal=away*1.32*smoothstep(0,.55,1-far/reach);
    // Only ever press farther down, never pull a plant up again.
    const float along=dot(c.bend,away);
    if(along<length(goal)) {
      c.bend+=goal-away*along;
      const float limit=length(c.bend);
      if(limit>1.35) c.bend*=1.35/limit;
      c.speed=0;
      c.tired=c.bend*.34;
      c.height=feet[i].y;
    }
  }
  pushed[slot]=WritePush(c);
}
