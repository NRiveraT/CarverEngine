// One command per range or instance group. CPU supplies a bounded count.
// Invisible entries have zero instances. No readback and no global allocator.
struct Record {
  float4x4 model,normal;
  float4 lo,hi;
  uint4 draw,group;
  float4 material[8];
};
[[vk::binding(0,0)]] StructuredBuffer<Record> scene : register(t0,space0);
[[vk::binding(1,0)]] StructuredBuffer<float> pyramid : register(t1,space0);
[[vk::binding(0,1)]] RWStructuredBuffer<uint> args : register(u0,space1);
[[vk::binding(1,1)]] RWStructuredBuffer<uint> ids : register(u1,space1);
[[vk::binding(0,2)]] cbuffer Camera : register(b0,space2) {
  float4x4 vp;
  uint4 control; // count, view, use depth, LOD
  float4 screen; // dimensions, projection scale, pixel threshold
};

bool visible(uint index,out bool coarse) {
  float3 a=scene[index].lo.xyz,b=scene[index].hi.xyz;
  coarse=false;
  float2 low=1e30,high=-1e30;
  float nearest=0,nearW=1e30;
  [unroll] for(uint i=0;i<8;++i) {
    float4 q=mul(vp,float4((i&1)?b.x:a.x,(i&2)?b.y:a.y,(i&4)?b.z:a.z,1));
    // Near/far crossings and invalid bounds stay visible at full detail.
    if(!(q.w>.0001 && q.z>0 && q.z<q.w) || !all(isfinite(q))) return true;
    float3 p=q.xyz/q.w;
    low=min(low,p.xy); high=max(high,p.xy);
    nearest=max(nearest,p.z);
    nearW=min(nearW,q.w);
  }
  if(any(low>1.0001)||any(high< -1.0001)) return false;
  if(control.y!=0) return true;
  float error=scene[index].lo.w;
  coarse=control.w && error>0 && error*screen.z<=nearW*screen.w;
  if(!control.z) return true;
  float2 l=(float2(low.x,-high.y)*.5+.5)*screen.xy-2;
  float2 h=(float2(high.x,-low.y)*.5+.5)*screen.xy+2;
  if(any(l<0)||any(h>=screen.xy)) return true;
  bool large=any(h-l>24);
  uint size=large?32:8;
  uint2 first=uint2(l)/size,last=uint2(h)/size;
  if(any(last-first>4)) return true;
  [loop] for(uint y=first.y;y<=last.y;++y)
    [loop] for(uint x=first.x;x<=last.x;++x) {
      float z=pyramid[large?240*136+y*60+x:y*240+x];
      if(!(nearest+0.00001<z)) return true;
    }
  return false;
}
[numthreads(64,1,1)]
void CSMain(uint3 tid:SV_DispatchThreadID) {
  uint slot=tid.x;
  if(slot>=control.x) return;
  uint count=control.y?1:(scene[slot].group.w?scene[slot].group.x:0);
  uint live=0,index=slot;
  bool coarse=false;
  [loop] for(uint i=0;i<min(count,16u);++i) {
    if(index>=control.x) break;
    bool useLow;
    if(visible(index,useLow)) {
      if(!control.y) ids[slot*16+live]=index;
      ++live;
      coarse=useLow;
    }
    index=scene[index].group.y;
  }
  uint4 range=scene[slot].draw;
  uint at=(control.y*4096+slot)*5;
  bool lod=coarse && count==1 && range.w!=0;
  args[at]=lod?range.w:range.y;
  args[at+1]=live;
  args[at+2]=lod?range.z:range.x;
  args[at+3]=0;
  args[at+4]=0;
}
