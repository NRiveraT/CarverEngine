// Surface position and direction from the camera's depth image. x right, y down,
// z forward. Included after depthIn is declared.
bool Flat() {return tuning.x<=0;}
float Depth(int2 p) {return depthIn.Load(int3(clamp(p,int2(rect.xy),int2(rect.zw)-1),0));}
float Distance(int2 p) {
  const float z=Depth(p);
  return Flat() ? tuning.y*(1-z) : tuning.x*tuning.y/lerp(tuning.x,tuning.y,z);
}
float3 At(int2 p) {
  p=clamp(p,int2(rect.xy),int2(rect.zw)-1);
  const float z=Distance(p);
  return float3(((p+.5)*ray.xy+ray.zw)*(Flat() ? 1 : z),z);
}
// How much of the surface one sample stands for, in metres.
float SampleWidth(float3 P) {
  const float pixel=ray.x*(Flat() ? 1 : P.z);
#ifdef HALF_RESOLUTION
  return 2*pixel;
#else
  return pixel;
#endif
}
// Is the next pixel along an axis on this pixel's own surface, rather than the one
// before? At an outline or a fold only one of them is. Depth is linear across a plane,
// so two pixels of the same one lead straight to this one (Yuwen Wu, "Accurate Normal
// Reconstruction from Depth Buffer").
bool GoesOn(int2 p,int2 way) {
  if (any(p+way>=int2(rect.zw))) return false;
  if (any(p-way<int2(rect.xy))) return true;
  const float z=Depth(p);
  return abs(2*Depth(p+way)-Depth(p+2*way)-z)<abs(2*Depth(p-way)-Depth(p-2*way)-z);
}
float3 Slope(int2 p,int2 way,float3 centre) {return GoesOn(p,way) ? At(p+way)-centre : centre-At(p-way);}
float3 Normal(int2 p,float3 P) {
  const float3 N=normalize(cross(Slope(p,int2(1,0),P),Slope(p,int2(0,1),P)));
  return dot(N,Flat() ? float3(0,0,1) : P)>0 ? -N : N;
}
