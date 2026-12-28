// How far the waves move a point of the surface, for the grid and for the line
// where the surface meets the lens. Whoever includes this has the waves in fields,
// the ground in groundMap and the shore's own water in sheetMap.
#ifndef WATER_HEIGHT
#define WATER_HEIGHT
static const float FinestGrid=.2; // metres between vertices at the camera, Water::finest

// What is left of the open water's waves where the shore has its own: mostly the
// small ones, as far as the water is deep enough for them.
float3 OpenWaves(float shore,float thickness) {
  return lerp(1,float3(.3,.6,1)*saturate(thickness/float3(.40,.25,.09)),shore);
}

float3 SurfaceShift(WaterBlock water,float2 at,float spacing) {
  float depth=100,own=0;
  float2 sheet=0;
  if(water.ground.w>0) {
    const float2 uv=GroundUV(water,at);
    const float share=GroundShare(water,uv);
    if(share>0) {
      depth=lerp(depth,-groundMap.SampleLevel(groundState,uv,log2(1.9/water.shore.x)).x,share);
      own=share*ShoreShare(water,depth);
      if(own>0) sheet=sheetMap.SampleLevel(sheetState,uv,max(0,log2(spacing/water.shore.x))).xy;
    }
  }
  const float3 gain=WaterGain(water,depth)*OpenWaves(own,sheet.y);
  float3 shift=0;
  [unroll] for(int band=0;band<3;++band) {
    const float level=max(0,log2(spacing*WaterField/water.bands[band]));
    shift+=gain[band]*fields.SampleLevel(fieldState,float3(at/water.bands[band],band),level).xzy;
  }
  shift.xz*=water.bands.w;
  shift.y+=own*sheet.x;
  return shift;
}
// The height of the grid at a place near the camera. It follows the triangles.
// A smooth height would sometimes put the eye over the water and under the grid.
float SurfaceHeight(WaterBlock water,float2 place) {
  // Waves also move water sideways. Look for the point that ended up here.
  float2 at=place;
  float height=0;
  [loop] for(int k=0;k<3;++k) {
    const float2 p=ToWater(water,at)/FinestGrid,cell=floor(p),f=p-cell;
    const bool low=f.x+f.y<1;
    const float2 corner[3]={cell+(low ? 0 : 1),cell+float2(1,0),cell+float2(0,1)};
    const float3 share=low ? float3(1-f.x-f.y,f.x,f.y) : float3(f.x+f.y-1,1-f.y,1-f.x);
    float3 shift=0;
    [loop] for(int j=0;j<3;++j)
      shift+=share[j]*SurfaceShift(water,FromWater(water,corner[j]*FinestGrid),FinestGrid);
    height=shift.y;
    at=place-shift.xz;
  }
  return water.extent.z+height;
}
#endif
