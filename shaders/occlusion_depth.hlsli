// Surface position and direction from the camera's depth image. x right, y down,
// z forward. Included after depthIn is declared.
float Distance(int2 p) {
  const float z=depthIn.Load(int3(p,0));
  return tuning.x*tuning.y/lerp(tuning.x,tuning.y,z);
}
float3 At(int2 p) {
  p=clamp(p,int2(rect.xy),int2(rect.zw)-1);
  return float3((p+.5)*ray.xy+ray.zw,1)*Distance(p);
}
float3 Slope(int2 p,int2 step,float3 centre) {
  const float3 a=At(p+step)-centre,b=centre-At(p-step);
  if (any(p+step>=int2(rect.zw))) return b;
  if (any(p-step<int2(rect.xy))) return a;
  return abs(a.z)<abs(b.z) ? a : b;
}
float3 Normal(int2 p,float3 P) {
  const float3 N=normalize(cross(Slope(p,int2(1,0),P),Slope(p,int2(0,1),P)));
  return dot(N,P)>0 ? -N : N;
}
