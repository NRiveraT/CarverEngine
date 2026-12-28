// Light along a ray through the air. Whoever includes this defines
//   float3 AirThroughAt(float2 texel)  what is left of light from space (table 1)
//   float3 AirManyAt(float2 texel)     light scattered twice and more (table 2)
// Keep to what HLSL and GLM share: Atmosphere.cpp includes it as well.
struct AirRay {
  float3 light;    // for a sun of strength one above the atmosphere
  float3 through;  // of the light behind
};

// The sun as seen from a point: what the air leaves of it, nothing once the Earth hides it. "soft" is the
// width of that edge.
inline float3 AirSunAt(float h,float muSun,float soft,AirShape a)
{
  const float edge=AirHorizon(h,a.land.w);
  const float up=clamp(.5f+.5f*(muSun-edge)/soft,0.f,1.f);
  if(up<=0.f) return float3(0.f,0.f,0.f);
  return AirThroughAt(AirThroughPlace(h,max(muSun,edge),a.land.w))*(up*up*(3.f-2.f*up));
}

// The ray with another stretch of "length" km at its end. "sees" tells how much of the sun reaches that
// stretch past mountains.
inline AirRay AirStep(AirRay ray,float h,float muSun,float thinPhase,float hazePhase,float stretch,float sees,AirShape a)
{
  const AirPoint p=AirAt(h,a);
  const float3 sun=AirSunAt(h,muSun,.02f,a)*sees;
  const float3 source=sun*(p.thin*thinPhase+p.haze*hazePhase)+AirManyAt(AirManyPlace(h,muSun,a.land.w))*(p.thin+p.haze);
  const float3 kept=exp(-p.lost*stretch);
  // The source is constant along the stretch, so its part can be written down exactly.
  ray.light+=ray.through*source*(float3(1.f,1.f,1.f)-kept)/max(p.lost,float3(1e-7f,1e-7f,1e-7f));
  ray.through*=kept;
  return ray;
}

// The land beyond the level: a sphere of one colour under sun and sky. Of the light that was scattered
// once on its way down, half arrives.
inline float3 AirLand(float muSun,AirShape a)
{
  const float h=a.land.w+.001f;
  const float3 left=AirSunAt(h,muSun,.01f,a);
  const float3 sky=AirManyAt(AirManyPlace(h,muSun,a.land.w))*AirPi+.5f*(float3(1.f,1.f,1.f)-left)*max(muSun,0.f);
  return float3(a.land.x,a.land.y,a.land.z)*(left*max(muSun,0.f)+sky)/AirPi;
}

// From height h along the ray (cosine mu to the zenith) to the end of the air or to the land. nu is the
// cosine between ray and sun.
inline AirRay AirToEdge(float h,float mu,float muSun,float nu,int steps,AirShape a)
{
  AirRay ray;
  ray.light=float3(0.f,0.f,0.f);
  ray.through=float3(1.f,1.f,1.f);
  const float down=AirWayDown(h,mu,a.land.w);
  const float end=down>=0.f ? down : AirWayUp(h,mu,AirHeight);
  const float thinPhase=AirThinPhase(nu),hazePhase=AirHazePhase(nu);
  float from=0.f;
  for(int i=0;i<steps;++i) {
    const float u=float(i+1)/float(steps),to=end*u*u;
    const float t=from+.45f*(to-from);
    const float high=AirHeightAt(h,mu,t);
    const float cosine=((AirEarth+h)*muSun+t*nu)/(AirEarth+high);
    ray=AirStep(ray,high,clamp(cosine,-1.f,1.f),thinPhase,hazePhase,to-from,1.f,a);
    from=to;
  }
  if(down>=0.f) {
    const float cosine=((AirEarth+h)*muSun+down*nu)/(AirEarth+a.land.w);
    ray.light+=ray.through*AirLand(clamp(cosine,-1.f,1.f),a);
    ray.through=float3(0.f,0.f,0.f);
  }
  return ray;
}
