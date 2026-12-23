// Ambient occlusion by a visibility bitmask (Therrien, Levesque and Gilet 2023)
// over GTAO's slices. A sample is a surface of some thickness, so light passes
// behind a rail or a chair leg, where two horizons would block it.
#include "occlusion.hlsli"
[[vk::combinedImageSampler]][[vk::binding(0,2)]] Texture2D<float> depthIn : register(t0,space2);
[[vk::combinedImageSampler]][[vk::binding(0,2)]] SamplerState depthState : register(s0,space2);

static const int Slices=2,Steps=4;
static const uint Sectors=32;

// Reverse Z: near is one.
float3 ViewPosition(int2 p,out bool sky) {
  p=clamp(p,int2(rect.xy),int2(rect.zw)-1);
  const float z=depthIn.Load(int3(p,0));
  sky=z<=0;
  return float3((p+.5)*ray.xy+ray.zw,1)*(tuning.x*tuning.y/lerp(tuning.x,tuning.y,z));
}
float3 Slope(int2 p,int2 step,float3 centre) {
  bool sky;
  const float3 a=ViewPosition(p+step,sky)-centre,b=centre-ViewPosition(p-step,sky);
  // Past the view's border there is only the centre pixel again.
  if (any(p+step>=int2(rect.zw))) return b;
  if (any(p-step<int2(rect.xy))) return a;
  return abs(a.z)<abs(b.z) ? a : b;
}

// Every 4x4 block holds sixteen evenly spaced rotations and starts. The blur
// covers exactly one block, so the pattern cancels.
uint Ordered(uint2 p) {
  p&=3;
  const uint x=p.x^p.y;
  return ((x&1)<<3)|((p.y&1)<<2)|((x&2))|((p.y&2)>>1);
}

float2 PSMain(float4 pos:SV_Position):SV_Target0 {
  const int2 texel=int2(pos.xy);
  const int2 p=clamp(texel*int(options.x),int2(rect.xy),int2(rect.zw)-1);
  bool sky;
  const float3 P=ViewPosition(p,sky);
  if (sky) return float2(1,Sky);
  const float radius=tuning.z;
  // The same size on the same object from any distance, with an upper bound
  // that keeps close surfaces from reading all over the depth image.
  const float reach=min(radius*options.z/P.z,.15*(rect.w-rect.y));
  if (reach<2) return float2(1,P.z);
  const float3 V=normalize(-P);
  float3 N=normalize(cross(Slope(p,int2(1,0),P),Slope(p,int2(0,1),P)));
  if (dot(N,V)<0) N=-N;

  const float turn=frac((Ordered(texel)+.5)/16+options.w*.61803399);
  const float start=frac((Ordered(texel.yx+uint2(1,2))+.5)/16+options.w*.75487767);
  float visible=0,total=0;
  [unroll] for (int slice=0;slice<Slices;++slice) {
    float2 dir;
    sincos((slice+turn)*3.14159265/Slices,dir.y,dir.x);
    // The slice's plane holds the eye, the point and the screen direction.
    const float3 T=normalize(float3(dir,0)-V*dot(float3(dir,0),V));
    const float2 inPlane=float2(dot(N,T),dot(N,V));
    const float weight=length(inPlane);
    if (weight<1e-3) continue;
    const float2 up=inPlane/weight,across=float2(up.y,-up.x);
    uint covered=0;
    [unroll] for (int side=-1;side<=1;side+=2) {
      [loop] for (int i=0;i<Steps;++i) {
        float t=(i+start)/Steps;
        t=max(t*t*reach,i+1); // denser near the point, where contact is
        const int2 q=p+int2(round(dir*(side*t)));
        if (any(q<int2(rect.xy)) || any(q>=int2(rect.zw))) break;
        const float3 S=ViewPosition(q,sky);
        const float3 front=S-P;
        const float d=length(front);
        // A sample in the surface's own plane is that surface.
        if (sky || d>=radius || dot(front,N)<.08*d) continue;
        // Samples grow thin toward the radius, so none appears suddenly.
        const float3 back=front+normalize(S)*options.y*(1-d*d/(radius*radius));
        float2 a=normalize(float2(dot(front,T),dot(front,V)));
        float2 b=normalize(float2(dot(back,T),dot(back,V)));
        // Sectors are uniform in the sine of the angle from the normal. That
        // is the cosine weighting, so every sector counts the same.
        float2 s=float2(dot(a,across),dot(b,across));
        if (dot(a,up)<0) s.x=sign(s.x);
        if (dot(b,up)<0) s.y=sign(s.y);
        const uint2 bin=uint2(round(saturate(float2(min(s.x,s.y),max(s.x,s.y))*.5+.5)*Sectors));
        const uint count=bin.y-bin.x;
        if (count) covered|=count>=Sectors ? 0xffffffffu : ((1u<<count)-1)<<bin.x;
      }
    }
    visible+=weight*(1-countbits(covered)/float(Sectors));
    total+=weight;
  }
  return float2(total>0 ? pow(saturate(visible/total),tuning.w) : 1,P.z);
}
