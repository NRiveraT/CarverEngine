// Same packed lamps and 2 m / 8 m sphere/cell intersection as ForwardGrid.
[[vk::binding(0,0)]] StructuredBuffer<uint4> lamps : register(t0,space0);
[[vk::binding(0,1)]] RWStructuredBuffer<uint4> outputGrid : register(u0,space1);
[[vk::binding(0,2)]] cbuffer Grid : register(b0,space2) {
  float4 eyeCount, distantOrigin, distantScale;
  // Mirrors ViewSlices in ForwardGrid.h.
  float4 viewRight,viewUp,viewForward,lens,slices;
};
static const uint3 ViewCells=uint3(16,9,24);
static const uint ViewStart=8192+192;

// A slice is a frustum piece. A lamp must reach its box and pass its four side
// planes. The bounds are a little loose, so a pixel on a border finds its lamp.
void SliceMask(uint i,uint count,out uint bits[8]) {
  bits=(uint[8])0;
  const uint3 cell=uint3(i%ViewCells.x,i/ViewCells.x%ViewCells.y,i/(ViewCells.x*ViewCells.y));
  const float z0=cell.z ? slices.y*exp2(cell.z/slices.z)*.999 : 0;
  const float z1=cell.z+1<ViewCells.z ? slices.y*exp2((cell.z+1)/slices.z)*1.001 : 1e9;
  const float2 a=((cell.xy-.01)/ViewCells.xy*2-1+lens.zw)/lens.xy;
  const float2 b=((cell.xy+1.01)/ViewCells.xy*2-1+lens.zw)/lens.xy;
  const float2 lo=min(a*z0,a*z1),hi=max(b*z0,b*z1);
  const float2 na=rsqrt(1+a*a),nb=rsqrt(1+b*b);
  const float3 centre=float3((lo+hi)*.5,(z0+z1)*.5);
  const float ball=length(float3(hi-lo,z1-z0))*.5+.001;
  for(uint light=0;light<count;++light) {
    const float4 s=asfloat(lamps[light*4]);
    if(s.w<=0 || asfloat(lamps[light*4+1].w)<=0) continue;
    const float4 p=float4(s.xyz,1);
    const float3 c=float3(dot(viewRight,p),dot(viewUp,p),dot(viewForward,p));
    const float r=s.w*1.001+.001;
    const float3 d=c-clamp(c,float3(lo,z0),float3(hi,z1));
    if(dot(d,d)>r*r) continue;
    if(any((c.xy-a*c.z)*na<-r) || any((b*c.z-c.xy)*nb<-r)) continue;
    const float4 cone=asfloat(lamps[light*4+2]);
    // The last slice has no far end, so no useful ball.
    if(cone.w>0 && z1<1e8) {
      const float3 dir=float3(dot(viewRight.xyz,cone.xyz),dot(viewUp.xyz,cone.xyz),dot(viewForward.xyz,cone.xyz));
      const float3 offset=centre-c;
      const float axis=dot(offset,dir);
      const float lateral=sqrt(max(0,dot(offset,offset)-axis*axis));
      if(axis<-ball || lateral*cone.w-axis*sqrt(saturate(1-cone.w*cone.w))>ball) continue;
    }
    bits[light/32]|=1u<<(light%32);
  }
}

[numthreads(64,1,1)]
void CSMain(uint3 tid:SV_DispatchThreadID) {
  uint i=tid.x,count=uint(eyeCount.w);
  if(i<count*4) outputGrid[i]=lamps[i];
  if(i>=ViewStart) {
    uint mask[8];
    SliceMask(i-ViewStart,count,mask);
    outputGrid[4*count+2*i]=uint4(mask[0],mask[1],mask[2],mask[3]);
    outputGrid[4*count+2*i+1]=uint4(mask[4],mask[5],mask[6],mask[7]);
    return;
  }
  // Three extra groups cover the entire light domain, 64 bins per
  // axis. Each lane owns one 256-bit mask, just like the near grids.
  if(i>=8192) {
    uint axis=(i-8192)/64;
    float bin=float(i%64);
    uint words[8]={0,0,0,0,0,0,0,0};
    for(uint j=0;j<count;++j) {
      float4 s=asfloat(lamps[j*4]);
      float c=(s[axis]-distantOrigin[axis])*distantScale[axis];
      float r=s.w*distantScale[axis]+.001;
      if(s.w>0 && c+r>=bin && c-r<bin+1 && asfloat(lamps[j*4+1].w)>0)
        words[j/32]|=1u<<(j%32);
    }
    outputGrid[4*count+2*i]=uint4(words[0],words[1],words[2],words[3]);
    outputGrid[4*count+2*i+1]=uint4(words[4],words[5],words[6],words[7]);
    return;
  }
  float scale=i<4096 ? .5 : .125;
  float3 lo=float3(i%16,(i/16)%16,(i/256)%16);
  uint bits[8]={0,0,0,0,0,0,0,0};
  for(uint light=0;light<count;++light) {
    float4 s=asfloat(lamps[light*4]);
    float3 c=(s.xyz-eyeCount.xyz)*scale+8;
    float3 d=c-clamp(c,lo,lo+1);
    float radius=s.w*scale+.001;
    if(s.w<=0 || dot(d,d)>radius*radius || asfloat(lamps[light*4+1].w)<=0) continue;
    float4 cone=asfloat(lamps[light*4+2]);
    if(cone.w>0) {
      float3 offset=lo+.5-c;
      float axis=dot(offset,cone.xyz);
      float lateral=sqrt(max(0,dot(offset,offset)-axis*axis));
      if(axis<-.868 || lateral*cone.w-axis*sqrt(saturate(1-cone.w*cone.w))>.868) continue;
    }
    bits[light/32]|=1u<<(light%32);
  }
  outputGrid[4*count+2*i]=uint4(bits[0],bits[1],bits[2],bits[3]);
  outputGrid[4*count+2*i+1]=uint4(bits[4],bits[5],bits[6],bits[7]);
}
