// Related technique: Schneider, "Nubis" (SIGGRAPH 2017).
// https://www.guerrilla-games.com/read/nubis-authoring-real-time-volumetric-cloudscapes-with-the-decima-engine
// This implementation uses periodic value fBm and two Worley F1 bands.
// One tile of seamless noise, built once. XY repeat in world XZ, the
// vertical coordinate uses the interior of the tile. Keep the channels
// independent so the view and sunlight passes can share the same density.
[[vk::image_format("rgba8")]][[vk::binding(0,1)]]
RWTexture3D<unorm float4> tile : register(u0,space1);

float3 RandomPoint(int3 cell,int period)
{
  uint3 p=uint3((cell+period)%period);
  uint v=p.x*1973u+p.y*9277u+p.z*26699u+731u;
  v^=v>>16;
  v*=0x7feb352du;
  v^=v>>15;
  v*=0x846ca68bu;
  v^=v>>16;
  return (float3(uint3(v,v>>10,v>>20)&1023u)+.5)/1024.;
}

float Value(float3 uv,int period)
{
  float3 p=uv*period;
  int3 cell=int3(floor(p));
  float3 f=frac(p);
  f=f*f*(3.-2.*f);
  float result=0;
  [unroll] for (int i=0;i<8;++i) {
    int3 c=int3(i&1,(i>>1)&1,i>>2);
    float3 w=lerp(1.-f,f,float3(c));
    result+=w.x*w.y*w.z*RandomPoint(cell+c,period).x;
  }
  return result;
}

float Billow(float3 uv,int period)
{
  float3 p=uv*period;
  int3 cell=int3(floor(p));
  float3 f=frac(p);
  float nearest=1.;
  [loop] for (int i=0;i<27;++i) {
    int3 c=int3(i%3,(i/3)%3,i/9)-1;
    float3 v=float3(c)+RandomPoint(cell+c,period)-f;
    nearest=min(nearest,dot(v,v));
  }
  return 1.-sqrt(nearest);
}

[numthreads(8,8,1)]
void CSMain(uint3 id:SV_DispatchThreadID)
{
  uint w,h,d;
  tile.GetDimensions(w,h,d);
  if(any(id>=uint3(w,h,d))) return;
  float3 uv=(float3(id)+.5)/float3(w,h,d);
  float broad=.64*Value(uv,4)+.25*Value(uv,8)+.11*Value(uv,16);
  tile[id]=saturate(float4(broad,Billow(uv,4),Billow(uv,9),Value(uv,15)));
}
