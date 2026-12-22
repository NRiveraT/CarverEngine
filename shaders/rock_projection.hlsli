#ifndef ROCK_PROJECTION_HLSLI
#define ROCK_PROJECTION_HLSLI
int MajorAxis(float3 a) {
  return a.y>=a.x && a.y>=a.z ? 1 : (a.x>=a.z ? 0 : 2);
}
float2 PlaneUV(float3 p,int axis) {
  return axis==0 ? p.zy : (axis==1 ? p.xz : p.xy);
}
#endif
