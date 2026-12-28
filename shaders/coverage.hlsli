#include "rock_projection.hlsli"
float2 LocalUV(float3 p,float3 n)
{
  if (matEmit.w==1 || (matEmit.w==2 && abs(n.y)<.7)) {
    float v=matEmit.w==1 ? asin(clamp(p.y/max(length(p),1e-6),-1,1))/3.14159265 : p.y;
    return float2(atan2(p.z,p.x)/6.2831853,v)+.5;
  }
  return PlaneUV(p,MajorAxis(abs(n)))+.5;
}

// Use the resident alpha plane even when detail RGB streams in or out.
float Coverage(VSOut i,int layer)
{
  // Between 0 and 1 it marks ground that plants grow on (mesh.hlsl), which is solid.
  if ((matVariation.w>=0 && matVariation.w<1) || layer<0) return saturate(matTint.a);
  int mode=int(matPbr.w);
  float3 p=i.worldPos;
  float3 weights=abs(normalize(i.normal));
  weights*=weights; weights*=weights;
  weights/=max(dot(weights,float3(1,1,1)),1e-8);
  int axis=mode==3 ? 2 : mode==4 ? 1 : mode==5 ? 0 : MajorAxis(abs(cross(ddx(p),ddy(p))));
  float c=cos(matUV.y),s=sin(matUV.y),alpha=0;
  [loop] for(int j=0;j<(mode==1 ? 3 : 1);++j) {
    float2 uv=mode==7 ? i.uv : mode==6 ? LocalUV(mul(matInverse,float4(p,1)).xyz,normalize(i.localNormal))
                                      : PlaneUV(p,mode==1 ? j : axis);
    uv=mul(float2x2(c,-s,s,c),uv)*matUV.x+matUV.zw;
    alpha+=(mode==1 ? weights[j] : 1)*colorPages.SampleLevel(colorSampler,float3(uv,layer),0).a;
  }
  return saturate(alpha*matTint.a);
}
float SurfaceOpacity(float alpha)
{
  if (matVariation.w>=1) {
    clip(alpha-(matVariation.w-1));
    return 1;
  }
  return alpha;
}
float SurfaceOpacity(VSOut i,int layer)
{
  return SurfaceOpacity(Coverage(i,layer));
}
