// Shared by the CPU regression tests and the fragment shaders.
// Integral of density along the ray beyond the clear distance. Evaluate
// from the denser end to avoid exp(large) * exp(-large) for downhill rays.
float FogThrough(float distanceM, float eyeY, float endY, float density,
                 float baseY, float falloff, float startM)
{
  if (density<=0.f || distanceM<=startM) return 1.f;
  float lengthM=distanceM-startM;
  float dy=(endY-eyeY)*(lengthM/distanceM);
  float lowY=endY-max(0.f,dy);
  float span=abs(dy)*falloff;
  float average=span<.001f ? 1.f-.5f*span : (1.f-exp(-span))/max(span,.00001f);
  float opticalDepth=density*lengthM*average*exp(clamp((baseY-lowY)*falloff,-60.f,60.f));
  return exp(-min(80.f,opticalDepth));
}

// Sun and atlas use ordinary zero-to-one depth, unlike the camera.
float FogVisibility(float receiver,float stored,float bias)
{
  return receiver<=stored+bias ? 1.f : 0.f;
}

// One metre near scale. Lighting occupies cell centres while the
// integrated field stores the result at the far edge of each cell.
// Mean of exp(-h) over a segment clipped above the local floor.
// Heights are expressed in multiples of mist falloff.
float MistAverage(float a,float b) {
  float span=abs(a-b);
  float factor=span<.001f ? 1.f-.5f*span : (1.f-exp(-span))/max(span,.00001f);
  return exp(-min(a,b))*factor;
}

float FogSlice(float index,float reach) { return exp(log(1.f+reach)*(index/64.f))-1.f; }
float FogIndex(float distanceM,float reach) {
  return 64.f*log(1.f+clamp(distanceM,0.f,reach))/log(1.f+reach);
}
float FogSliceCoordinate(float distanceM,float reach) {
  return (FogIndex(distanceM,reach)-.5f)/64.f;
}
// Reverse Z uses the greatest depth in the 2x2 footprint.
bool FogSameSurface(float previous,float distanceM) {
  return abs(previous-distanceM)<=.05f*max(distanceM,.001f);
}
// Estimate the lit fraction of a short segment from the midpoint of
// the remaining transition bracket. Distances here are linear in metres.
float FogEdgeCoverage(float a,float b,float low,float high) {
  float t=clamp(.5f*(low+high),0.f,1.f);
  return a*t+b*(1.f-t);
}
// Only split long sun intervals. The extra samples never evaluate lamps.
// Coprime stride covers all 64 bins once, with distant consecutive samples.
float ShaftPhase(int frameIndex) {
  return (float((39*frameIndex)&63)+.5f)/64.f;
}
// Continue the distance ramp until it reaches the requested sample count.
// Ending it at a fixed distance makes high settings jump by dozens of steps.
int FogRaySteps(int requested,int cap,float metres,bool adaptive,bool bright,bool zones) {
  int steps=clamp(requested,4,64);
  if (adaptive && bright) steps*=2;
  else if (adaptive && !zones)
    steps=min(steps,4+int(clamp(metres,0.f,80.f)*.75f));
  return min(steps,clamp(cap,4,64));
}
int ShaftSamples(float metres,int remaining) {
  return 2+min(remaining,metres>3.f ? 2 : metres>1.f ? 1 : 0);
}
float ShaftAnchor(float moment,float energy,float endpoint) {
  return energy>1e-6f ? clamp(moment/energy,0.f,endpoint) : 0.f;
}
bool ShaftVisible(float priorEnd,float anchor) {
  return priorEnd+.02f>=anchor;
}
float FogSpatialWeight(float centre,float sampleValue,float radius2) {
  float delta=abs(centre-sampleValue);
  return 1.f/((1.f+radius2)*(1.f+delta*delta*4.f));
}
float MarchDistance(float startM,float endM,float u) {
  return startM+(endM-startM)*u*u;
}
float FogPhase(float cosine,float g) {
  float d=1.f+g*g-2.f*g*clamp(cosine,-1.f,1.f);
  return (1.f-g*g)/(d*sqrt(d));
}

// One opening bounds test in world space. Include the projected radius
// of the solar disc so that grazes stay with the PCSS filter.
bool SunMayEnter(float3 p,float3 dir,float3 lo,float3 hi,float angularRadius)
{
  float pad=angularRadius*(length((hi+lo)*.5f-p)+length(hi-lo)*.5f)+.001f;
  float3 safeDir=float3(abs(dir.x)<1e-7f ? 1e-7f : dir.x,
                        abs(dir.y)<1e-7f ? 1e-7f : dir.y,
                        abs(dir.z)<1e-7f ? 1e-7f : dir.z);
  float3 a=(lo-pad-p)/safeDir;
  float3 b=(hi+pad-p)/safeDir;
  float3 nearT=min(a,b), farT=max(a,b);
  return max(0.f,max(nearT.x,max(nearT.y,nearT.z)))<=min(farT.x,min(farT.y,farT.z));
}
