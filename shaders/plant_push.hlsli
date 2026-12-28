// The picture of what presses plants down: a window of small cells that travels with the camera.
// A place keeps its cell while the window moves over it. 16 bytes a cell.
#ifndef PLANT_PUSH
#define PLANT_PUSH
static const uint PushSide=256u; // cells a side, a power of two
uint PushSlot(int2 cell)
{
  const uint2 at=uint2(cell)&(PushSide-1u);
  return at.y*PushSide+at.x;
}
struct PushCell {
  float2 bend;   // radians along X and Z
  float2 speed;  // of the bend, radians per second
  float2 tired;  // where it comes to rest for now, fades within seconds
  float height;  // of whatever pushed here
};
PushCell ReadPush(uint4 v)
{
  PushCell c;
  c.bend=float2(f16tof32(v.x),f16tof32(v.x>>16));
  c.speed=float2(f16tof32(v.y),f16tof32(v.y>>16));
  c.tired=float2(f16tof32(v.z),f16tof32(v.z>>16));
  c.height=asfloat(v.w);
  return c;
}
uint4 WritePush(PushCell c)
{
  return uint4(f32tof16(c.bend.x)|(f32tof16(c.bend.y)<<16),f32tof16(c.speed.x)|(f32tof16(c.speed.y)<<16),
               f32tof16(c.tired.x)|(f32tof16(c.tired.y)<<16),asuint(c.height));
}
#endif
