// Hillaire, Physically Based Sky, Atmosphere and Cloud Rendering in
// Frostbite (2016), Listing 2 and section 5.9.1.
// https://media.contentapi.ea.com/content/dam/eacom/frostbite/files/s2016_pbs_frostbite_sky_clouds.pdf#page=39
// CloudLight returns source radiance divided by extinction. The exact
// constant-source contribution over ds is therefore L*(1-exp(-sigma*ds)).
#include "common.hlsli"
#include "cloud_interval.hlsli"
#include "air.hlsli"

[[vk::binding(0,2)]] cbuffer Frame : register(b0,space2) { FrameUniforms frame; };
[[vk::binding(1,2)]] cbuffer Clouds : register(b1,space2) {
  float4 layer;     // base, top, far fade, cloud shadow strength
  float4 grid;      // active width and height, inverse physical width and height
  float4 footprint; // base plane XZ origin, extent, inverse extent
  float4 profile;   // reciprocal pattern size, coverage, extinction, samples per slice
  float4 scroll;    // wrapped XZ offsets for shape and weather
};
[[vk::combinedImageSampler]][[vk::binding(0,0)]] Texture3D<float4> noiseTile : register(t0,space0);
[[vk::combinedImageSampler]][[vk::binding(0,0)]] SamplerState noiseSampler : register(s0,space0);
[[vk::image_format("rgba16f")]][[vk::binding(0,1)]] RWTexture3D<float4> volume : register(u0,space1);
[[vk::binding(1,1)]] RWStructuredBuffer<float> sunlight : register(u1,space1);

// Broad coverage and cell edges use different frequencies and axes so
// the small repeating source does not stamp a visible grid on the sky.
float CloudDensity(float3 p)
{
  float h=(p.y-layer.x)/(layer.y-layer.x);
  if(h<=0. || h>=1.) return 0.;
  float2 q=p.xz*profile.x;
  float2 weather=float2(.28*q.x-.17*q.y,.17*q.x+.28*q.y);
  float4 shape=noiseTile.SampleLevel(noiseSampler,float3(q+scroll.xy,.13+.60*h),0);
  float4 air=noiseTile.SampleLevel(noiseSampler,float3(weather+scroll.zw,.39+.06*h),0);
  // Flatter bottoms and rounded tops. Airflow breaks apart the top rim.
  float lobes=.57*shape.x+.26*shape.y+.17*shape.z;
  float field=lerp(lobes,air.x,.33);
  float threshold=.80-.66*profile.y+.20*h*h*h+.06*(shape.a-.5);
  float body=smoothstep(threshold-.075,threshold+.13,field);
  return body*smoothstep(0.,.13,h)*(1.-smoothstep(.80,1.,h))*saturate(5.*profile.y);
}

// Integrate a world-anchored sunlight field separately from the view.
// It affects the direct sun only. Geometry above the layer stays clear.
void ProjectSun(uint2 id)
{
  if(any(id>=uint(CloudSunSide))) return;
  float depth=0;
  if(layer.w>0.) {
    float2 xz=footprint.xy+(float2(id)+.5)/CloudSunSide*footprint.z;
    float3 p=float3(xz.x,layer.x,xz.y);
    float stride=(layer.y-layer.x)/(8.*max(.08,frame.sunDir.y));
    [loop] for (int i=0;i<8;++i)
      depth+=CloudDensity(p+frame.sunDir.xyz*((i+.5)*stride));
    depth*=stride*profile.z;
  }
  sunlight[id.y*CloudSunSide+id.x]=exp(-depth);
}

// Integrate extinction towards the light using progressively larger
// intervals. The second, broad lobe models light diffused into the bank.
float3 CloudLight(float3 p,float h,float phase)
{
  float3 up=frame.sunDir.xyz;
  float extent=min((layer.y-p.y)/max(.16,up.y),2.*(layer.y-layer.x));
  float tau=0;
  if(up.y>0.) {
    tau=.18*CloudDensity(p+up*(.09*extent))+.31*CloudDensity(p+up*(.335*extent));
    if(profile.w>=2.) tau+=.51*CloudDensity(p+up*(.745*extent));
    else tau*=1.65;
    tau*=extent*profile.z;
  }
  float3 sun=frame.sunColor.rgb*frame.sunDir.w*smoothstep(0.,.12,up.y);
  float3 diffuse=lerp(frame.skyHorizon.rgb,frame.skyTop.rgb,.42)*frame.params.y;
  // Under the atmosphere these are the light from above and from below. The horizon alone would be the glow of dusk.
  if(frame.ground.w>0.) diffuse=lerp(frame.ground.rgb,frame.skyTop.rgb,.6);
  float3 ambient=diffuse*(.42+.76*h);
  float scatter=.62*phase*exp(-tau)+.28*exp(-.23*tau);
  return ambient+sun*scatter;
}

[numthreads(8,8,1)]
void CSMain(uint3 id:SV_DispatchThreadID)
{
  ProjectSun(id.xy);
  if(any(id.xy>=uint2(grid.xy))) return;
  const uint d=CloudSlices; // the layers behind them belong to the air
  float2 uv=(float2(id.xy)+.5)/grid.xy;
  float4 world=mul(frame.invViewProj,float4(uv*float2(2.,-2.)+float2(-1.,1.),.5,1.));
  float3 eye=frame.cameraPos.xyz;
  float3 direction=normalize(world.xyz/world.w-eye);
  float2 span=CloudSpan(eye.y,direction.y,layer);
  float mu=dot(direction,frame.sunDir.xyz);
  // Two Henyey-Greenstein lobes and an isotropic component. FogPhase
  // uses unit mean to match the renderer's existing sunlight units.
  float phase=.23*FogPhase(mu,.63)+.63*FogPhase(mu,-.22)+.14;
  float3 sum=0.;
  float through=1.;
  float begin=span.x;
  uint taps=uint(profile.w);
  volume[uint3(id.xy,0)]=float4(0.,0.,0.,1.);
  [loop] for(uint k=1;k<d;++k) {
    float end=CloudDepth(span.x,span.y,float(k)/float(d-1));
    if (through>.004 && end>begin) {
      float lengthM=(end-begin)/taps;
      [loop] for(uint tap=0;tap<taps;++tap) {
        float t=begin+(tap+.5)*lengthM;
        float3 p=eye+direction*t;
        float density=CloudDensity(p)*(1.-smoothstep(.72*layer.z,layer.z,t));
        [branch] if(density>.0001) {
          float height=saturate((p.y-layer.x)/(layer.y-layer.x));
          float3 radiance=CloudLight(p,height,phase);
          // Analytic haze between eye and each cloud sample. When the
          // separate volumetric fog volume is active, compose it at readout.
          if(frame.fogVolume.x<=0. && frame.ground.w<=0.)
            radiance=ApplyFog(radiance,t,eye.y,p.y,frame.fog,frame.fogHeight);
          float absorbed=1.-exp(-density*lengthM*profile.z);
          sum+=through*absorbed*radiance;
          through*=1.-absorbed;
        }
      }
    }
    volume[uint3(id.xy,k)]=float4(clamp(sum,0.,60000.),through);
    begin=end;
  }
}
