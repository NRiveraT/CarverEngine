#include "rock_detail.hlsli"
// Restrict the height lookup to the two strongest projections. Drop
// negligible weights, renormalize, and fade out near a three-way tie.
// All channels use the same intersection, including at projection seams.
struct ReliefTrace {
  float2 uv0,uv1,step0,step1;
  float lod,layer,second;
};
float ReliefDepthAt(ReliefTrace r,float t)
{
  float h=detailPages.SampleLevel(detailSampler,float3(r.uv0+t*r.step0,r.layer),r.lod).a;
  [branch] if (r.second>0)
    h=lerp(h,detailPages.SampleLevel(detailSampler,float3(r.uv1+t*r.step1,r.layer),r.lod).a,r.second);
  return 1-h;
}
// Retain the actual camera hit and projection choices. UV scale, rotation,
// page index and authored depth are already in the material uniforms.
struct RockReliefHit {
  float2 uv0,uv1;
  float3 slope;
  int axes; // bits 0..1, 2..3 select projections, bit 4 selects cliff
  float lod,second,weight;
  bool missingHeight;
};
// Parallax can change material coordinates, never coverage. A fit to a
// single triangle cannot determine whether a ray actually leaves the mesh.
float3 RockIntersection(float3 p,float3 n,float3 eye,float3 weather,RockDetail warp,float2 coverage,float paint,
                        float4 baseUV,float4 cliffUV,float3 baseInfo,float3 cliffInfo,float pixelScale,
                        out RockReliefHit relief)
{
  relief=(RockReliefHit)0;
  float3 toEye=eye-p;
  float distance2=dot(toEye,toEye);
  [branch] if (distance2>=144 || distance2<1e-8) return 0;
  bool useCliff=coverage.x>.5;
  float3 info=useCliff ? cliffInfo : baseInfo;
  relief.missingHeight=info.x<0 && info.z<256;
  [branch] if (info.x>=0 || info.z<256) return 0;
  float4 uv=useCliff ? cliffUV : baseUV;
  float3 weights=RockWeights(n,info.y<0);
  int a=MajorAxis(weights);
  float3 rest=weights;
  rest[a]=0;
  int b=MajorAxis(rest);
  float third=max(0,1-weights[a]-weights[b]);
  // Separate layers have unrelated depth origins. Ease into their
  // transition instead of switching abruptly between two different rays.
  float fade=smoothstep(0,.62,abs(2*coverage.x-1))*(1-coverage.y)*(1-paint);
  fade*=1-smoothstep(.06,.26,third);
  fade*=RockFade(sqrt(distance2));
  float depth=-info.x*fade;
  [branch] if (depth<.00025) return 0;
  float3 V=toEye*rsqrt(distance2);
  float facing=saturate(dot(n,V));
  float3 tangent=n*facing-V;
  float rayEnd=RockRayLength(depth,facing);
  [branch] if (rayEnd<=0) return 0;

  float3 origin=RockOrigin(p,weather,info.y);
  float3 ray=tangent;
  if (info.y<0) {
    origin+=warp.offset;
    ray=RockDetailVector(warp,tangent);
  }
  float c=cos(uv.y),s=sin(uv.y);
  float2x2 rot=float2x2(c,-s,s,c)*uv.x;
  ReliefTrace r;
  r.uv0=mul(rot,PlaneUV(origin,a))+uv.zw;
  r.uv1=mul(rot,PlaneUV(origin,b))+uv.zw;
  r.step0=mul(rot,PlaneUV(ray,a));
  r.step1=mul(rot,PlaneUV(ray,b));
  // Project a pixel onto the smooth tangent plane, independent of which
  // triangle owns the pixel. Match the active cache at any page size.
  uint width,height,layers;
  detailPages.GetDimensions(width,height,layers);
  float footprint=sqrt(distance2)/max(1,pixelScale*max(.25,facing));
  float3 stretch=abs(warp.slope);
  if (info.y<0) footprint*=1+max(stretch.x,max(stretch.y,stretch.z));
  r.lod=log2(max(1,footprint*abs(uv.x)*max(width,height)));
  r.layer=info.z-256;
  // A runner-up that trades places with the third axis fades to zero
  // first. At a tie for first both axes contribute exactly half.
  float cutoff=third+.015;
  r.second=saturate((weights[b]-cutoff)/max(.01,weights[a]+weights[b]-2*cutoff));
  // Normalized travel brackets a hit for every opaque height in [0,1].
  // Fixed sample positions avoid changing the whole trace at angle cutoffs.
  const int steps=9;
  float previous=ReliefDepthAt(r,0);
  float travel=rayEnd;
  [loop] for (int k=1;k<=steps;++k) {
    float u=float(k)/steps;
    float gap=ReliefDepthAt(r,rayEnd*u)-u;
    if (gap<=0) {
      float part=saturate(previous/max(previous-gap,1e-8));
      travel=rayEnd*((k-1+part)/steps);
      break;
    }
    previous=gap;
  }
  relief.uv0=r.uv0+r.step0*travel;
  relief.uv1=r.uv1+r.step1*travel;
  relief.slope=info.y<0 ? warp.slope : 0;
  relief.axes=a|(b<<2)|(useCliff ? 16 : 0);
  relief.lod=r.lod;
  relief.second=r.second;
  // The normal component of the bounded camera ray gives the effective
  // depth in metres, including the layer, distance and grazing fades.
  relief.weight=saturate(rayEnd*facing/(-info.x));
  return tangent*travel;
}

// Direct illumination only. Trace toward the light from the visible
// relief hit. The normal here is the same unperturbed normal used by POM.
float ReliefVisibility(RockReliefHit hit,float3 n,float3 lightDir,float lightDistance,inout float start,bool localLight)
{
  float nl=dot(n,lightDir);
  [branch] if (hit.weight<=0 || nl<=0 || nl>=1 || lightDistance<=0) return 1;
  bool cliff=(hit.axes&16)!=0;
  float depth=-(cliff ? cliffEmit.w : matEmit.w)*hit.weight;
  [branch] if (depth<.00025) return 1;
  float4 uv=cliff ? cliffUV : matUV;
  float c=cos(uv.y),s=sin(uv.y);
  float2x2 rot=float2x2(c,-s,s,c)*uv.x;
  float3 tangent=lightDir-n*nl;
  float3 ray=tangent+hit.slope*RockDetailFrame(tangent);
  ReliefTrace r;
  r.uv0=hit.uv0;
  r.uv1=hit.uv1;
  r.step0=mul(rot,PlaneUV(ray,hit.axes&3));
  r.step1=mul(rot,PlaneUV(ray,(hit.axes>>2)&3));
  r.lod=hit.lod;
  r.layer=(cliff ? cliffLayers.z : matLayers.z)-256;
  r.second=hit.second;

  // The secant hit can sit between height texels. Re-read its height at
  // the exact UV and mip to avoid self-occlusion on a flat patch. Stop at
  // the light, the top of the relief, or two relief depths at grazing.
  [branch] if (start<0) start=ReliefDepthAt(r,0);
  float reach=RockTraceReach(depth,start,nl,lightDistance);
  [branch] if (reach<1e-5) return 1;
  float horizon=0;
  // One shared centre lookup. Start with three samples toward the light.
  [loop] for (int k=1;k<=3;++k) {
    float t=reach*(k*(k+.5)/14.0);
    horizon=max(horizon,RockBlockerSlope(depth,start,ReliefDepthAt(r,t),t));
  }
  // Grazing rays can skip a narrow ridge between the hit and the first
  // sample. Interleave three nearer taps only for opted-in local lights.
  // Fade the refinement to avoid a lighting step as a light moves.
  float refine=1-smoothstep(.35,.55,nl);
  [branch] if(localLight && refine>0 && horizon<nl+.05) {
    float fine=horizon;
    const float between[3]={.035,.215,.535};
    [loop] for (int j=0;j<3;++j) {
      float t=reach*between[j];
      fine=max(fine,RockBlockerSlope(depth,start,ReliefDepthAt(r,t),t));
      if(fine>=nl+.05) break;
    }
    return lerp(RockHorizonVisibility(horizon,nl,hit.weight),RockHorizonVisibility(fine,nl,hit.weight),refine);
  }
  return RockHorizonVisibility(horizon,nl,hit.weight);
}
