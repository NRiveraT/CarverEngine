// The light that water between an eye and a thing takes away and adds. For the
// surface, the view from under water, and glass in water. The latter defines
// WATER_EVEN: it has no image of the gathered light, so its light is even.
#ifndef WATER_MURK
#define WATER_MURK
#ifndef WATER_EVEN
// How much the waves gather the light that reaches this depth, on average 1.
// The layers show 0.35, 1, 2.8 and 8 metres of water.
float Gathered(float2 at,float depth,float footprint) {
  if(water.options.y<=0) return 1;
  const float size=water.bands.z,lod=log2(max(footprint*512/size,1));
  const float t=clamp(log2(max(depth,.01)/.35)/1.5,0,3);
  const int i=min(int(t),2);
  const float2 uv=at/size;
  const float a=caustics.SampleLevel(causticState,float3(uv,i),lod).r,b=caustics.SampleLevel(causticState,float3(uv,i+1),lod).r;
  return lerp(1,lerp(a,b,t-i),saturate(depth/.35)*water.gains.z);
}
#endif
// Skylight on level ground: four parts from above, one from the horizon.
float3 SkyOnGround() {return (.8*frame.skyTop.rgb+.2*frame.skyHorizon.rgb)*frame.params.y;}

// Water between an eye below the surface and what it looks at.
struct Murk {
  float3 left,added; // share of the light that arrives, light that the water adds
};
Murk Through(float3 eye,float3 ray,float metres,float jitter,int steps) {
  Murk m;
  const float3 deep=water.deep.rgb,loss=.5*water.taken.rgb,own=3.2*deep*loss;
  const float over=max(water.extent.z-eye.y,0),mu=max(water.inward.y,.3);
  m.left=exp(-loss*metres);
  const float sky=max(SkyLight(eye).sky,frame.skyParams.x);
  // Light fades on its way down as well, so it is brighter where the view rises.
  const float3 fade=max(loss-1.2*loss*ray.y,.02*loss);
  m.added=own*SkyOnGround()*sky*exp(-1.2*loss*over)*(1-exp(-fade*metres))/fade;
  if(frame.sunDir.w>0 && frame.sunDir.y>0) {
    // Beams: sunlight that the waves gathered, seen from the side.
    const float3 power=frame.sunColor.rgb*frame.sunDir.w*CloudSunlight(eye);
    const float cosine=dot(ray,normalize(water.inward.xyz));
    const float ahead=.35+1.9*pow(saturate(.5+.5*cosine),6);
    const float far=min(metres,3.2/max(min(loss.r,min(loss.g,loss.b)),.01));
    float3 beams=0;
    if(steps==0) { // even light
      const float3 rate=max(loss*(1-ray.y/mu),.02*loss);
      beams=exp(-loss*over/mu)*(1-exp(-rate*metres))/rate;
    }
#ifndef WATER_EVEN
    [loop] for(int k=0;k<steps;++k) {
      const float s=(k+jitter)/steps,d=far*s*s,width=far*2*s/steps;
      const float3 p=eye+ray*d;
      const float drop=max(water.extent.z-p.y,0);
      const float open=frame.shadow.x<.5 ? 1 : SunShadow(FrameSun(),SunSurface(p,frame.sunDir.xyz,frame.sunDir.xyz),float2(jitter,.37),2).lit;
      const float beam=Gathered(p.xz+water.inward.xz/mu*drop,drop,.02+.004*d);
      beams+=width*open*lerp(1,beam,.75)*exp(-loss*(d+drop/mu));
    }
#endif
    m.added+=own*power*ahead*saturate(frame.sunDir.y)*beams;
  }
  return m;
}
#endif
