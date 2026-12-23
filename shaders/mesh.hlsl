#ifdef CARVER_OPAQUE
#define CARVER_LAMP_MASK 1
#endif
#include "terrain_vertex.hlsli"
#include "rock_shell.hlsli"
// Forward-lit opaque meshes with a triplanar debug look: flat albedo, 1 m grid
// lines and darker 10 m markers on every surface, sun + point/spot lights,
// hemisphere ambient, exponential fog.
#include "common.hlsli"

struct MeshInstance {
  float4x4 model;
  float4x4 normalMatrix;
  uint4 identity;
};
[[vk::binding(0, 1)]] cbuffer Object : register(b0, space1) {
  float4x4 viewProj;
  MeshInstance objects[16];
};

[[vk::binding(0, 3)]] cbuffer Frame : register(b0, space3) { FrameUniforms frame; };
struct TerrainCoat {
  float4 tint,pbr,emit,uv,floorTint,damp,variation;
  int4 layers;
};
[[vk::binding(1, 3)]] cbuffer Material : register(b1, space3) {
  float4 albedo;
  float4 materialFlags;  // x: 1 = draw the grid on this surface; y: 1 = unlit, z: solid rock behind the surface, w: static receiver
  uint4 surfaceOwner; // z bits: 1 = cover, 2 = CSG geometric receiver, 4 = cliff layer, 8 = assigned materials, 16 = relief, 32 = wire, 64 = shell, 128 = base shadow fallback
  float4 matTint, matPbr, matEmit, matUV, matFloor, matDamp, matVariation;
  int4 matLayers;
  float4x4 matInverse;
  float4 snowLimits; // elevation low/high, up cosine low/high. Equal elevations disable the extension.
  float4 snowTint, snowPbr, snowEmit, snowUV, snowFloor, snowDamp, snowVariation;
  int4 snowLayers;
  float4 cliffLimits;
  float4 cliffTint, cliffPbr, cliffEmit, cliffUV, cliffFloor, cliffDamp, cliffVariation;
  int4 cliffLayers;
  float4 terrainControl;
  TerrainCoat coat0,coat1;
};

// Mirrors cave::GpuLight.
#include "local_light.hlsli"
// Fragment set 2: sampled textures first, then storage buffers (SDL GPU's SPIR-V layout).
[[vk::combinedImageSampler]][[vk::binding(0, 2)]] Texture2D<float> shadowMap : register(t0, space2);
[[vk::combinedImageSampler]][[vk::binding(0, 2)]] SamplerState shadowSampler : register(s0, space2);
[[vk::combinedImageSampler]][[vk::binding(1, 2)]] Texture3D<float4> skyVolume : register(t1, space2);
[[vk::combinedImageSampler]][[vk::binding(1, 2)]] SamplerState skySampler : register(s1, space2);
[[vk::combinedImageSampler]][[vk::binding(2, 2)]] Texture2D<float> localAtlas : register(t2, space2);
[[vk::combinedImageSampler]][[vk::binding(2, 2)]] SamplerState localSampler : register(s2, space2);
[[vk::combinedImageSampler]][[vk::binding(3, 2)]] Texture3D<float4> surfaceVolume : register(t3, space2);
[[vk::combinedImageSampler]][[vk::binding(3, 2)]] SamplerState surfaceSampler : register(s3, space2);
[[vk::combinedImageSampler]][[vk::binding(4, 2)]] Texture2DArray<float4> pages : register(t4, space2);
[[vk::combinedImageSampler]][[vk::binding(4, 2)]] SamplerState pageSampler : register(s4, space2);
[[vk::combinedImageSampler]][[vk::binding(5,2)]] Texture3D<float4> fogField : register(t5,space2);
[[vk::combinedImageSampler]][[vk::binding(5,2)]] SamplerState fogSampler : register(s5,space2);
#include "fog_read.hlsli"
// Streamed maps, addressed by layer-256. The table holds each one as a texture
// of its own size. Without it they share two arrays (StreamDetail.inl).
#ifdef CARVER_TABLE
[[vk::binding(0,4)]] Texture2D<float4> textureTable[] : register(t0,space4);
[[vk::binding(6,2)]] SamplerState detailSampler : register(s6,space2);
float4 DetailGrad(float2 uv,int map,float2 dx,float2 dy) {
  return textureTable[NonUniformResourceIndex(map)].SampleGrad(detailSampler,uv,dx,dy);
}
float4 DetailLevel(float2 uv,int map,float lod) {
  return textureTable[NonUniformResourceIndex(map)].SampleLevel(detailSampler,uv,lod);
}
float DetailSide(int map) {
  uint width,height;
  textureTable[NonUniformResourceIndex(map)].GetDimensions(width,height);
  return max(width,height);
}
#else
[[vk::combinedImageSampler]][[vk::binding(6,2)]] Texture2DArray<float4> detailPages : register(t6,space2);
[[vk::combinedImageSampler]][[vk::binding(6,2)]] SamplerState detailSampler : register(s6,space2);
float4 DetailGrad(float2 uv,int map,float2 dx,float2 dy) {return detailPages.SampleGrad(detailSampler,float3(uv,map),dx,dy);}
float4 DetailLevel(float2 uv,int map,float lod) {return detailPages.SampleLevel(detailSampler,float3(uv,map),lod);}
float DetailSide(int map) {
  uint width,height,layers;
  detailPages.GetDimensions(width,height,layers);
  return max(width,height);
}
#endif
[[vk::combinedImageSampler]][[vk::binding(8,2)]] Texture2D<float4> transmission : register(t8,space2);
[[vk::combinedImageSampler]][[vk::binding(8,2)]] SamplerState transmitSampler : register(s8,space2);
[[vk::combinedImageSampler]][[vk::binding(10,2)]] Texture3D<float4> cloudField : register(t10,space2);
[[vk::combinedImageSampler]][[vk::binding(10,2)]] SamplerState cloudSampler : register(s10,space2);
[[vk::combinedImageSampler]][[vk::binding(11,2)]] Texture2D<float4> cloudSun : register(t11,space2);
[[vk::combinedImageSampler]][[vk::binding(11,2)]] SamplerState cloudSunSampler : register(s11,space2);
[[vk::combinedImageSampler]][[vk::binding(12,2)]] Texture2DArray<float4> detailColor : register(t12,space2);
[[vk::combinedImageSampler]][[vk::binding(12,2)]] SamplerState detailColorSampler : register(s12,space2);
[[vk::combinedImageSampler]][[vk::binding(13,2)]] Texture2D<float2> occlusionMap : register(t13,space2);
[[vk::combinedImageSampler]][[vk::binding(13,2)]] SamplerState occlusionSampler : register(s13,space2);
[[vk::combinedImageSampler]][[vk::binding(14,2)]] Texture2D<float4> contactMap : register(t14,space2);
[[vk::combinedImageSampler]][[vk::binding(14,2)]] SamplerState contactSampler : register(s14,space2);
[[vk::combinedImageSampler]][[vk::binding(15,2)]] Texture2DArray<float4> lampMap : register(t15,space2);
[[vk::combinedImageSampler]][[vk::binding(15,2)]] SamplerState lampSampler : register(s15,space2);
[[vk::binding(16, 2)]] StructuredBuffer<uint4> lightData : register(t16, space2);
GpuLight ReadLamp(uint i, out bool heightFieldShadows) {
  GpuLight l;
  l.positionRange=asfloat(lightData[4*i]);
  l.colorIntensity=asfloat(lightData[4*i+1]);
  l.direction=asfloat(lightData[4*i+2]);
  l.extra=asfloat(lightData[4*i+3]);
  // Decode before all PCSS and bounce paths. Both need positive precision.
  heightFieldShadows=l.extra.z<0;
  l.extra.z=abs(l.extra.z);
  return l;
}
// Mirrors LocalShadows::Face. Pixel coordinates keep PCF inside one tile.
[[vk::binding(2, 3)]] cbuffer LocalMaps : register(b2, space3) {
  float4x4 projections[52];
  float4x4 reflectionVP;
  float4 cloudLayer,cloudGrid,cloudFootprint;
  float4 distantOrigin,distantScale;
  float4 occlusionRect; // first and last texel of the view
  float4 occlusionView; // pixels per texel (0 off), near, far, contact shadows on
  float4 viewSlices;    // on, first distance, slices per doubling
  int4 contactLamps;    // light in each of the other contact channels or -1, any
  float4 contactStrength;
  int4 maskedLamps[3];  // light in each channel and layer of lampMap or -1
};

// Visibility of the pixel from occlusion_blur.hlsl.
float ScreenOcclusion(float4 pixel) {
  if (occlusionView.x<=0) return 1;
  const float d=occlusionView.y*occlusionView.z/lerp(occlusionView.y,occlusionView.z,pixel.z);
  const float2 at=floor(pixel.xy)/occlusionView.x;
  const int2 base=int2(at);
  const float2 f=at-base;
  float sum=0,total=0,nearest=.1,closest=1;
  [unroll] for (int k=0;k<4;++k) {
    const int2 o=int2(k&1,k>>1);
    const float2 tap=occlusionMap.Load(int3(clamp(base+o,int2(occlusionRect.xy),int2(occlusionRect.zw)),0));
    const float error=abs(tap.y-d)/d;
    const float2 side=lerp(1-f,f,o);
    const float w=side.x*side.y*saturate(1-10*error);
    sum+=w*tap.x;
    total+=w;
    if (error<nearest) {nearest=error; closest=tap.x;}
  }
  return total>1e-3 ? sum/total : closest;
}
// Light that bounces inside a crevice (Jimenez et al. 2016), so pale surfaces
// do not turn grey.
float3 BouncedOcclusion(float visibility,float3 albedo) {
  const float3 a=2.0404*albedo-.3324,b=-4.7951*albedo+.6417,c=2.7552*albedo+.6903;
  return max(visibility,((visibility*a+b)*visibility+c)*visibility);
}

// 8192 camera cells, followed by a packed triplet of distant bins.
// Intersect their masks before visiting any lamp. Donors and receivers
// choose independently, including when they straddle a grid boundary.
int Cluster(float3 p) {
  float3 d=p-frame.cameraPos.xyz;
  bool fine=all(abs(d)<16);
  int3 c=int3(floor(d*(fine?.5:.125)+8));
  if(all(c>=0) && all(c<16)) return (fine?0:4096)+c.x+16*c.y+256*c.z;
  float3 b=(p-distantOrigin.xyz)*distantScale.xyz;
  if(any(b<-.001) || any(b>64.001)) return -2;
  int3 bin=int3(clamp(b,0.,63.));
  return 8192+bin.x+64*bin.y+4096*bin.z;
}
// The camera's own slices for direct light, 16 x 9 x 24. A surface that does
// not project into the view uses the world grids.
static const int ViewCode=1<<20;
int ViewCluster(float3 p) {
  [branch] if(viewSlices.x<=0) return Cluster(p);
  float4 clip=mul(frame.viewProj,float4(p,1));
  if(!(clip.w>1e-3) || any(abs(clip.xy)>=clip.w)) return Cluster(p);
  uint2 tile=min(uint2((clip.xy/clip.w*.5+.5)*float2(16,9)),uint2(15,8));
  uint slice=uint(clamp(floor(log2(clip.w/viewSlices.y)*viewSlices.z),0,23));
  return ViewCode+tile.x+16*tile.y+144*slice;
}
uint MaskWord(uint cell,uint word,uint count) {
  return lightData[4*count+2*cell+word/4][word%4];
}
uint LightMask(int cell,uint word,uint count) {
  [branch] if(count<=2) return (1u<<count)-1u;
  if(cell<0) return 0;
  [branch] if(cell>=ViewCode) return MaskWord(8384+uint(cell-ViewCode),word,count);
  [branch] if(cell<8192) return MaskWord(cell,word,count);
  uint b=uint(cell-8192);
  return MaskWord(8192+(b&63u),word,count) &
         MaskWord(8256+((b>>6)&63u),word,count) &
         MaskWord(8320+(b>>12),word,count);
}
#include "cloud_read.hlsli"

float CloudSunlight(float3 world)
{
  [branch] if(cloudLayer.w<=0. || world.y>=cloudLayer.y) return 1.;
  float2 base=world.xz+frame.sunDir.xz*((cloudLayer.x-world.y)/max(.08,frame.sunDir.y));
  float2 uv=(base-cloudFootprint.xy)*cloudFootprint.w;
  float2 edge=min(uv,1.-uv);
  float weight=smoothstep(0.,.15,min(edge.x,edge.y));
  if(weight<=0.) return 1.;
  float through=cloudSun.SampleLevel(cloudSunSampler,uv,0).r;
  float below=1.-smoothstep(cloudLayer.x,cloudLayer.y,world.y);
  return lerp(1.,through,cloudLayer.w*weight*below);
}
[[vk::binding(3,3)]] cbuffer Ground : register(b3,space3) { float4 coverGround[256]; };
LocalFace ReadFace(uint i)
{
  LocalFace face;
  face.projection=projections[i];
  face.tile=frame.localTiles[i];
  return face;
}

float2 ShadowRotation(float3 p)
{
  float s=(float(ShadowCellHash(p)>>16)/65535.0-.5)*.85;
  return float2(sqrt(1-s*s),s);
}
bool CompactShadows() {return frame.localDebug.w>0;}
#ifdef CARVER_LAMP_MASK
// occlusion_lamps.hlsl filters for these draws. The filter would slow the whole
// shader down even where it does not run, so a lamp left over gets one read.
#define HARD_SHADOWS
#endif
#include "local_pcss.hlsli"
#include "sun_cover.hlsli"
[[vk::combinedImageSampler]][[vk::binding(7,2)]] Texture2D<float> nearSun : register(t7,space2);
[[vk::combinedImageSampler]][[vk::binding(7,2)]] SamplerState nearSampler : register(s7,space2);
#include "sun_depth.hlsli"

struct SunReceiver {
  int detail;
  float2 pixel;
  float2 size;
  float3 normal;  // light-space right, up, toward sun
  float depth;
};

// Positive gap means a blocker. Both passes evaluate the same plane at
// the actual stored texel centre, including the receiver's subpixel offset.
float SunGap(SunReceiver r, float2 offset)
{
  float2 centre = floor(r.pixel + offset) + 0.5;
  if (any(centre < 0) || any(centre >= r.size)) return -1;
  float2 delta = (centre - r.pixel) * SunStep(r.detail);
  float dz = SunPlaneOffset(delta.x, delta.y, r.normal.x, r.normal.y, r.normal.z);
  // Avoid extrapolating a nearly edge-on plane far beyond the receiver.
  float limit = 4.0 * length(delta);
  if (dz < -limit) return -1;
  float stored = r.detail ? TileDepth(centre/r.size,r.detail) : ReadSunDepth(centre,r.size);
  return SunTapGap(r.depth,stored,frame.sunFilter.z,dz,limit,SunBias(r.detail));
}

// Compare one texel at the same receiver used by the filtered path.
float3 InspectSun(float3 worldPos, float3 n, bool rawDepth)
{
  float nl = saturate(dot(n, frame.sunDir.xyz));
  if (frame.shadow.x < 0.5) return float3(1,0,1);
  if (!rawDepth && nl <= 0) return float3(0,0.2,1);
  float3 p = worldPos + n * frame.shadow.z * (1.0 - nl);
  int detail=TileWeight(worldPos,1)>=.5 ? 1 : TileWeight(worldPos,2)>=.5 ? 2 : 0;
  if(detail) p=worldPos+n*(detail==2 ? frame.middleParams.y : frame.nearParams.z)*(1-nl);
  float3 c = SunClip(p,detail);
  if (any(abs(c.xy) >= 1) || c.z < 0 || c.z > 1) return float3(1,0,1);
  uint w,h;
  shadowMap.GetDimensions(w,h);
  SunReceiver r;
  r.detail=detail;
  r.size = detail ? frame.nearParams.xx : float2(w,h);
  r.pixel = (c.xy * float2(0.5,-0.5) + 0.5) * r.size;
  r.depth = c.z;
  r.normal = float3(dot(n,normalize(frame.lightViewProj[0].xyz)),
                    dot(n,normalize(frame.lightViewProj[1].xyz)),nl);
  if (rawDepth) {
    float stored = detail ? TileDepth((floor(r.pixel)+.5)/r.size,detail) : shadowMap.Load(int3(int2(r.pixel),0));
    if (stored >= 1) return float3(1,0.6,0);
    float gap = (c.z-stored)*frame.sunFilter.z*10;
    return saturate(float3(gap,-gap,-gap));
  }
  float gap = SunGap(r,float2(0,0));
  if (gap < 0) return float3(1,0.6,0);
  return gap > 0 ? float3(0,0,0) : float3(1,1,1);
}

float2 SunFootprint(float gap,float2 stepXY)
{
  return float2(SunRadius(gap, frame.sunFilter.w, stepXY.x),
                SunRadius(gap, frame.sunFilter.w, stepXY.y));
}

float FilterCascade(float3 worldPos, float3 n, float3 offsetNormal, int detail, bool smoothFacing, out bool mapped)
{
  mapped = false;
  if (frame.shadow.x < 0.5) return 1.0;
  // At the terminator a rounded CSG surface can face the light even
  // when its tessellated facet faces away. Still test the shadow map.
  // Keep the offset outward and orient the same plane toward the light
  // for depth correction. Never use the material normal for this test.
  float facing = dot(n, frame.sunDir.xyz);
  if (facing <= 0 && !smoothFacing) { mapped = true; return 0; }
  float nl = saturate(facing);
  // Interpolate the normal offset across a smooth surface, while
  // preserving the actual triangle plane for tap depth correction.
  float bias=detail==0 ? frame.shadow.z : (detail==2 ? frame.middleParams.y : frame.nearParams.z);
  float3 p=worldPos+offsetNormal*bias*(1-saturate(dot(offsetNormal,frame.sunDir.xyz)));
  float3 c=SunClip(p,detail);
  if (any(abs(c.xy) > 1.0) || c.z < 0 || c.z > 1) return 0.0;

  mapped = true;
  SunReceiver r;
  uint w, h;
  shadowMap.GetDimensions(w, h);
  r.detail=detail;
  if (facing < 0) { n = -n; nl = -facing; }
  float2 stepXY=SunStep(detail);
  r.size = detail ? frame.nearParams.xx : float2(w, h);
  r.pixel = SunUV(c.xy) * r.size;
  r.depth = c.z;
  r.normal = float3(dot(n, normalize(frame.lightViewProj[0].xyz)),
                    dot(n, normalize(frame.lightViewProj[1].xyz)), nl);

  // Parallel rays give a linear penumbra in metres. If even a blocker
  // at the near plane fits in the contact kernel, skip the search.
  float2 radius = SunFootprint(0,stepXY);
  float2 search = SunFootprint(c.z * frame.sunFilter.z,stepXY);
  if (any(search > radius)) {
    float total = 0, count = 0;
    [loop] for (int i = 0; i < 21; ++i) {
      float2 offset = 0;
      if (i < 16)
        offset = disc[i].xy * sqrt((i + 0.5) / 16.0) * search * 1.2247;
      else if (i < 20)
        offset = disc[i - 16].xy;
      float gap = SunGap(r, offset);
      if (gap > 0) { total += gap; count += 1; }
    }
    // A search with no blockers can consist entirely of rejected taps.
    // Require actual depth support from the contact kernel.
    if (count > 0) radius = SunFootprint(total / count,stepXY);
  }

  int taps = any(radius > 3.0) ? 32 : 16;
  float2 rotationPCSS=ShadowRotation(worldPos);
  float prefix = taps == 16 ? 0.37513 : 0.53420;
  float lit = 0, weight = 0;
  [loop] for (int j = 0; j < taps; ++j) {
    float3 tap = disc[j];
    float u = saturate(tap.z / (prefix * prefix));
    float2 offset = RotateShadowTap(tap.xy,rotationPCSS) * sqrt(u) * radius * 1.2247;
    float gap = SunGap(r, offset);
    if (gap < 0) continue;
    if (gap == 0) lit += 1.0 - u;
    weight += 1.0 - u;
  }
  return FilteredSun(lit,weight);
}
float SunVisibility(float3 worldPos,float3 n,float3 offsetNormal,bool smoothFacing,out bool mapped)
{
  float weight=TileWeight(worldPos,1);
  int layer=1, next=frame.middleXY.w>0 ? 2 : 0;
  if(weight<=0) {
    layer=2; next=0;
    weight=TileWeight(worldPos,2);
  }
  if(weight<=0) return FilterCascade(worldPos,n,offsetNormal,0,smoothFacing,mapped);
  float fine=FilterCascade(worldPos,n,offsetNormal,layer,smoothFacing,mapped);
  if(weight>=1 && mapped) return fine;
  bool valid;
  float coarse=FilterCascade(worldPos,n,offsetNormal,next,smoothFacing,valid);
  if(!mapped) {mapped=valid; return coarse;}
  return valid ? lerp(coarse,fine,weight) : fine;
}
struct SurfaceBounce {
  uint reconstruction;
  uint projection;
  float3 irradiance;
  float accessibility;
  float coverage;
};

#include "static_probes.hlsli"

// Matches SurfacePages.cpp. Every table word is one little-endian RGBA8 texel.
uint PageWord(uint address)
{
  uint3 pos = uint3(address%120u,(address/120u)%120u,address/14400u);
  uint4 b = (uint4)round(surfaceVolume.Load(int4(pos,0))*255.0);
  return b.x | (b.y<<8) | (b.z<<16) | (b.w<<24);
}

uint SurfaceTransfer()
{
  // V26 adds an exact eighth to the layout tag.
  return TileTransfer(frame.surfaceMin.w>4.5 && frac(frame.surfaceMin.w*4)>.25,frame.skyParams.z);
}

// Complex charts store depth instead of coverage in alpha. Flat tiles use
// the same footprint, without a plane test. Both interpolate linear light.
void ReadLayer(uint page, float3 local, float2 slope, float stride, bool depthTest, bool sheet,
               uint transfer, inout float4 first, inout float4 second, inout bool rejected)
{
  uint3 base=uint3(page%12*10,page/12%12*10,8+page/144);
  float2 uv=local.xy-.5;
  float2 f=frac(uv);
  float slopeSum=abs(slope.x)+abs(slope.y);
  [unroll] for(uint k=0;k<4;k++) {
    uint2 bit=uint2(k&1,k>>1);
    float2 delta=float2(bit)-f;
    float offset=dot(slope,delta);
    if(depthTest && abs(offset)>2.001) continue;
    uint3 at=base+uint3((uint2)floor(uv)+bit,0);
    float4 a=surfaceVolume.Load(int4(at,0));
    if(a.a==0) continue;
    float4 b=surfaceVolume.Load(int4(at+uint3(0,0,(uint)stride),0));
    float plane=1;
    if(depthTest) {
      uint low=(uint)round(255*b.a);
      float z=TILE_DEPTH_MIN+(round(255*a.a)*8+(low>>5)-TILE_DEPTH_BIAS)*TILE_DEPTH_STEP;
      bool supported=sheet && (low&TILE_SHEET_TAP)!=0;
      plane=TilePlaneWeight(abs(z-local.z-offset),slopeSum,dot(delta,delta),supported);
      if(plane==0) {rejected=true; continue;}
      uint ao=sheet?15u:31u;
      b.a=(low&ao)/float(ao);
    }
    LinearTile(transfer,a,b);
    float weight=TileTapWeight(abs(delta.x),abs(delta.y),plane);
    first+=weight*float4(a.rgb,1);
    second+=weight*b;
  }
}

bool ReadPage(float3 p, float3 n, uint direction, uint objectId, out float4 first, out float4 second, out bool rejected)
{
  rejected=false;
  first = second = 0;
  bool tiled = frame.surfaceMin.w > 4.5;
  bool continuous = frame.surfaceMin.w > 3.5 && !tiled;
  bool brick = continuous || frame.surfaceMin.w < 2.5;
  float3 a = abs(n);
  uint axis = a.y > a.x ? 1u : 0u;
  if (a.z > a[axis]) axis = 2;
  if (continuous || tiled) axis = direction;
  uint face = axis + (n[axis] < 0 ? 3u : 0u);
  uint owner = brick ? 0u : objectId;
  float3 coord = (p-frame.surfaceMin.xyz)*frame.surfaceScale.x;
  if (!brick) coord = axis == 0 ? coord.yzx : axis == 1 ? coord.zxy : coord;
  float3 span = brick ? float3(4,4,4) : float3(8,8,tiled ? (frame.surfaceMin.w>5.5 ? 4 : 8) : 2);
  float3 tile = floor(coord/span);
  if (any(tile<0) || any(tile>=1024)) return false;
  uint3 q = (uint3)tile;
  uint key = q.x + (q.y<<10) + (q.z<<20);
  uint h = key ^ (owner*0x9e3779b9u) ^ (face*0x85ebca6bu);
  h = (h^(h>>16))*0x7feb352du;
  h = (h^(h>>15))*0x846ca68bu;
  h ^= h>>16;
  [loop] for (uint i = 0; i < 16; ++i) {
    uint address = ((h+i)&32767u)*3u;
    uint tag = PageWord(address+2);
    uint page = tag&32767u;
    if (page == 0) return false;
    if (((tag>>16)&7u)!=face || PageWord(address)!=key || PageWord(address+1)!=owner) continue;
    if (page > (uint)frame.surfaceScale.y) return false;
    page -= 1;
    uint side = brick ? 6u : 10u;
    if (frame.skyParams.z > 7.5 && frame.skyParams.z < 8.5) {
      uint packed = PageWord(98304u+page/4u);
      float fill = float((packed >> (8u*(page%4u))) & 255u)/(brick ? 216.0 : 100.0);
      first = float4(fill,0,0,1);
      second = 0;
      return true;
    }
    uint tiles = 120u/side;
    uint depth = brick ? 6u : 1u;
    float3 base = float3(page%tiles*side,page/tiles%tiles*side,8u+page/(tiles*tiles)*depth);
    float3 local = coord - tile*span + 1;
    uint code=tag>>19;
    uint transfer=SurfaceTransfer();
    if(tiled && (code!=0 || transfer!=0)) {
      float2 slope=-(axis==0?n.yz:axis==1?n.zx:n.xy)/n[axis];
      local.z-=1;
      float stride=(frame.surfaceScale.z-8)*.5;
      ReadLayer(page,local,slope,stride,code!=0,(tag&TILE_SHEET_FLAG)!=0,transfer,first,second,rejected);
      if(code>1 && code<=(uint)frame.surfaceScale.y+1)
        ReadLayer((uint)frame.surfaceScale.y+1-code,local,slope,stride,true,false,transfer,first,second,rejected);
      return first.a>0;
    }
    if (!brick) local.z = 0.5;
    float3 dims = float3(120,120,frame.surfaceScale.z);
    float3 uv = (base+local)/dims;
    first = surfaceVolume.SampleLevel(surfaceSampler,uv,0);
    uv.z += (dims.z-8)/(2*dims.z);
    second = surfaceVolume.SampleLevel(surfaceSampler,uv,0);
    uint child = tag>>19;
    float blend = 0;
    if (continuous && child && child <= (uint)frame.surfaceScale.y) {
      // A 6^3 detail page covers this 4^3 interior only. Keep base
      // coverage and fade to the shared base gutters at every boundary.
      float3 p = local-1;
      float3 edge = min(p,4-p);
      float fade = smoothstep(0,.75,min(edge.x,min(edge.y,edge.z)));
      uint id = child-1;
      float3 detailBase = float3(id%20*6,id/20%20*6,8+id/400*6);
      float3 fineUV = (detailBase+clamp(p*1.5,.5,5.49999))/dims;
      float4 fine = surfaceVolume.SampleLevel(surfaceSampler,fineUV,0);
      fineUV.z += (dims.z-8)/(2*dims.z);
      float4 bounce = surfaceVolume.SampleLevel(surfaceSampler,fineUV,0);
      blend = fade*smoothstep(.25,.9,fine.a);
      float scale = first.a/max(fine.a,.00001);
      first = lerp(first,fine*scale,blend);
      second = lerp(second,bounce*scale,blend);
    }
    if (frame.skyParams.z > 8.5 && frame.skyParams.z < 9.5) first = float4(blend,0,0,1);
    return true;
  }
  return false;
}

// Coordinates are relative to the donor cell, including its 6-bit offset.
bool DetailCell(float3 coord,uint3 q,float3 normal,uint owner,uint count,uint stride,
                bool adjacent,out float4 first,out float4 second)
{
  first=second=0;
  uint xy=q.x+(q.y<<16),h=TileDetailHash(xy,q.z,owner);
  [loop] for(uint i=0;i<TILE_DETAIL_STEPS;i++) {
    uint at=8*14400+stride-3*count+3*((h+i)&(count-1));
    if(PageWord(at)!=xy || PageWord(at+1)!=q.z || PageWord(at+stride)!=owner) continue;
    uint bits=PageWord(at+stride+1);
    float3 delta=(coord-float3(q))-float3(bits&63,(bits>>6)&63,(bits>>12)&63)/63;
    float2 oct=float2((bits>>18)&127,bits>>25)*(2.0/127)-1;
    float3 n=float3(oct,1-abs(oct.x)-abs(oct.y));
    float bend=max(-n.z,0);
    n.xy+=float2(n.x>=0?-bend:bend,n.y>=0?-bend:bend);
    n=normalize(n);
    float a=dot(delta,normal),b=dot(delta,n);
    if(!TileDetailFits(dot(normal,n),abs(a+b)*.5,max(abs(a),abs(b)),dot(delta,delta),adjacent)) continue;
    at+=2;
    uint3 pos=uint3(at%120,(at/120)%120,at/14400);
    first=surfaceVolume.Load(int4(pos,0));
    if(first.a==0) continue;
    second=surfaceVolume.Load(int4(pos+uint3(0,0,stride/14400),0));
    LinearTile(SurfaceTransfer(),first,second);
    return true;
  }
  return false;
}

float ReadDetail(float3 p,float3 normal,uint owner,out float4 first,out float4 second,out bool neighbour)
{
  first=second=0;
  neighbour=false;
  uint count=PageWord(TILE_DETAIL_COUNT);
  uint stride=14400u*((uint(frame.surfaceScale.z)-8)/2);
  if(!count || count>TILE_DETAIL_LIMIT || count*3>stride) return 0;
  float3 coord=(p-frame.surfaceMin.xyz)*frame.surfaceScale.x*TILE_DETAIL_SCALE;
  if(any(coord<0) || any(coord>=65536)) return 0;
  uint3 q=uint3(coord);
  bool own=DetailCell(coord,q,normal,owner,count,stride,false,first,second);
  float3 an=abs(normal), f=frac(coord), edge=min(f,1-f);
  uint axis=TileAxis(TileAxes(an.x,an.y,an.z));
  uint u=(axis+1)%3,v=(axis+2)%3;
  uint j=edge[u]<edge[v]?u:v;
  float fade=TileNeighbour(edge[j],max(edge[u],edge[v]));
  [branch] if(fade>0) {
    int next=int(q[j])+(f[j]<.5?-1:1);
    if(next>=0 && next<65536) {
      q[j]=uint(next);
      float4 a,b;
      if(DetailCell(coord,q,normal,owner,count,stride,true,a,b)) {
        float share=TileDonorShare(own,fade);
        first=lerp(first,a,share);
        second=lerp(second,b,share);
        neighbour=true;
        return TileDonorConfidence(own,fade);
      }
    }
  }
  return own?1:0;
}

float3 ResolveBounce(float3 value)
{
  // Only preview and legacy lighting remain encoded at this point.
  return SurfaceTransfer()!=0 ? value : (exp2(12*saturate(value))-1)/64;
}

SurfaceBounce SampleSurface(float3 p, float3 n, uint objectId,
                            float4 anchorA,float4 anchorB,float2 traced,bool coarse)
{
  SurfaceBounce result = (SurfaceBounce)0;
  if (frame.surfaceMin.w < 0.5 || materialFlags.w < 0.5) return result;
  float4 first = 0, second = 0;
  bool rejected=false;
  bool tiled=frame.surfaceMin.w>4.5;
  if (frame.surfaceMin.w > 1.5) {
    if (frame.surfaceMin.w > 3.5 && frame.surfaceMin.w < 4.5) {
      // Match Dense before decoding. Missing directions contribute zero coverage.
      [unroll] for (uint axis = 0; axis < 3; ++axis) {
        float weight = n[axis]*n[axis];
        float4 a, b;
        if (weight > 0 && ReadPage(p,n,axis,objectId,a,b,rejected)) {
          first += a*weight;
          second += b*weight;
        }
      }
    } else {
      bool found=false;
      // Clip W gives the same perspective scale as the camera cull, without
      // relying on backend-specific SV_Position.w conventions.
      // Both traced tags (253 and 254) carry the final endpoint radiance.
      // A bend can have a valid projection that disagrees with that light.
      // Use the same linear interpolant on leaves and parents. Fade to the
      // flat projection by shared vertex weights at the edge of a bend.
      float complete=smoothstep(.95,1,anchorA.a);
      float toVertex=coarse ? 1 : complete*smoothstep(0,1,traced.x+traced.y);
      [branch] if(albedo.a>0 && !coarse && complete>0) {
        float pitch=albedo.a/max(.0001,mul(frame.viewProj,float4(p,1)).w);
        toVertex=max(toVertex,complete*(1-smoothstep(TILE_LOD_PITCH,2*TILE_LOD_PITCH,pitch)));
      }
      float3 an=abs(n);
      uint axes=tiled ? TileAxes(an.x,an.y,an.z) : 1u;
      result.projection=TileAxis(axes);
      [branch] if(toVertex<1) {
        [loop] while(axes) {
          result.projection=TileAxis(axes);
          found=ReadPage(p,n,result.projection,objectId,first,second,rejected);
          if(first.a>0 || rejected) break;
          axes&=~(1u<<result.projection);
        }
      }
      if(tiled) {
        float primary=TilePrimaryWeight(first.a)*(1-toVertex);
        bool mapped=anchorA.a>0;
        float reliable=TileReliability(first.a), confidence=0;
        float fill=0;
        bool neighbour=false;
        [branch] if(!mapped && primary<1 && frame.surfaceMin.w>=5.25 && frame.surfaceMin.w<5.5) {
          float4 a,b;
          confidence=ReadDetail(p,n,objectId,a,b,neighbour);
          fill=TileFillWeight(primary,confidence);
          if(fill>0) {
            // Normalize both bands before combining the two estimates.
            float scale=TilePrimaryShare(reliable,primary,confidence)*TileReciprocal(first.a);
            first=first*scale+a*fill;
            second=second*scale+b*fill;
          }
        }
        result.coverage=TileCoverage(reliable,confidence);
        // On coarse indices the triangle plane may be unrelated to any
        // projected page. Interpolate only the original surface vertices.
        // On leaves keep the high-resolution texture in well-covered areas.
        if(mapped && primary<1) {
          float share=primary*TileReciprocal(first.a);
          first=first*share+anchorA*(1-primary);
          second=second*share+anchorB*(1-primary);
          result.coverage=saturate(first.a);
          result.reconstruction=TILE_VERTEX;
          if(frame.skyParams.z==16) return result;
        }
        if(frame.skyParams.z==16) {
          result.reconstruction=TileClass(primary,fill,neighbour,rejected);
          return result;
        }
        if(result.coverage<=0) return result;
      } else if(!found || first.a<=TILE_SUPPORT_MIN) return result;
    }
  } else {
    float3 uvw = (p - frame.surfaceMin.xyz) * frame.surfaceScale.xyz;
    if (any(uvw < 0) || any(uvw > 1)) return result;
    uint w,h,d;
    surfaceVolume.GetDimensions(w,h,d);
    float3 layoutSize = float3(3,2,2);
    float3 inset = 0.5 * layoutSize / float3(w,h,d);
    uvw = clamp(uvw,inset,1-inset);
    [unroll] for (int axis = 0; axis < 3; ++axis) {
      float3 offset = float3(axis, n[axis] < 0 ? 1 : 0, 0);
      float3 uv = (uvw + offset) / layoutSize;
      float weight = n[axis]*n[axis];
      first += surfaceVolume.SampleLevel(surfaceSampler,uv,0)*weight;
      second += surfaceVolume.SampleLevel(surfaceSampler,uv+float3(0,0,0.5),0)*weight;
    }
  }
  float choice = frame.skyParams.z;
  if (choice > 9.5 && frame.surfaceMin.w > 4.5) {
    if(choice==19) {
      result.irradiance=first.rgb/first.a;
      return result;
    }
    if (choice < 11.5 || choice == 15) {
      // New diagnostic words are assembled at each tap. Legacy words
      // retain their original order of operations.
      result.irradiance = SurfaceTransfer()==TILE_LINEAR_WORD ? first.rgb/first.a :
          ResolveBounce((256*first.rgb+second.rgb)/(257*first.a));
      return result;
    }
    if (choice < 12.5 || choice==18) {
      result.irradiance = ResolveBounce(first.rgb/first.a)+ResolveBounce(second.rgb/first.a);
      return result;
    }
  }
  if (choice > 7.5 && choice < 9.5) {
    result.coverage = first.r/max(0.0001,first.a);
    return result;
  }
  if(!tiled) result.coverage = SurfaceWeight(first.a);
  if (result.coverage <= 0) return result;
  float3 a = ResolveBounce(first.rgb/first.a);
  float3 b = ResolveBounce(second.rgb/first.a);
  result.irradiance = (a*frame.transport.x + b*frame.transport.y)*frame.surfaceScale.w;
  result.accessibility = saturate(second.a/first.a);
  return result;
}
struct Indirect {
  float validity;
  float sky;
  float sun;
  float3 reflected;
  float3 tint;
  float3 position;
  float3 normal;
};

// Baked GI replaces the reflected light, so it only needs the sky.
Indirect SkyLight(float3 p,bool reflected=true)
{
  Indirect result = (Indirect)0;
  result.sky = result.sun = materialFlags.z > 0.5 && frame.skyParams.y > 0.5 ? 0 : 1;
  float layers = frame.skyVolumeMin.w;
  if (layers < 0.5) return result;
  float3 uvw = (p - frame.skyVolumeMin.xyz) * frame.skyVolumeScale.xyz;
  if (any(uvw < 0.0) || any(uvw > 1.0)) return result;
  uint width, height, depth;
  skyVolume.GetDimensions(width, height, depth);
  // Keep the trilinear footprint within each Z slab.
  float inset = 0.5 * layers / depth;
  uvw.z = clamp(uvw.z, inset, 1 - inset) / layers;
  float4 v = skyVolume.SampleLevel(skySampler, uvw, 0);
  if (v.a < 0.001) return (Indirect)0;
  result.validity = v.a;
  result.sky = v.r / v.a;
  result.sun = v.g / v.a;
  result.reflected = v.bbb / v.a;
  if (layers < 4) return result;

  // Both bytes are filtered with the same weights and probe validity.
  float4 plane = skyVolume.SampleLevel(skySampler, uvw + float3(0,0,0.75), 0);
  result.sky = saturate((256*v.r + plane.a) / (257*v.a));
  [branch] if (!reflected) return result;

  float4 color = skyVolume.SampleLevel(skySampler, uvw + float3(0,0,0.25), 0);
  result.reflected = color.rgb / v.a;
  if (frame.params.z < 1) return result;
  float4 surface = skyVolume.SampleLevel(skySampler, uvw + float3(0,0,0.5), 0);
  if (surface.a < 0.015) return result;
  float3 encoded = plane.rgb;
  float3 mean = 2 * encoded / surface.a - 1;
  float coherence = length(mean);
  if (coherence < 0.25) return result;
  result.normal = mean / coherence;
  float cell = 1.0 / (width * frame.skyVolumeScale.x);
  result.position = p - result.normal * (3 * cell * saturate(color.a / surface.a));
  result.tint = surface.rgb / v.a * smoothstep(0.25, 0.8, coherence);
  return result;
}

// Relight the local diffuse plane with the current light pose. A single
// atlas comparison guards the incoming path without another PCSS search.
float2 BounceGeometry(Indirect probe, float3 p, float3 n)
{
  if (!any(probe.tint > 0)) return 0;
  float3 outgoing = p - probe.position;
  float separation = max(length(outgoing), 0.001);
  float facing = saturate(dot(probe.normal, outgoing) / separation)
               * saturate(-dot(n, outgoing) / separation);
  return float2(separation,facing);
}

float3 LocalBounce(GpuLight light, Indirect probe, float2 geometry)
{
  float separation=geometry.x, facing=geometry.y;
  if(facing<=0) return 0;
  float3 ray = probe.position - light.positionRange.xyz;
  float d2=dot(ray,ray);
  if (d2<1e-6 || d2>=light.positionRange.w*light.positionRange.w) return 0;
  float d=sqrt(d2);
  float3 dir = ray / d;
  float cosine = saturate(-dot(probe.normal, dir));
  cosine *= BounceCone(dot(dir, light.direction.xyz), light.direction.w, light.extra.x);
  if (cosine <= 0) return 0;
  if (light.extra.y >= 1) {
    Receiver r = (Receiver)0;
    r.first = (uint)light.extra.y - 1;
    r.centerFace = ReadFace(r.first + (light.direction.w < -1 ? PointFace(dir) : 0));
    r.precisionUnit = light.extra.z;
    r.nearZ = LocalNear(light.positionRange.w);
    r.farZ = light.positionRange.w;
    r.direction = dir;
    r.distanceToLight = max(d - 0.025, 0.001);
    if (BlockerAt(r, dir) != 0) cosine*=1.-LocalShadowStrength(light.extra.y);
  }
  float attenuation = BounceAttenuation(d, light.positionRange.w, separation);
  return light.colorIntensity.rgb * light.colorIntensity.w * probe.tint * cosine * facing * attenuation;
}
struct VSIn {
  [[vk::location(0)]] float3 position : TEXCOORD0;
  [[vk::location(1)]] float3 normal : TEXCOORD1;
  [[vk::location(2)]] float2 uv : TEXCOORD2;
};
struct VSOut {
  float4 pos : SV_Position;
  float3 worldPos : TEXCOORD0;
  float3 normal : TEXCOORD1;
  float3 localNormal : TEXCOORD2;
  float2 uv : TEXCOORD3;
  float4 localPos : TEXCOORD4; // xyz local position, w signed shell displacement in metres
  nointerpolation uint objectId : TEXCOORD5;
  nointerpolation uint detail : TEXCOORD6;
  float4 anchorA : TEXCOORD7;
  float4 anchorB : TEXCOORD8;
  float2 traced : TEXCOORD9;
};

#include "cluster_detail.hlsli"
VSOut VSMain(VSIn v, uint id : SV_InstanceID,uint vertex:SV_VertexID)
{
  VSOut o;
  o.localPos.xyz=v.position;
  o.objectId=objects[id].identity.x;
  uint3 address=objects[id].identity.yzw;
  o.detail=(address.z>>31)!=0u ? ClusterParentLevel(false) : 0u;
  TerrainLight(vertex,address.x,address.y,address.z&0x3fffffffu,o.anchorA,o.anchorB,o.traced);
  float4 wp = mul(objects[id].model, float4(v.position, 1.0));
  o.localNormal = v.normal;
  o.uv = v.uv;
  o.normal = mul((float3x3)objects[id].normalMatrix, v.normal);
  o.pos = RockClip(viewProj,wp,v.normal,(address.z&0x40000000u)!=0,o.localPos.w);
  o.worldPos = wp.xyz;
  // Only the edge overlay supplies this reserved atlas base. A generated
  // endpoint is identified by its actual packed index, even in transition fans.
  if (address.y==0xffffffffu) o.localPos.w=vertex>=o.objectId ? 1.0 : 0.0;
  return o;
}

// Anti-aliased grid lines in 2D, 1 at a line, 0 between lines.
float Grid(float2 coord)
{
  float2 g = abs(frac(coord - 0.5) - 0.5) / max(fwidth(coord), 1e-5);
  return 1.0 - min(min(g.x, g.y), 1.0);
}

float TriplanarGrid(float3 p, float3 n, float spacing)
{
  float3 w = pow(abs(n), 4.0);
  w /= (w.x + w.y + w.z);
  float3 c = p / spacing;
  return w.x * Grid(c.yz) + w.y * Grid(c.xz) + w.z * Grid(c.xy);
}

// Projected material layers. Geometry normals remain separate for shadows and GI.
struct Surface {
  float3 base, normal, emission;
  float roughness, metal, ao, legacy, height;
};
float4 PageRGBA(int layer,float2 uv,float2 dx,float2 dy)
{
  if (layer<0) return 1;
  if (layer>=256) return DetailGrad(uv,layer-256,dx,dy);
  return pages.SampleGrad(pageSampler,float3(uv,layer),dx,dy);
}
float3 PageColor(int layer,float2 uv,float2 dx,float2 dy)
{
#ifndef CARVER_TABLE
  [branch] if (layer>=512) return detailColor.SampleGrad(detailColorSampler,float3(uv,layer-512),dx,dy).rgb;
#endif
  return PageRGBA(layer,uv,dx,dy).rgb;
}
#include "coverage.hlsli"
#include "terrain_relief.hlsli"
Surface ReadLayer(VSOut i,float3 n,float3 face,float3 dpdx,float3 dpdy,float3 weather,RockDetail warp,bool coat,
                  float4 layerTint,float4 layerPbr,float4 layerEmit,float4 layerUV,
                  float4 layerFloor,float4 layerDamp,float4 layerVariation,int4 layerPages)
{
  Surface r;
  r.base=albedo.rgb; r.emission=0; r.normal=n;
  r.roughness=.75; r.metal=0; r.ao=1; r.height=.5;
  int mode=coat ? 1 : int(layerPbr.w);
  r.legacy=mode==0 ? 1.0 : 0.0;
  if (mode==0) return r;
  float3 p=i.worldPos;
  float3 projected=p;
  bool reliefStone=mode==1 && abs(layerEmit.w)>0 && abs(layerEmit.w)<1;
  bool warpStone=(surfaceOwner.z&16u)!=0u && mode==1 && layerEmit.w<0 && layerVariation.y<0;
  float strength=layerVariation.y;
  float variation=1;
  if (strength<0) {
    strength=-1-strength;
    if (mode==1) projected=RockOrigin(p,weather,layerVariation.y);
    if (warpStone) {
      projected+=warp.offset;
      dpdx=RockDetailVector(warp,dpdx);
      dpdy=RockDetailVector(warp,dpdy);
    }
    variation-=strength*(.5+dot(weather,float3(.23,.19,.08)));
  } else variation-=strength*(.5+.5*sin(dot(p,float3(.71,.39,.58))));
  // Tighten the triplanar blend on stone (GPU Gems 3, section 1.5).
  // A fully suppressed axis costs no texture reads. Keep this mask in
  // sync with MaterialInstance::Evaluate on the CPU.
  float3 weights=RockWeights(n,mode==1 && layerVariation.y<0);
  int axis=mode==3 ? 2 : mode==4 ? 1 : mode==5 ? 0 : MajorAxis(abs(face));
  float3 base=0, emission=0, bump=0;
  float4 orm=0;
  float c=cos(layerUV.y),s=sin(layerUV.y);
  [loop] for(int j=0;j<(mode==1 ? 3 : 1);++j) {
    float w=mode==1 ? weights[j] : 1;
    [branch] if (w<=0) continue;
    float2 uv=mode==6 ? LocalUV(i.localPos.xyz,normalize(i.localNormal))
                      : PlaneUV(projected,mode==1 ? j : axis);
    if (mode==7) uv=i.uv;
    // Layers can disappear within a quad. Project gradients taken before
    // the coverage branch so a disappearing neighbour cannot change mips.
    float2 dx=mode==1 ? PlaneUV(dpdx,j) : ddx(uv);
    float2 dy=mode==1 ? PlaneUV(dpdy,j) : ddy(uv);
    if (mode==6 && (layerEmit.w==1 || layerEmit.w==2)) {
      dx.x-=round(dx.x); dy.x-=round(dy.x);
    }
    float2x2 rot=float2x2(c,-s,s,c)*layerUV.x;
    uv=mul(rot,uv)+layerUV.zw;
    dx=mul(rot,dx); dy=mul(rot,dy);
    base+=w*PageColor(layerPages.x,uv,dx,dy);
    orm+=w*PageRGBA(layerPages.z,uv,dx,dy);
    [branch] if (any(layerEmit.rgb!=0)) emission+=w*PageColor(layerPages.w,uv,dx,dy);
    if (layerPages.y>=0) {
      float3 map;
      if (layerPages.y>=256) {
        map.xy=DetailGrad(uv,layerPages.y-256,dx,dy).ag*2-1;
        map.z=sqrt(saturate(1-dot(map.xy,map.xy)));
      } else map=PageColor(layerPages.y,uv,dx,dy)*2-1;
      float handed=sign(dx.x*dy.y-dx.y*dy.x);
      float3 t=(dpdx*dy.y-dpdy*dx.y)*handed;
      float3 b=(dpdy*dx.x-dpdx*dy.x)*handed;
      t-=n*dot(t,n); b-=n*dot(b,n);
      float2 slope=map.xy/max(.15,map.z);
      // Reuse the resident BC3 normal at a finer, rotated scale when its
      // grains span enough pixels. One extra read per contributing axis.
      // The base-only quality path does not need a sampler or extra page.
      [branch] if (mode==1 && layerVariation.y<0 && layerPages.y>=256) {
        const float scale=6.37;
        float footprint=max(dot(dx,dx),dot(dy,dy))*scale*scale;
        float nearWeight=1-smoothstep(.00016,.0016,footprint);
        [branch] if (nearWeight>0) {
          const float2x2 turn=float2x2(.8,.6,-.6,.8);
          float2 fineUV=mul(turn,uv)*scale+float2(.219,.573);
          float2 fine=DetailGrad(fineUV,layerPages.y-256,mul(turn,dx)*scale,mul(turn,dy)*scale).ag*2-1;
          // Rotate the height derivative back to the coarse tangent frame.
          slope+=mul(fine,turn)*(.24*nearWeight)/sqrt(max(.09,1-dot(fine,fine)));
        }
      }
      if (reliefStone) {
        // PlaneUV projects world axes. Rotate slopes back into those axes
        // and remove the smooth normal component. Triangle-local tangent
        // frames can disagree across a perfectly smooth shared edge.
        float2 g=float2(c*slope.x+s*slope.y,c*slope.y-s*slope.x);
        float3 grad=j==0 ? float3(0,g.y,g.x) : j==1 ? float3(g.x,0,g.y) : float3(g,0);
        if (warpStone) grad=RockDetailGradient(warp,grad);
        bump+=w*(grad-n*dot(n,grad));
      } else {
        bump+=w*(slope.x*t*rsqrt(max(dot(t,t),1e-16))+slope.y*b*rsqrt(max(dot(b,b),1e-16)));
      }
    }
  }
  base*=lerp(float3(1,1,1),layerFloor.rgb,smoothstep(layerFloor.w,1,n.y));
  base*=lerp(layerDamp.rgb,float3(1,1,1),smoothstep(0,layerVariation.x,p.y-layerDamp.w));
  base*=variation;
  r.base=layerTint.rgb*base;
  r.normal=normalize(n+layerPbr.z*bump);
  r.emission=layerEmit.rgb*emission;
  r.roughness=max(.045,layerPbr.x*orm.g);
  // A dark damp tint on relief stone also smooths the low-lying
  // recesses. Keep exposed grain and the authored roughness variation.
  if (reliefStone) {
    float damp=1-smoothstep(0,layerVariation.x,p.y-layerDamp.w);
    float film=damp*saturate(1-dot(layerDamp.rgb,float3(.213,.715,.072)));
    r.roughness=max(.09,r.roughness*(1-film*(1-.65*orm.a)));
  }
  r.metal=layerPbr.y*orm.b;
  float aoBias=layerVariation.z<0 ? -1-layerVariation.z : layerVariation.z;
  r.ao=lerp(orm.r,1.0,aoBias);
  r.height=layerVariation.z<0 && layerPages.z>=0 ? orm.a : .5;
  return r;
}
// Match TerrainBlendWeight in Material.inl. The input is continuous
// coverage. A high feature wins locally over a neighboring recess.
float TerrainBlendWeight(float coverage,float belowHeight,float overHeight,float contrast)
{
  float w=saturate(coverage);
  if (w<=0 || w>=1 || !(contrast>0) || belowHeight==overHeight) return w;
  float delta=clamp(overHeight-belowHeight,-1.0,1.0);
  float top=w*exp2(5.0*saturate(contrast)*delta);
  return top/((1-w)+top);
}
Surface BlendCoat(Surface r,Surface s,float w,float3 geometricNormal,float contrast)
{
  // Fully covered fragments may not have evaluated the lower surface.
  if (w>=1) return s;
  if (w<=0) return r;
  w=TerrainBlendWeight(w,r.height,s.height,contrast);
  r.base=lerp(r.base,s.base,w);
  r.emission=lerp(r.emission,s.emission,w);
  r.metal=lerp(r.metal,s.metal,w);
  r.ao=lerp(r.ao,s.ao,w);
  r.height=lerp(r.height,s.height,w);
  // GGX uses squared perceptual roughness. Mix slopes in the shared
  // geometric frame so a steep normal does not lose its influence.
  r.roughness=sqrt(lerp(r.roughness*r.roughness,s.roughness*s.roughness,w));
  float3 a=r.normal/max(dot(r.normal,geometricNormal),1e-4);
  float3 b=s.normal/max(dot(s.normal,geometricNormal),1e-4);
  float3 slope=lerp(a,b,w);
  r.normal=dot(slope,slope)>1e-8 ? normalize(slope) : geometricNormal;
  r.legacy=lerp(r.legacy,s.legacy,w);
  return r;
}
// Read the actual page indices bound for this draw. Negative indices have
// no texture. Streamed detail starts at 256, the rest are resident bases.
float3 DetailPageColor(int4 maps)
{
  float assigned=0,detail=0;
  [unroll] for(int k=0;k<4;++k) {
    assigned+=maps[k]>=0 ? 1.0 : 0.0;
    detail+=maps[k]>=256 ? 1.0 : 0.0;
  }
  if (assigned==0) return float3(.25,.25,.25);
  return lerp(float3(1,.48,.05),float3(.1,.9,.35),detail/assigned);
}
Surface ReadSurface(VSOut i,float3 n,float3 face,out float4 coverage,out RockReliefHit relief)
{
  relief=(RockReliefHit)0;
  float3 dx=ddx(i.worldPos),dy=ddy(i.worldPos);
  float3 weather=0;
  bool explicitLayers=(surfaceOwner.z&8u)!=0u;
  bool layered=explicitLayers || (surfaceOwner.z&4u)!=0u || snowLimits.x<snowLimits.y;
  float contrast=layered ? terrainControl.x : 0;
  [branch] if (layered || matVariation.y<0) weather=RockWeather(i.worldPos);
  float4 cliff=0;
  [branch] if ((surfaceOwner.z&4u)!=0u) cliff=cliffLimits;
  float2 w=TerrainWeights(i.worldPos.y,n.y,weather,cliff,snowLimits);
  // One camera-only warp even when streamed detail falls back to its
  // always-resident base. With relief disabled the UVs remain unchanged.
  RockDetail warp=(RockDetail)0;
  [branch] if ((surfaceOwner.z&16u)!=0u) {
    warp=EvaluateRockDetail(i.worldPos);
    float paint=explicitLayers ? saturate(i.uv.x+i.uv.y) : 0;
    float3 hit=RockIntersection(i.worldPos,n,frame.cameraPos.xyz,weather,warp,w,paint,
                    matUV,cliffUV,float3(matEmit.w,matVariation.y,matLayers.z),
                    float3(cliffEmit.w,cliffVariation.y,cliffLayers.z),terrainControl.y,relief);
    // Match the locally linear ray used for the height search. The
    // non-projected position remains in metres for dampness and masks.
    i.worldPos+=hit;
    warp.offset+=warp.slope*RockDetailFrame(hit);
  }
  // The mesh stores normalized area fractions. Convert to two successive
  // coverages over the automatic stack without averaging rock into a
  // transition between two fully assigned materials.
  float2 a=explicitLayers ? saturate(i.uv) : float2(0,0);
  if (a.x+a.y>=.9995) a.x=1-a.y;
  a.x=saturate(a.x/max(1-a.y,1e-7));
  bool under=a.x<1 && a.y<1;
  coverage=0;
  Surface r=(Surface)0;
  r.height=.5;
  // Non-triplanar layers take derivatives before any divergent branch.
  [branch] if (matPbr.w!=1 || (under && w.x<1 && w.y<1)) {
    r=ReadLayer(i,n,face,dx,dy,weather,warp,false,matTint,matPbr,matEmit,matUV,matFloor,matDamp,matVariation,matLayers);
  }
  [branch] if (under && w.x>0 && w.y<1) {
    Surface c=ReadLayer(i,n,face,dx,dy,weather,warp,true,cliffTint,cliffPbr,cliffEmit,cliffUV,cliffFloor,cliffDamp,cliffVariation,cliffLayers);
    coverage.x=TerrainBlendWeight(w.x,r.height,c.height,contrast);
    r=BlendCoat(r,c,w.x,n,contrast);
  }
  [branch] if (under && w.y>0) {
    Surface s=ReadLayer(i,n,face,dx,dy,weather,warp,true,snowTint,snowPbr,snowEmit,snowUV,snowFloor,snowDamp,snowVariation,snowLayers);
    coverage.y=TerrainBlendWeight(w.y,r.height,s.height,contrast);
    r=BlendCoat(r,s,w.y,n,contrast);
  }
  [branch] if (a.x>0 && a.y<1) {
    Surface s=ReadLayer(i,n,face,dx,dy,weather,warp,true,coat0.tint,coat0.pbr,coat0.emit,coat0.uv,coat0.floorTint,coat0.damp,coat0.variation,coat0.layers);
    coverage.z=TerrainBlendWeight(a.x,r.height,s.height,contrast);
    r=BlendCoat(r,s,a.x,n,contrast);
  }
  [branch] if (a.y>0) {
    Surface s=ReadLayer(i,n,face,dx,dy,weather,warp,true,coat1.tint,coat1.pbr,coat1.emit,coat1.uv,coat1.floorTint,coat1.damp,coat1.variation,coat1.layers);
    coverage.w=TerrainBlendWeight(a.y,r.height,s.height,contrast);
    r=BlendCoat(r,s,a.y,n,contrast);
  }
  return r;
}
// Screen-space normal filtering (Filament-style GGX). Measure the
// final unit normal once so curvature and normal maps contribute together
// without counting the underlying mesh twice. GGX alpha is perceptual
// roughness squared, and independent variances add in alpha-square space.
float FilterSpecularRoughness(float roughness,float3 normal)
{
  float3 dx=ddx(normal),dy=ddy(normal);
  float variance=frame.skyTop.w*(dot(dx,dx)+dot(dy,dy));
  float limit=frame.skyHorizon.w;
  float kernel=min(2*variance,limit*limit);
  float alpha=roughness*roughness;
  return sqrt(sqrt(saturate(alpha*alpha+kernel)));
}

// GGX with Smith visibility, in the engine's unit-Lambert light convention.
float3 DirectBRDF(Surface m,float3 v,float3 l)
{
  if (m.legacy>=1) return m.base;
  float3 h=(v+l)*rsqrt(max(dot(v+l,v+l),1e-8));
  float nv=max(.001,saturate(dot(m.normal,v)));
  float nl=saturate(dot(m.normal,l));
  float nh=saturate(dot(m.normal,h));
  float a=m.roughness*m.roughness;
  float d=nh*nh*(a*a-1)+1;
  float D=a*a/max(d*d,1e-10);
  float Vis=.5/max(.0001,nl*sqrt(nv*nv*(1-a*a)+a*a)+nv*sqrt(nl*nl*(1-a*a)+a*a));
  float3 f0=lerp(float3(.04,.04,.04),m.base,m.metal);
  float3 F=f0+(1-f0)*pow(1-saturate(dot(v,h)),5);
  return lerp((1-F)*(1-m.metal)*m.base+F*D*Vis,m.base,m.legacy);
}

// Split-sum GGX approximation. The environment excludes the solar disk,
// already integrated by DirectBRDF with visibility and colored transmission.
#include "reflections.hlsli"
float3 IndirectBRDF(Surface m,float3 view,float skyVisibility,float3 bounce,float3 world,float3 planeNormal,float bakedCoverage,float audit)
{
  float nv=saturate(dot(m.normal,view));
  // Inspect the incoming environment before Fresnel, AO and diffuse.
  // The material sample view retains the actual roughness and mip blend.
  float rough=(audit==-4 || audit==-5) ? 0 : m.roughness;
  float3 r=reflect(-view,m.normal);
  // Filter the analytic horizon over a vertical footprint that grows
  // with the lobe. Fade toward the spherical mean at maximum roughness.
  float width=rough*rough;
  float3 y=clamp(r.y+float3(-width,0,width),-1,1);
  float3 weights=float3(.25,.5,.25);
  float top=dot(weights,sqrt(saturate(y)));
  float bottom=dot(weights,saturate(-6*y));
  float3 env=frame.skyTop.rgb*top+frame.ground.rgb*bottom+frame.skyHorizon.rgb*(1-top-bottom);
  float3 mean=(8*frame.skyTop.rgb+11*frame.ground.rgb+5*frame.skyHorizon.rgb)/24;
  float3 radiance=lerp(env,mean,width)*frame.params.y*saturate(skyVisibility)+bounce;
  if(audit==-5) radiance=0;
  // Probe mip levels follow perceptual roughness, including fractional LODs.
  float probeWeight=0,screenWeight=0;
  [branch] if(frame.lightAudit.z>0 && rough<1)
    radiance=LocalReflection(world,planeNormal,r,rough,radiance,env*frame.params.y,bakedCoverage,probeWeight);
  [branch] if(frame.lightAudit.w>0 && rough<.38)
    radiance=ScreenReflection(world+m.normal*.03,r,rough,radiance,screenWeight);

  if(audit<=-4) return radiance;
  if(audit==-1) return float3(1-probeWeight,probeWeight,0);
  if(audit==-2) return rough>=.38 ? float3(.15,.15,.15) : float3(1-screenWeight,screenWeight,screenWeight);
  float3 f0=lerp(float3(.04,.04,.04),m.base,m.metal);
  float4 fit=rough*float4(-1,-.0275,-.572,.022)+float4(1,.0425,1.04,-.04);
  float a=min(fit.x*fit.x,exp2(-9.28*nv))*fit.x+fit.y;
  float2 ab=float2(-1.04,1.04)*a+fit.zw;
  float3 spec=saturate(f0*ab.x+ab.y);
  float visibility=saturate(pow(nv+m.ao,exp2(-16*rough-1))-1+m.ao);
  float3 diffuse=(1-spec)*m.base*(1-m.metal)*m.ao;
  if (occlusionView.x>0) diffuse=(1-spec)*m.base*(1-m.metal)*BouncedOcclusion(m.ao,m.base);
  return diffuse*(lerp(frame.ground.rgb,frame.skyTop.rgb,m.normal.y*.5+.5)*frame.params.y*skyVisibility+bounce)
         +spec*visibility*radiance;
}

#ifdef CARVER_OPAQUE
[earlydepthstencil] // no cutouts here, and the depth prepass is complete
#endif
float4 PSMain(VSOut i, bool frontFace : SV_IsFrontFace) : SV_Target0
{

  [branch] if ((surfaceOwner.z&32u)!=0u) {
    // A line between original vertices has zero at both endpoints.
    return float4(lerp(float3(.009,.014,.021),float3(.54,1,.76),saturate(32*i.localPos.w)),1);
  }
  // Only identity-model terrain can displace. Its local position already
  // carries the undisturbed world anchor, so we need no extra interpolator.
  // Interpolate displaced endpoints, never multiply two interpolated fields.
  bool shell=(surfaceOwner.z&64u)!=0u;
  float3 rasterPosition=i.worldPos;
  if ((surfaceOwner.z&192u)!=0u) i.worldPos=i.localPos.xyz;
  float3 shadowPosition=shell ? rasterPosition : i.worldPos;
  // Uniform for the draw. Reflection hit/coverage and material environment
  // views follow the actual lobe. Raw material diagnostics retain the input.
  // Match the eligibility check in FrameUniforms. Only the view selectors
  // are constants here. Quality settings and material data remain live.
#ifdef CARVER_PROBE_LIT
  const float audit=0,mode=0,sunView=0,fogView=0;
  const bool staticGI=true;
#elif defined(CARVER_LIT)
  const float audit=0,mode=0,sunView=0,fogView=0;
  const bool staticGI=frame.surfaceMin.w==7;
#else
  const float audit=frame.lightAudit.x,mode=frame.skyParams.z;
  const float sunView=frame.shadow.w,fogView=frame.fogVolume.y;
  const bool staticGI=frame.surfaceMin.w==7;
#endif
  bool filterSpecular=frame.skyTop.w>0 && frame.skyHorizon.w>0 && frame.sunColor.w>0 &&
      sunView==0 && mode==0 && fogView==0 && materialFlags.y<.5 &&
      ((audit>=-2 && audit<=0) || audit==-6);
#ifdef CARVER_OPAQUE
  float opacity=1; // cutouts and glass keep their own draws
#else
  float opacity=Coverage(i,int(surfaceOwner.w)-1);
  // Clip only after quad derivatives when filtering alpha-tested surfaces.
  [branch] if (!filterSpecular) opacity=SurfaceOpacity(opacity);
#endif
  [branch] if (audit==9) {
    float shade=.65+.35*abs(dot(normalize(i.normal),float3(.36,.8,.48)));
    if (materialFlags.z<.5) return float4(float3(.075,.085,.10)*shade,opacity);
    // Interpolate the final signed vertex shift. The selected range
    // affects visualization only. Parallax UV travel is excluded.
    float value=i.localPos.w*materialFlags.x;
    float3 pole=value<0 ? float3(.015,.32,1) : float3(1,.25,.015);
    return float4(lerp(float3(.30,.32,.35),pole,saturate(abs(value)))*shade,opacity);
  }
  if (audit==7 || audit==8) {
    uint level=i.detail&7u;
    float3 color=level==1 ? float3(.06,.85,.31) :
                 level==2 ? float3(.055,.29,1) :
                 level==4 ? float3(.65,.21,.92) :
                 level==3 ? float3(1,.52,.045) : float3(.24,.26,.30);
    if(level && audit==8) {
      uint id=(i.detail>>3)+1u;
      id=(id^(id>>16))*0x7feb352du;
      id=(id^(id>>15))*0x846ca68bu;
      float3 rgb=float3(id&255u,(id>>8)&255u,(id>>16)&255u)/255.0;
      color=.12+.84*rgb;
    }
    float shade=.68+.32*abs(dot(normalize(i.normal),float3(.36,.8,.48)));
    return float4(color*shade,opacity);
  }
  // Compare identical air samples before integration, filtering or tonemapping.
  if (fogView==6 && frame.fogVolume.x>0) {
    uint w,h,d;
    fogField.GetDimensions(w,h,d);
    float2 uv=(i.pos.xy-frame.fogViewport.xy)*frame.fogViewport.zw;
    uint2 cell=min(uint2(uv*float2(w,h)),uint2(w-1,h-1));
    float4 compute=fogField.Load(int4(cell,0,0));
    uint sw,sh;
    shadowMap.GetDimensions(sw,sh);
    float3 checkPosition=frame.cameraPos.xyz+FogRay((float2(cell)+.5)/float2(w,h))*frame.fogVolume.z;
    float4 raster=AirShadow(checkPosition,float2(sw,sh));
    if (any(abs(compute-raster)>.001)) return float4(1,0,1,1);
    if (raster.w==0) return float4(.1,.25,.8,1);
    if (raster.y>=1) return float4(1,.7,0,1);
    return raster.z>.5 ? float4(.1,.9,.35,1) : float4(.75,.1,.06,1);
  }
  float3 n = normalize(i.normal) * (frontFace ? 1.0 : -1.0);
  float3 vertexNormal = n;
  float3 receiverNormal = ReceiverNormal(i.worldPos, n);
  // Paged samples were classified by geometric triangle orientation.
  float3 geometric = cross(ddx(i.worldPos),ddy(i.worldPos));
  float3 pageNormal = dot(geometric,geometric) > 1e-18
      ? normalize(geometric) * (dot(geometric,n) < 0 ? -1 : 1) : receiverNormal;
  if (surfaceOwner.z & 2u) receiverNormal = pageNormal;
  float3 shadowPlane=pageNormal;
  [branch] if (shell) {
    // Uniform per draw. Keep receiver-plane depth correction on the
    // rasterized triangle, independent of the high frequency normal map.
    float3 g=cross(ddx(shadowPosition),ddy(shadowPosition));
    if (dot(g,g)>1e-18) shadowPlane=normalize(g)*(dot(g,n)<0 ? -1 : 1);
  }
  // Use the exact plane for correction only where the triangle moved.
  // Keep the original smooth normal offset even at a displaced edge.
  float3 offset=shadowPosition-i.worldPos;
  float3 localPlane=shell && any(abs(offset)+fwidth(offset)>0) ? shadowPlane : receiverNormal;
  if (sunView > 5.5) {
    float3 side = frontFace ? float3(0.1,0.9,0.75) : float3(1,0.35,0.08);
    return float4(side * (surfaceOwner.y != 0u ? 0.45 : 1.0),1);
  }
  if (sunView > 3.5) return float4(InspectSun(shadowPosition,shadowPlane,sunView > 4.5),1);
  float4 layerWeights;
  RockReliefHit relief;
  Surface surface=ReadSurface(i,n,pageNormal,layerWeights,relief);
  // All material layers have reconverged. Do this before per-light branches,
  // reflection eligibility, and GI lookups so every path uses the same width.
  [branch] if (filterSpecular) {
    surface.roughness=FilterSpecularRoughness(surface.roughness,surface.normal);
#ifndef CARVER_OPAQUE
    opacity=SurfaceOpacity(opacity);
#endif
  }
  if (audit==-7 || audit==-10 || audit==-11) {
    float4 w=layerWeights;
    float exposed=(1-w.z)*(1-w.w);
    if (audit==-7) return float4(w.yyy*exposed,1);
    if (audit==-11) return float4(w.xxx*(1-w.y)*exposed,1);
    float3 color=DetailPageColor(matLayers);
    if (w.x>0) color=lerp(color,DetailPageColor(cliffLayers),w.x);
    if (w.y>0) color=lerp(color,DetailPageColor(snowLayers),w.y);
    if (w.z>0) color=lerp(color,DetailPageColor(coat0.layers),w.z);
    if (w.w>0) color=lerp(color,DetailPageColor(coat1.layers),w.w);
    return float4(color,1);
  }
  if (audit==-12) return float4(ScreenOcclusion(i.pos).xxx,1);
  if (audit==-8) return float4(.5+.5*surface.normal,1);
  if (audit==-9) return float4(surface.roughness.xxx,1);
  // Keep draft views on the regular culling, depth and material paths.
  // Camera rays are parallel, so omit the eye-dependent lighting passes.
  if (frame.sunColor.w<0) {
    float3 draft=surface.base;
    if (frame.params.w>.5 && materialFlags.x>.5 && materialFlags.y<.5) {
      draft*=1-.35*TriplanarGrid(i.worldPos,n,1);
      draft*=1-.55*TriplanarGrid(i.worldPos,n,10);
    }
    return float4(draft,opacity);
  }
  if (materialFlags.y > 0.5 && audit>-4) return float4(surface.base, opacity);
  // skyParams.z = 1 sky visibility, 2 surfel bounce, 3 probe bounce,
  // 4 probe bounce plus ambient sky. Never decode a surfel atlas as probes.
  SurfaceBounce surfaceLight = (SurfaceBounce)0;
  [branch] if(staticGI) {
    [branch] if((mode<.5 && frame.surfaceScale.w>0) || mode>4.5 || (mode>1.5 && mode<2.5))
      surfaceLight=StaticDiffuse(i.worldPos,vertexNormal);
    if(mode>4.5 || (mode>1.5 && mode<2.5)) {
      if(mode==13) {
        if(surfaceLight.coverage>0) return float4(0,surfaceLight.coverage,0,1);
        if(surfaceLight.reconstruction==3) return float4(1,0,0,1); // slab
        if(surfaceLight.reconstruction==2) return float4(1,1,0,1); // moments or weight
        if(surfaceLight.reconstruction==1) return float4(0,0,1,1); // inactive
        return float4(1,0,1,1); // outside grid or hemisphere
      }
      if(surfaceLight.coverage<=0) return float4(1,0,1,1);
      if(mode==16) return float4(1-surfaceLight.coverage,surfaceLight.coverage,.2,1);
      return float4(ToDisplay(surfaceLight.irradiance,frame.params.x),1);
    }
  } else if (mode < 0.5 || mode > 4.5 || (mode > 1.5 && mode < 2.5)) {
    // Only the projected contribution needs a chart normal.
    float3 chartNormal=(frame.surfaceMin.w > 1.5 && frame.surfaceMin.w < 3.5) || frame.surfaceMin.w > 4.5 ? pageNormal : receiverNormal;
    surfaceLight = SampleSurface(i.worldPos,chartNormal,i.objectId,i.anchorA,i.anchorB,i.traced,
        i.anchorA.a>0 && (i.objectId!=0 || ClusterIsParent(i.detail)));
  }
  if (mode==18 || mode==19) {
    if(frame.surfaceMin.w<4.5 || materialFlags.w<.5) return float4(.25,.25,.25,1);
    if(surfaceLight.coverage<=0) return float4(1,0,1,1);
    float3 rgb=surfaceLight.irradiance;
    if(mode==19) return float4(rgb,1);
    float peak=max(rgb.r,max(rgb.g,rgb.b));
    if(peak<=0) return float4(0,0,0,1);
    if(peak<.00025) return float4(.15,.45,1,1);
    if(peak<.01) return float4(.1,.94,.78,1);
    return float4(1,.82,.2,1);
  }
  if (mode == 16) {
    uint source=surfaceLight.reconstruction;
    if(source==TILE_VERTEX) return float4(.12,.63,1,1);
    if(source==TILE_PRIMARY) return float4(.12,.91,.34,1);
    if(source==TILE_DETAIL) return float4(.1,.79,1,1);
    if(source==TILE_NEIGHBOUR) return float4(.58,.34,1,1);
    if(source==TILE_PARTIAL) return float4(1,.75,.05,1);
    if(source==TILE_REJECTED) return float4(1,.16,.07,1);
    if(source==TILE_MISSING) return float4(1,0,1,1);
    return float4(.25,.25,.25,1);
  }
  if (mode > 9.5) {
    if (frame.surfaceMin.w < 4.5) return float4(.15,.05,.18,1);
    if (mode > 12.5 && mode < 13.5) {
      Indirect probe = SkyLight(i.worldPos + n * frame.skyParams.w);
      float3 fallback = frame.sunColor.rgb * frame.sunDir.w * probe.reflected * frame.skyVolumeScale.w;
      return float4(ToDisplay(lerp(fallback,surfaceLight.irradiance,surfaceLight.coverage),frame.params.x),1);
    }
    if (surfaceLight.coverage <= 0) return float4(1,0,1,1);
    if (mode > 14.5) {
      float error = saturate(4 * sqrt(max(0,surfaceLight.irradiance.r))*frame.params.x);
      return float4(error,sqrt(error)*(1-error),1-error,1);
    }
    if (mode > 13.5) {
      uint axis = surfaceLight.projection;
      float3 q = (i.worldPos-frame.surfaceMin.xyz)*frame.surfaceScale.x;
      float2 tileUV = axis==2 ? q.xy : axis==1 ? q.zx : q.yz;
      float2 edge = abs(frac(tileUV)-.5);
      float2 grid = smoothstep(.5-max(fwidth(tileUV),.001),.5,edge);
      float density = saturate(log2(1+frame.surfaceScale.x)*.35);
      return float4(lerp(float3(.09,density,.85-density*.5),float3(1,.85,.5),max(grid.x,grid.y)),1);
    }
    return float4(ToDisplay(surfaceLight.irradiance,frame.params.x),1);
  }
  if (mode > 4.5) {
    if (frame.surfaceMin.w < 0.5) return float4(1,0,1,1);
    float coverage = saturate(surfaceLight.coverage);
    if (mode > 8.5)
      return float4(lerp(float3(.05,.09,.18),float3(.98,.78,.22),coverage),1);
    if (mode > 7.5) {
      if (frame.surfaceMin.w < 1.5) return float4(1,0,1,1);
      return float4(lerp(float3(.65,.08,.03),float3(.05,.95,.6),coverage),1);
    }
    if (mode < 5.5) return float4(coverage.xxx,1);
    if (mode < 6.5) return float4(1-coverage,0,coverage,1);
    float3 cell = (i.worldPos-frame.surfaceMin.xyz)*frame.surfaceScale.xyz;
    if (frame.surfaceMin.w > 1.5) cell = (i.worldPos-frame.surfaceMin.xyz)*frame.surfaceScale.x;
    float3 edge = abs(frac(cell)-0.5);
    float3 grid = smoothstep(0.5-max(fwidth(cell),0.001),0.5,edge);
    float3 visible = grid*(1-abs(pageNormal));
    return float4(lerp(float3(.08,.2,.24),float3(1,.8,.3),max(visible.x,max(visible.y,visible.z))),1);
  }
  if (mode > 1.5 && mode < 2.5) {
    if (frame.surfaceMin.w < 0.5) return float4(0.04,0.04,0.04,1);
    if (surfaceLight.coverage <= 0) return float4(1,0,1,1);
    return float4(ToDisplay(surfaceLight.irradiance,frame.params.x),1);
  }
  if (mode > 2.5 && frame.skyVolumeMin.w < 0.5) return float4(0.04,0.04,0.04,1);
  float3 base = surface.base;
  if (frame.params.w > 0.5 && materialFlags.x > 0.5) {
    base *= 1.0 - 0.35 * TriplanarGrid(i.worldPos, n, 1.0);
    base *= 1.0 - 0.55 * TriplanarGrid(i.worldPos, n, 10.0);
  }

  // Scale the normal bias with the probe spacing near thin walls.
  Indirect vol = SkyLight(i.worldPos + n * frame.skyParams.w,!staticGI || mode>2.5);
  float skySeen = max(vol.sky, frame.skyParams.x);
  if (mode > 2.5) {
    if (vol.validity < 0.001) return float4(1,0,1,1);
    float3 indirect = frame.sunColor.rgb * frame.sunDir.w * vol.reflected * frame.skyVolumeScale.w;
    if (mode > 3.5)
      indirect += lerp(frame.ground.rgb,frame.skyTop.rgb,n.y*0.5+0.5) * frame.params.y * skySeen;
    [loop] for (uint j = 0; j < (uint)frame.params.z; ++j) {
      bool unused;
      indirect += LocalBounce(ReadLamp(j,unused),vol,BounceGeometry(vol,i.worldPos,receiverNormal));
    }
    return float4(ToDisplay(indirect,frame.params.x),1);
  }
  // Debug view: square root, so the few percent of sky under a skylight shows.
  if (mode > 0.5) { float s = sqrt(skySeen); return float4(s, s, s, 1.0); }

  float3 sky = lerp(frame.ground.rgb, frame.skyTop.rgb, n.y * 0.5 + 0.5);
  // The probe sky already includes AO. Limit it with near-field surface
  // accessibility instead of multiplying two occlusion factors.
  float cappedSky = max(frame.skyParams.x,min(skySeen,surfaceLight.accessibility));
  float skyVisibility=lerp(skySeen,cappedSky,surfaceLight.coverage);
  surface.base=base;
  n=surface.normal;
  float3 viewDir=normalize(frame.cameraPos.xyz-shadowPosition);
  float3 direct=0;
  float reliefStart=-1;
  // A disabled sun contributes nothing, including on exposed cut surfaces.
  // The uniform condition preserves quad derivatives and the shadow views.
  [branch] if (frame.sunDir.w!=0 || sunView!=0) {
    float ndotl = saturate(dot(n, frame.sunDir.xyz));
    bool mapped = false;
    float pcss = 0;
    bool blocked=surfaceOwner.y!=0u;
    if (!blocked && (surfaceOwner.z&1u)!=0u && ndotl>0 && sunView<1.5)
      blocked=Contained(shadowPosition,frame.sunDir.xyz,frame.sunFilter.w);
    // Smooth Carver cuts carry interpolated SDF normals. At grazing angles
    // they can face the sun while a single facet faces away. Test the map
    // there too, with a stable receiver plane at the terminator.
    bool brush=(surfaceOwner.z&2u)!=0u;
    float facing=dot(vertexNormal,frame.sunDir.xyz);
    float alignment=dot(vertexNormal,shadowPlane);
    float curved=0;
    if (brush || materialFlags.z>.5) {
      float3 slope=fwidth(i.normal);
      if (dot(slope,slope)>1e-12)
        curved=brush ? 1.0 : smoothstep(.866,.94,alignment);
    }
    if ((!blocked && ndotl > 0) || sunView > 1.5) {
      bool smoothFacing = (brush || curved>0) && alignment>.866 && facing>0;
      float3 offsetNormal=shadowPlane;
      if(!brush && curved>0) offsetNormal=normalize(lerp(shadowPlane,vertexNormal,curved));
      float3 plane=shadowPlane;
      if (!brush && smoothFacing) {
        // Use the interpolated field normal only where the facet slope
        // exceeds the correction limit. Never use the material normal.
        float facet=SunFacetWeight(dot(shadowPlane,frame.sunDir.xyz));
        plane=normalize(lerp(vertexNormal,shadowPlane,facet));
      }
      pcss = SunVisibility(shadowPosition, plane, offsetNormal, smoothFacing, mapped);
    }
    if (sunView > 2.5) return float4(vol.sun.xxx,1);
    if (sunView > 1.5) return mapped ? float4(pcss.xxx,1) : float4(1,0,1,1);
    // Carver can prove an entire chunk has no path to exterior air.
    // Keep raw PCSS available in debug. Local lights still reach the interior.
    float sun = blocked ? 0.0 : ndotl * pcss;
    // Ease only the grazing terminator. Flat cut planes retain their
    // exact response and a steep normal discontinuity gets no smoothing.
    sun *= lerp(1.0,smoothstep(0,.2,facing),curved);
    [branch] if (sun>0 && frame.sunDir.w>0 && frame.shadow.x>0 && relief.weight>0 && audit==0)
      sun*=ReliefVisibility(relief,vertexNormal,frame.sunDir.xyz,1e6,reliefStart,false);
    [branch] if (occlusionView.w>0 && sun>0) sun*=contactMap.Load(int3(i.pos.xy,0)).x;
    if (sunView > 0.5) return float4(lerp(float3(0.05, 0.08, 0.2), float3(1.0, 0.95, 0.8), sun), 1.0);  // debug view
    direct = CloudSunlight(shadowPosition) * SunTint(shadowPosition) * frame.sunColor.rgb * frame.sunDir.w * sun * DirectBRDF(surface,viewDir,frame.sunDir.xyz);
  }
  // The bake applies ambient occlusion to sky and reflected sunlight only.
  float3 fallback = frame.sunColor.rgb * frame.sunDir.w * vol.reflected * frame.skyVolumeScale.w;
  float3 bounce=staticGI ? surfaceLight.irradiance :
                           lerp(fallback,surfaceLight.irradiance,surfaceLight.coverage);

  uint count = (uint)frame.params.z;
  float2 geometry=0;
  [branch] if(count && !staticGI && !frame.localDebug.y)
    geometry=BounceGeometry(vol,i.worldPos,receiverNormal);
  bool bounceEnabled=geometry.y>0;
  // The two-light path has no cluster buffers. Avoid building unused
  // receiver and donor grid coordinates for those frames.
  int cell=-1,donor=-1;
  [branch] if(count>2) {
    cell=ViewCluster(shadowPosition);
    donor=bounceEnabled ? Cluster(vol.position) : cell;
  }
  uint overlap=0,litCount=0,shadowCount=0,occupancy=0;
  bool inspectRelief=audit==10;
  float reliefLoss=-1;
  bool traceLocal=relief.weight>0 && !frame.localDebug.z && (audit==0 || inspectRelief);
  float3 lampContact=1;
  [branch] if(contactLamps.w>0)
    lampContact=lerp(1,contactMap.Load(int3(i.pos.xy,0)).yzw,contactStrength.xyz);
#ifdef CARVER_LAMP_MASK
  // These draws follow the complete depth pass, so the pixel is this surface.
  float4 lampShadow[3]={(float4)1,(float4)1,(float4)1};
  [branch] if(maskedLamps[0].x>=0) lampShadow[0]=lampMap.Load(int4(i.pos.xy,0,0));
  [branch] if(maskedLamps[1].x>=0) lampShadow[1]=lampMap.Load(int4(i.pos.xy,1,0));
  [branch] if(maskedLamps[2].x>=0) lampShadow[2]=lampMap.Load(int4(i.pos.xy,2,0));
#endif
  // Visit each index once. A donor-only bit cannot trigger direct PCSS.
  [loop] for(uint word=0;word*32<count;++word) {
    uint surfaceBits=LightMask(cell,word,count);
    uint donorBits=0;
    if(bounceEnabled) donorBits=donor==cell ? surfaceBits : LightMask(donor,word,count);
    occupancy+=countbits(surfaceBits);
    uint bits=surfaceBits|donorBits;
    [loop] while(bits) {
      uint offset=firstbitlow(bits);
      uint li=word*32+offset;
      bits&=bits-1;
      if(li>=count) break;
      bool heightFieldShadows;
      GpuLight L=ReadLamp(li,heightFieldShadows);
      if (L.colorIntensity.w<=0 || !any(L.colorIntensity.rgb>0)) continue;
      if ((donorBits>>offset)&1u) {
        float w=DynamicBounceWeight(surfaceLight.coverage,li,frame.transport.z,frame.transport.w);
        if(w>0) bounce+=w*LocalBounce(L,vol,geometry);
      }
      if (frame.localDebug.x || !((surfaceBits>>offset)&1u)) continue;
      float3 toLight = L.positionRange.xyz - shadowPosition;
      // Bounce has a different receiver. Cull only the direct term here.
      float d2=dot(toLight,toLight);
      float range2=L.positionRange.w*L.positionRange.w;
      if (d2>=range2) continue;
      ++overlap;
      if(dot(n,toLight)<=0) continue;
      float3 l=toLight*rsqrt(max(d2,1e-8));
      float ratio=d2/range2;
      float window=saturate(1-ratio*ratio);
      float atten=window*window/(d2+1);
      float spot = 1.0;
      if (L.direction.w > -1.0) spot = smoothstep(L.direction.w, L.extra.x, dot(-l, L.direction.xyz));
      float cosine = saturate(dot(n, l));
      if (cosine <= 0 || atten <= 0 || spot <= 0) continue;
      ++litCount;
      float visibility = 1;
      [branch] if (!frame.localDebug.z && L.extra.y>=1) {
        ++shadowCount;
#ifdef CARVER_LAMP_MASK
        const bool4 first=int(li)==maskedLamps[0],second=int(li)==maskedLamps[1],third=int(li)==maskedLamps[2];
        [branch] if(any(first|second|third))
          visibility=dot(select(first,lampShadow[0],(float4)0)+select(second,lampShadow[1],(float4)0)+select(third,lampShadow[2],(float4)0),1);
        else
#endif
        visibility=LocalVisibility(L,shadowPosition,localPlane,receiverNormal,saturate(dot(receiverNormal,l)));
      }
      float strength=LocalShadowStrength(L.extra.y);
      if (visibility<=0 && strength>=1) continue;
      // Trace only opted-in contributors that survive range, cone and PCSS.
      // The centre height is shared by the sun and all overlapping lights.
      [branch] if(traceLocal && visibility>0 && heightFieldShadows && dot(vertexNormal,l)>0) {
        float micro=ReliefVisibility(relief,vertexNormal,l,sqrt(d2),reliefStart,true);
        if(inspectRelief) reliefLoss=max(reliefLoss,strength*(1-micro));
        visibility*=micro;
      }
      if(contactLamps.w>0) {
        const bool3 match=int(li)==contactLamps.xyz;
        visibility*=dot(select(match,lampContact,(float3)0),1)+(any(match) ? 0 : 1);
      }
      // Blend combined PCSS and relief once so the transition ends at
      // exactly the unshadowed result when the CPU releases the faces.
      visibility=lerp(1.,visibility,strength);
      direct+=L.colorIntensity.rgb * L.colorIntensity.w * cosine * atten * spot * visibility * DirectBRDF(surface,viewDir,l);
    }
  }
  if(inspectRelief) {
    if(relief.missingHeight) return float4(1,.80,.12,1);
    if(relief.weight<=0) return float4(.19,.19,.19,1);
    if(reliefLoss<0) return float4(.14,.29,.78,1);
    return float4(lerp(float3(.03,.72,.65),float3(1,.32,.04),saturate(reliefLoss)),1);
  }
  if(audit>0) {
    uint modeId=uint(audit);
    float value=modeId==1?overlap:modeId==2?litCount:modeId==3?shadowCount:
                modeId==4?shadowSamples/16.0:occupancy;
    float u=saturate(value/8);
    return float4(saturate(float3(2*u-1,1-abs(2*u-1),min(8*u,2-4*u))),1);
  }

  // Use the continuous air-facing normal for probe visibility on rock.
  // Material normal maps still steer reflection rays independently.
  float3 probeNormal=materialFlags.z>.5 ? vertexNormal : pageNormal;
  // Raw reflection inspection also shades unassigned surfaces. Share this
  // call so the compiler emits one reflection and SSR traversal.
  bool legacy=matPbr.w==0 && materialFlags.z==0;
  // Material maps hold the detail and the depth image the shape. Both see the
  // same creases, so take the darker one instead of the product.
  float opening=ScreenOcclusion(i.pos);
  if (occlusionView.x>0) surface.ao=min(surface.ao,opening);
  float3 ambient;
  [branch] if (legacy && audit>-4) ambient=base*(sky*frame.params.y*skyVisibility+bounce)*BouncedOcclusion(opening,base);
  else ambient=IndirectBRDF(surface,viewDir,skyVisibility,bounce,i.worldPos,probeNormal,surfaceLight.coverage,audit);
  if(audit<=-4) return float4(clamp(ambient,0,60000),1);
  if(audit==-3) return float4(surface.roughness,surface.metal,legacy?1:0,1);
  if(audit<0) return float4(legacy?float3(.15,.15,.15):ambient,1);
  float3 color=direct+ambient+surface.emission;
  float dist = length(frame.cameraPos.xyz - i.worldPos);
  color = Fogged(color,-viewDir,dist,i.pos.xy);
  color = ThroughClouds(color,-viewDir,dist,i.pos.xy);
  return float4(clamp(color,0,60000), opacity);
}
