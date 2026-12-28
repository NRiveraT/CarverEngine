// How much of the sun the clouds let through to a point below them. Whoever includes this declares
// "cloudSun", which CloudPass.inl fills. The GPU does not filter a buffer, so the four values around
// the point are mixed here.
float CloudSunlight(float3 world,float3 sun,float4 layer,float4 footprint)
{
  [branch] if(layer.w<=0. || world.y>=layer.y) return 1.;
  float2 base=world.xz+sun.xz*((layer.x-world.y)/max(.08,sun.y));
  float2 uv=(base-footprint.xy)*footprint.w;
  float2 edge=min(uv,1.-uv);
  float weight=smoothstep(0.,.15,min(edge.x,edge.y));
  if(weight<=0.) return 1.;
  float2 at=clamp(uv*CloudSunSide-.5,0.,CloudSunSide-1.);
  int2 a=int2(at),b=min(a+1,CloudSunSide-1);
  float2 f=at-a;
  float through=lerp(lerp(cloudSun[a.y*CloudSunSide+a.x],cloudSun[a.y*CloudSunSide+b.x],f.x),
                     lerp(cloudSun[b.y*CloudSunSide+a.x],cloudSun[b.y*CloudSunSide+b.x],f.x),f.y);
  float below=1.-smoothstep(layer.x,layer.y,world.y);
  return lerp(1.,through,layer.w*weight*below);
}
