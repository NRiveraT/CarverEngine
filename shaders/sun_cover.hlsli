
// The table is just a conservative inside/outside test. Never interpolate
// visibility or estimate a penumbra from it. Off-grid points stay on PCSS.
#ifdef __cplusplus
bool Contained(const SunCover& cover,float3 p,float3 sun,float radius)
#else
bool Contained(float3 p,float3 sun,float radius)
#endif
{
#ifdef __cplusplus
  auto grid=cover.grid;
#else
  float4 grid=frame.coverGrid;
#endif
  if (grid.w<1 || sun.y<=0.f) return false;
  float x=(p.x-grid.x)*grid.z;
  float z=(p.z-grid.y)*grid.z;
  if (x<0 || z<0 || x>=32 || z>=32) return false;
  int cell=int(z)*32+int(x);
#ifdef __cplusplus
  float floorY=cover.ground[cell/4][cell%4];
#else
  float floorY=coverGround[cell/4][cell%4];
#endif
  if (p.y>=floorY) return false;
  for (int j=0;j<int(grid.w) && j<16;++j) {
#ifdef __cplusplus
    float3 lo(cover.openings[j*2]),hi(cover.openings[j*2+1]);
#else
    float3 lo=frame.coverOpenings[j*2].xyz,hi=frame.coverOpenings[j*2+1].xyz;
#endif
    if (SunMayEnter(p,sun,lo,hi,radius)) return false;
  }
  return true;
}
