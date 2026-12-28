// Values per side of the sunlight under the clouds. CloudPass.inl makes room for them.
static const int CloudSunSide=128;

// The compute grid and every Lit receiver use the same clipped interval.
// Froxel zero is the identity at entry. The final slice stores the full ray.
// Near-horizontal rays must remain inside the slab when the eye is inside.
float2 CloudSpan(float height,float slope,float4 layer)
{
  if(slope==0) return float2(0.f,height>=layer.x && height<=layer.y ? layer.z : 0.f);
  float a=(layer.x-height)/slope;
  float b=(layer.y-height)/slope;
  return float2(clamp(min(a,b),0.f,layer.z),clamp(max(a,b),0.f,layer.z));
}

float CloudDepth(float nearD,float farD,float u)
{
  return nearD+(farD-nearD)*u*u;
}

float CloudIndex(float nearD,float farD,float metres)
{
  return sqrt(clamp((metres-nearD)/max(.00001f,farD-nearD),0.f,1.f));
}
