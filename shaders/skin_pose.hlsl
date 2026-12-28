// Packed input matches Vertex (7 words) followed by four uint16 joints and weights.
[[vk::binding(0,0)]] ByteAddressBuffer source : register(t0,space0);
[[vk::binding(1,0)]] StructuredBuffer<float4> columns : register(t1,space0);
[[vk::binding(0,1)]] RWByteAddressBuffer streamOut : register(u0,space1);
[[vk::binding(0,2)]] cbuffer Params : register(b0,space2) {
  uint count; uint joints; float unitScale;
  uint first; // place of the body in the page
  uint bone;  // place of its bones in columns, in matrices
};
[numthreads(64,1,1)]
void CSMain(uint3 tid:SV_DispatchThreadID) {
  uint i=tid.x;
  if (i>=count) return;
  uint src=i*44,dst=(first+i)*28;
  float3 p=asfloat(source.Load3(src)), n=asfloat(source.Load3(src+12));
  uint4 skin=source.Load4(src+28);
  float3 x=0,y=0,z=0,t=0;
  float sum=0;
  [unroll] for (uint k=0;k<4;++k) {
    uint shift=(k&1)*16;
    uint j=(skin[k/2]>>shift)&65535;
    float w=float((skin[2+k/2]>>shift)&65535);
    if (w==0 || j>=joints) continue;
    j+=bone;
    sum+=w;
    x+=columns[j*4].xyz*w;
    y+=columns[j*4+1].xyz*w;
    z+=columns[j*4+2].xyz*w;
    t+=columns[j*4+3].xyz*w;
  }
  if (sum>0) {
    x/=sum;y/=sum;z/=sum;t/=sum;
    p=(x*p.x+y*p.y+z*p.z+t)*unitScale;
    float det=dot(x,cross(y,z));
    float3 q=abs(det)>1e-12 ? (cross(y,z)*n.x+cross(z,x)*n.y+cross(x,y)*n.z)/det : x*n.x+y*n.y+z*n.z;
    if (dot(q,q)>1e-18) n=normalize(q);
  }
  streamOut.Store3(dst,asuint(p));
  streamOut.Store3(dst+12,asuint(n));
  streamOut.Store(dst+24,source.Load(src+24));
}
