// The waves at one moment. Moves the starting amplitudes of WaterSpectrum.h on in
// time and turns them into heights, sideways motion and slopes with an inverse
// FFT (Tessendorf 2001). The first pass transforms rows into a buffer, the
// second transforms columns into the images. Each band fills two layers:
//   band      sideways motion x and z, height, change of sideways x along z
//   band + 3  slope along x and z, change of sideways x along x and z along z
[[vk::binding(0,0)]] StructuredBuffer<float4> start : register(t0,space0);
// Storage binds one layer at a time.
[[vk::image_format("rgba16f")]] [[vk::binding(0,1)]] RWTexture2D<float4> shape0 : register(u0,space1);
[[vk::image_format("rgba16f")]] [[vk::binding(1,1)]] RWTexture2D<float4> shape1 : register(u1,space1);
[[vk::image_format("rgba16f")]] [[vk::binding(2,1)]] RWTexture2D<float4> shape2 : register(u2,space1);
[[vk::image_format("rgba16f")]] [[vk::binding(3,1)]] RWTexture2D<float4> slope0 : register(u3,space1);
[[vk::image_format("rgba16f")]] [[vk::binding(4,1)]] RWTexture2D<float4> slope1 : register(u4,space1);
[[vk::image_format("rgba16f")]] [[vk::binding(5,1)]] RWTexture2D<float4> slope2 : register(u5,space1);
[[vk::binding(6,1)]] RWStructuredBuffer<float4> work : register(u6,space1);
[[vk::binding(0,2)]] cbuffer Waves : register(b0,space2) {
  float4 patch; // metres covered by each band
  float4 clock; // seconds of water, 0 for the row pass or 1 for the column pass
};
static const uint Side=256,Stages=8;
static const float Tau=6.28318530718,Gravity=9.81;

// Four complex signals, each holding two real ones.
struct Signal {float4 a,b;};
groupshared Signal lanes[2][Side];

float2 Turn(float2 v,float2 w) {return float2(v.x*w.x-v.y*w.y,v.x*w.y+v.y*w.x);}
float4 Turn2(float4 v,float2 w) {return float4(Turn(v.xy,w),Turn(v.zw,w));}
// The transform of one real signal in the real part and another in the
// imaginary part.
float2 Pack(float2 real,float2 imaginary) {return float2(real.x-imaginary.y,real.y+imaginary.x);}

Signal Evolve(uint band,uint2 cell) {
  const float2 k=Tau/patch[band]*(float2(cell)-Side/2);
  const float size=length(k);
  Signal s=(Signal)0;
  if(size<1e-6) return s;
  const float4 from=start[(band*Side+cell.y)*Side+cell.x];
  float2 w;
  sincos(sqrt(Gravity*size)*clock.x,w.y,w.x);
  const float2 h=Turn(from.xy,float2(w.x,-w.y))+Turn(from.zw,w);
  const float2 ih=float2(-h.y,h.x),unit=k/size;
  s.a=float4(Pack(ih*unit.x,ih*unit.y),Pack(h,-h*k.x*unit.y));
  s.b=float4(Pack(ih*k.x,ih*k.y),Pack(-h*k.x*unit.x,-h*k.y*unit.y));
  return s;
}

void Store(uint band,uint2 at,float4 shape,float4 slope) {
  if(band==0) {shape0[at]=shape; slope0[at]=slope;}
  else if(band==1) {shape1[at]=shape; slope1[at]=slope;}
  else {shape2[at]=shape; slope2[at]=slope;}
}

// One radix-2 butterfly of each Stockham stage per thread.
[numthreads(128,1,1)]
void CSMain(uint3 group : SV_GroupID,uint lane : SV_GroupIndex) {
  const uint across=group.y,band=group.z;
  const bool columns=clock.y>.5;
  uint i;
  [unroll] for(i=0;i<2;++i) {
    const uint at=lane+i*Side/2;
    if(columns) {
      const uint from=2*((band*Side+at)*Side+across);
      lanes[0][at].a=work[from];
      lanes[0][at].b=work[from+1];
    } else lanes[0][at]=Evolve(band,uint2(at,across));
  }
  [unroll] for(uint stage=0;stage<Stages;++stage) {
    GroupMemoryBarrierWithGroupSync();
    const uint source=stage&1,span=1u<<stage,k=lane&(span-1);
    float2 w;
    sincos(.5*Tau*k/span,w.y,w.x);
    const Signal low=lanes[source][lane],high=lanes[source][lane+Side/2];
    const float4 a=Turn2(high.a,w),b=Turn2(high.b,w);
    const uint to=2*lane-k;
    lanes[1-source][to].a=low.a+a;
    lanes[1-source][to].b=low.b+b;
    lanes[1-source][to+span].a=low.a-a;
    lanes[1-source][to+span].b=low.b-b;
  }
  GroupMemoryBarrierWithGroupSync();
  [unroll] for(i=0;i<2;++i) {
    const uint at=lane+i*Side/2;
    const Signal s=lanes[Stages&1][at];
    if(columns) {
      // The spectrum is centred, which flips the sign of every other texel.
      const float sign=((at+across)&1) ? -1 : 1;
      Store(band,uint2(across,at),sign*s.a,sign*s.b);
    } else {
      const uint to=2*((band*Side+across)*Side+at);
      work[to]=s.a;
      work[to+1]=s.b;
    }
  }
}
