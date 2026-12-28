#include "cloud_interval.hlsli"

// The same integrated ray ends at the sky or at the actual surface.
// Sampling in depth keeps the mountain silhouette at native resolution.
float3 ThroughClouds(float3 color,float3 dir,float metres,float2 pixel)
{
  [branch] if(cloudLayer.z<=0.) return color;
  float2 span=CloudSpan(frame.cameraPos.y,dir.y,cloudLayer);
  float end=min(span.y,metres);
  [branch] if(end<=span.x) return color;
  float slice=CloudIndex(span.x,span.y,end);
  float2 uv=(pixel-frame.fogViewport.xy)*frame.fogViewport.zw;
  float2 xy=clamp(uv*cloudGrid.xy,.5,cloudGrid.xy-.5)*cloudGrid.zw;
  float4 value=cloudField.SampleLevel(cloudSampler,float3(xy,(slice*(CloudSlices-1)+.5)/AirLayers),0);
  if((frame.fogVolume.x>0. || frame.ground.w>0.) && value.a<.9999) {
    // Approximate the visible mean depth from three intervals, using
    // each drop in transmission as its weight. A mountain inside the
    // layer clips all three intervals, including the one nearest the eye.
    float opacity=1.-value.a;
    float depth=0.;
    float previous=1.;
    [unroll] for(int j=1;j<=3;++j) {
      float u=float(j)/3.;
      float k=CloudIndex(span.x,span.y,lerp(span.x,end,u));
      float T=j==3 ? value.a : cloudField.SampleLevel(cloudSampler,float3(xy,(k*(CloudSlices-1)+.5)/AirLayers),0).a;
      depth+=(previous-T)*(u-1./6.);
      previous=T;
    }
    float distanceM=lerp(span.x,end,saturate(depth/opacity));
    value.rgb=Fogged(value.rgb/opacity,dir,distanceM,pixel)*opacity;
  }
  return value.rgb+value.a*color;
}
