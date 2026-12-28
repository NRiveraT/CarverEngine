// The surface of water: waves, reflections, the view into the depth, light that
// comes back out of it, and foam. Lamps, shadows, clouds and fog come from the
// shared surface shader.
#define CARVER_WATER 1
#define VSMain MeshVertex
#define PSMain MeshPixel
#include "mesh.hlsl"
#undef VSMain
#undef PSMain
#include "water_point.hlsli"
// WaterPass.inl binds its own images to slots this shader has no use for.
#define behind transmission      // the scene without water, w metres from the eye plane, 0 = sky
#define behindState transmitSampler
#define fields lampMap           // the waves
#define fieldState lampSampler
#define lace detailColors        // the pattern of foam
#define laceState detailColorSampler
#define caustics pages           // light gathered on the ground, one layer per depth
#define causticState pageSampler
#define groundMap occlusionMap   // ground seen from above
#define groundState occlusionSampler
#define foamMap contactMap       // where foam lies
#define foamState contactSampler
#define topMap detailPages       // height of what stands around the water
#define topState detailSampler
#define sheetMap priorScene      // the shallow water of the shore, water_sheet.hlsl
#define sheetState priorSampler
#define rippleMap colorPages      // rings, wakes and splashes, water_ripple.hlsl
#define rippleState colorSampler
#include "water_height.hlsli"

static const float WaterF0=.02;

// ---------------------------------------------------------------------------
// Waves
struct Waves {
  float2 slope;
  float fold; // 1 on flat water, 0 where a crest folds over
  float lost; // mean square slope finer than a pixel
};
float Lost(int band,float level) {
  const float4 a=water.lost[2*band],b=water.lost[2*band+1];
  const float t=clamp(level,0,7);
  const int i=int(t),j=min(i+1,7);
  return lerp(i<4 ? a[i] : b[i-4],j<4 ? a[j] : b[j-4],t-i);
}
// A smooth curve through the texels. Bilinear reading would show them as facets
// on water at one's feet.
float4 Smoothly(float2 uv,int layer) {
  const float2 p=uv*WaterField-.5,base=floor(p),f=p-base;
  const float2 w0=(1-f)*(1-f)*(1-f)/6,w1=(4-6*f*f+3*f*f*f)/6,w3=f*f*f/6,w2=1-w0-w1-w3;
  const float2 g0=w0+w1,g1=w2+w3;
  const float2 a=(base-.5+w1/g0)/WaterField,b=(base+1.5+w3/g1)/WaterField;
  return g0.y*(g0.x*fields.SampleLevel(fieldState,float3(a.x,a.y,layer),0)+g1.x*fields.SampleLevel(fieldState,float3(b.x,a.y,layer),0))
        +g1.y*(g0.x*fields.SampleLevel(fieldState,float3(a.x,b.y,layer),0)+g1.x*fields.SampleLevel(fieldState,float3(b.x,b.y,layer),0));
}
Waves ReadWaves(float2 at,float3 gain,float2 dx,float2 dy) {
  float2 slope=0,stretch=0;
  float shear=0;
  Waves w;
  w.lost=0;
  const float wide=max(length(dx),length(dy)),narrow=max(min(length(dx),length(dy)),wide/8);
  [unroll] for(int band=0;band<3;++band) {
    const float size=water.bands[band];
    const float3 uv=float3(at/size,band);
    float4 s;
    float t=0;
    [branch] if(wide<.75*size/WaterField) {
      s=Smoothly(uv.xy,band+3);
      if(band<2) t=fields.SampleLevel(fieldState,uv,0).w;
    } else {
      s=fields.SampleGrad(fieldState,uv+float3(0,0,3),dx/size,dy/size);
      if(band<2) t=fields.SampleGrad(fieldState,uv,dx/size,dy/size).w;
    }
    slope+=gain[band]*s.xy;
    if(band<2) {
      stretch+=gain[band]*s.zw;
      shear+=gain[band]*t;
    }
    w.lost+=gain[band]*gain[band]*Lost(band,log2(max(narrow*WaterField/size,1e-4)));
  }
  // The smallest ripples are the short waves once more, a few times smaller.
  const float size=water.bands.z/5.3,texel=size/WaterField,seen=saturate(1.6-.6*narrow/texel);
  const float strength=.55*gain.z;
  [branch] if(seen>0) {
    const float2x2 turn=float2x2(.81,-.59,.59,.81);
    const float2 r=mul(turn,at)-water.drift.xy*.11*water.view.z;
    slope+=mul(fields.SampleGrad(fieldState,float3(r/size,5),mul(turn,dx)/size,mul(turn,dy)/size).xy,turn)*(strength*seen);
  }
  w.lost+=strength*strength*(1-seen*seen)*water.taken.w;
  // Slopes of the surface after the sideways motion.
  const float2 a=1+water.bands.w*stretch;
  const float b=water.bands.w*shear;
  w.fold=a.x*a.y-b*b;
  w.slope=float2(a.y*slope.x-b*slope.y,a.x*slope.y-b*slope.x)/max(w.fold,.35);
  return w;
}

// Wind does not blow evenly over a large sea. Gusts roughen it in patches, which
// is what gives distant water its shape.
float Gusts(float2 at,float metres) {
  const float2 from=at-water.drift.xy*water.view.z*3;
  float sum=0;
  [unroll] for(int k=0;k<3;++k) {
    const float2 p=from/float3(410,137,47)[k]*(k==1 ? float2(1,1.3) : 1),i=floor(p),f=p-i,u=f*f*(3-2*f);
    const float4 h=frac(sin(float4(dot(i,float2(127.1,311.7)),dot(i+float2(1,0),float2(127.1,311.7)),
                                   dot(i+float2(0,1),float2(127.1,311.7)),dot(i+1,float2(127.1,311.7))))*43758.5453);
    sum+=float3(.5,.3,.2)[k]*lerp(lerp(h.x,h.y,u.x),lerp(h.z,h.w,u.x),u.y);
  }
  return lerp(1,lerp(.45,1.5,smoothstep(.25,.75,sum)),smoothstep(8,60,metres)*saturate(water.extent.w+.3));
}

// ---------------------------------------------------------------------------
// The picture behind the water
float2 ScreenPixel(float3 p,out float depth) {
  const float4 clip=mul(frame.viewProj,float4(p,1));
  depth=clip.w;
  return frame.fogViewport.xy+(clip.xy/max(clip.w,1e-4)*float2(.5,-.5)+.5)/frame.fogViewport.zw;
}
// Pixels to the nearest edge of the view, negative outside.
float Inside(float2 pixel) {
  const float2 a=pixel-frame.fogViewport.xy,b=1/frame.fogViewport.zw-a;
  return min(min(a.x,a.y),min(b.x,b.y));
}
float3 ViewRay(float2 pixel) {
  const float2 uv=(pixel-frame.fogViewport.xy)*frame.fogViewport.zw;
  const float4 p=mul(frame.invViewProj,float4(uv*float2(2,-2)+float2(-1,1),.5,1));
  return normalize(p.xyz/p.w-frame.cameraPos.xyz);
}
float3 ScenePoint(float2 pixel,float depth) {
  const float3 ray=ViewRay(pixel);
  return frame.cameraPos.xyz+ray*(depth/max(dot(ray,frame.viewProj[3].xyz),1e-3));
}
float3 SceneColor(float2 pixel) {
  float2 size;
  behind.GetDimensions(size.x,size.y);
  const float2 lo=frame.fogViewport.xy+.5,hi=frame.fogViewport.xy+1/frame.fogViewport.zw-.5;
  return behind.SampleLevel(behindState,clamp(pixel,lo,hi)/size,0).rgb;
}
float Dither(float2 pixel) {
  // Interleaved gradient noise, moved each frame for the temporal filter.
  return frac(52.9829189*frac(dot(floor(pixel)+5.588238*float(int(water.view.w)&63),float2(.06711056,.00583715))));
}
// The sky without the sun's disc, which the glitter adds.
float3 SkyAlong(float3 dir,float rough) {
  const float y=saturate(dir.y),wide=.5*rough;
  const float up=.5*(sqrt(y)+sqrt(saturate(y+wide))); // the horizon spreads with the waves
  float3 c=lerp(frame.skyHorizon.rgb,frame.skyTop.rgb,up);
  // Under the atmosphere the water mirrors the sky as it is drawn.
  [branch] if(frame.ground.w>0) {
    const float3 low=normalize(float3(dir.x,y,dir.z)+float3(1e-5,0,0));
    c=.5*(AirSky(low)+AirSky(normalize(float3(low.x,low.y+wide,low.z))));
  }
  c+=frame.sunColor.rgb*frame.sunDir.w*pow(saturate(dot(dir,frame.sunDir.xyz)),200)*.6;
  return c;
}
float Bright(float3 c) {return dot(c,float3(.2126,.7152,.0722));}

// What a ray meets, as far as the picture shows it. rgb, w how sure. leaves is
// the pixel where the ray leaves the picture.
float4 Mirrored(float3 from,float3 ray,float jitter,float spread,out float2 leaves) {
  const float4 a=mul(frame.viewProj,float4(from,1)),d=mul(frame.viewProj,float4(ray,0));
  float far=4000;
  if(d.w<0) far=min(far,(a.w-.06)/-d.w);
  // Where the ray leaves the picture.
  const float4 room=float4(a.w-a.x,a.w+a.x,a.w-a.y,a.w+a.y),rate=float4(d.w-d.x,d.w+d.x,d.w-d.y,d.w+d.y);
  [unroll] for(int side=0;side<4;++side) if(rate[side]<0) far=min(far,max(room[side],0)/-rate[side]);
  const float4 b=a+far*d;
  const float2 p0=a.xy/a.w,p1=b.xy/max(b.w,1e-4);
  const float k0=1/a.w,k1=1/max(b.w,1e-4);
  const float2 corner=frame.fogViewport.xy,span=1/frame.fogViewport.zw;
  leaves=corner+clamp(p1*float2(.5,-.5)+.5,.002,.998)*span;
  const int steps=int(water.options.x);
  float lo=0,hi=0;
  float4 hit=0;
  bool found=false,open=true;
  [loop] for(int i=0;i<steps;++i) {
    // The last step is the far end. For water at one's feet everything far away
    // lies just before it.
    const float u=(i+jitter)/(steps-1),s=i==steps-1 ? .9999 : min(u*sqrt(u),.9998);
    const float w=1/lerp(k0,k1,s);
    const float2 uv=lerp(p0,p1,s)*float2(.5,-.5)+.5;
    hit=behind.Load(int3(corner+uv*span,0));
    if(open && hit.w>0 && w>=hit.w) {
      float l=lo,h=s;
      [unroll] for(int j=0;j<5;++j) {
        const float m=.5*(l+h);
        const float4 v=behind.Load(int3(corner+(lerp(p0,p1,m)*float2(.5,-.5)+.5)*span,0));
        if(v.w>0 && 1/lerp(k0,k1,m)>=v.w) {h=m; hit=v;}
        else l=m;
      }
      const float at=1/lerp(k0,k1,h),step=abs(at-1/lerp(k0,k1,l));
      if(at-hit.w<.12+.02*hit.w+2*step) {hi=h; found=true; break;}
      open=false;
    } else open=hit.w<=0 || w<hit.w;
    lo=s;
  }
  if(!found) return 0;
  const float w=1/lerp(k0,k1,hi);
  // Waves smear a reflection up and down. The further away the thing, the more.
  const float metres=max((w-a.w)/(abs(d.w)>1e-3 ? d.w : 1e-3),0);
  const float2 uv=lerp(p0,p1,hi)*float2(.5,-.5)+.5,pixel=corner+uv*span;
  const float reach=min(spread*metres/max(w,.1)*water.options.w,90);
  float3 sum=hit.rgb;
  float total=1;
  [branch] if(reach>1) {
    sum=0;
    total=0;
    [unroll] for(int k=0;k<5;++k) {
      const float off=(k-2+.7*(jitter-.5))*.5;
      const float2 q=pixel+float2(0,off*reach);
      if(Inside(q)<1) continue;
      const float4 v=behind.Load(int3(q,0));
      if(v.w>0 && v.w<.6*w) continue; // stands in front
      const float share=exp(-1.2*off*off);
      sum+=share*min(v.rgb,20);
      total+=share;
    }
    if(total<=0) {sum=hit.rgb; total=1;}
  }
  const float2 border=min(uv,1-uv);
  return float4(sum/total,saturate(14*min(border.x,border.y)));
}
// Land that the picture does not show still stands in front of the sky. 1 where
// the ray runs into it. The map of heights is read coarser with distance.
float Hidden(float3 from,float3 ray) {
  if(water.ground.w<=0) return 0;
  const float flat=max(length(ray.xz),1e-3),climb=ray.y/flat;
  const float far=min(110,45/max(climb,.05));
  const float2 start=GroundUV(water,from.xz),along=ray.xz/flat*water.ground.z;
  float2 size;
  float layers,mips;
  topMap.GetDimensions(0,size.x,size.y,layers,mips);
  float open=1,last=.3;
  [loop] for(int k=1;k<=10 && open>.02;++k) {
    const float s=k/10.,next=.3+far*s*s,d=.5*(last+next);
    const float2 uv=start+along*d;
    if(any(uv<0) || any(uv>1)) break;
    const float2 top=topMap.SampleLevel(topState,float3(uv,0),log2(max((next-last)*.8*water.ground.z*size.x,1))).xy;
    open*=1-saturate(1.3*top.y)*smoothstep(-.15,.25,(top.x/max(top.y,.05)-climb*d)/(.3+.08*d));
    last=next;
  }
  return 1-open;
}

// ---------------------------------------------------------------------------
// Light
float3 SunLight(float3 p) {return frame.sunColor.rgb*frame.sunDir.w*CloudSunlight(p);}
float SunOpening(float3 p,float2 noise) {
  const float3 l=frame.sunDir.xyz;
  return frame.shadow.x<.5 ? 1 : SunShadow(FrameSun(),SunSurface(p,l,l),noise,8).lit;
}
#include "water_murk.hlsli"
float3 Fresnel(float cosine,float alpha2) {
  // Bruneton et al. 2010: rough water reflects less at grazing angles.
  const float s=.5*alpha2;
  return WaterF0+(1-WaterF0)*pow(1-cosine,5*exp(-2.69*sqrt(s)))/(1+22.7*pow(max(s,1e-6),.75));
}
float Glint(float3 n,float3 v,float3 l,float a2) {
  // GGX in the engine's light units.
  const float3 h=normalize(v+l);
  const float nv=max(dot(n,v),.001),nl=saturate(dot(n,l)),nh=saturate(dot(n,h)),d=nh*nh*(a2-1)+1;
  const float vis=.5/max(1e-4,nl*sqrt(nv*nv*(1-a2)+a2)+nv*sqrt(nl*nl*(1-a2)+a2));
  return a2/max(d*d,1e-12)*vis*nl*(WaterF0+(1-WaterF0)*pow(1-saturate(dot(v,h)),5));
}

// ---------------------------------------------------------------------------
// What people and things in the water do to it
struct Wake {
  float2 slope,foam; // foam: fresh, and what is left of it later
};
Wake ReadWake(float2 at,float2 dx,float2 dy) {
  Wake o=(Wake)0;
  const float e=water.ripples.w;
  const float2 uv=(at-water.ripples.xy)*water.ripples.z,border=min(uv,1-uv);
  const float share=e>0 ? smoothstep(0,.06,min(border.x,border.y)) : 0;
  [branch] if(share>0) {
    dx*=water.ripples.z;
    dy*=water.ripples.z;
    const float4 l=rippleMap.SampleGrad(rippleState,float3(uv-float2(e,0),0),dx,dy),r=rippleMap.SampleGrad(rippleState,float3(uv+float2(e,0),0),dx,dy);
    const float4 u=rippleMap.SampleGrad(rippleState,float3(uv-float2(0,e),0),dx,dy),d=rippleMap.SampleGrad(rippleState,float3(uv+float2(0,e),0),dx,dy);
    o.slope=share*float2(r.x-l.x,d.x-u.x)*water.ripples.z/(2*e);
    o.foam=share*.25*(l.zw+r.zw+u.zw+d.zw);
  }
  return o;
}

// ---------------------------------------------------------------------------
// Foam
struct Foam {
  float cover,thick;
  float2 slope;
};
Foam ReadFoam(float2 at,float fold,float2 beaten,float2 dx,float2 dy,bool front) {
  Foam o=(Foam)0;
  float fresh=saturate((.68-fold)*4),old=fresh;
  float2 speed=0;
  if(water.options.z>0) {
    const float2 uv=GroundUV(water,at);
    const float share=GroundShare(water,uv);
    const float4 kept=foamMap.SampleGrad(foamState,uv,dx*water.ground.z,dy*water.ground.z);
    fresh=lerp(fresh,max(kept.x,.5*fresh),share);
    old=lerp(old,kept.y,share);
    // Speeds change from place to place, which would tear the pattern apart.
    speed=share*foamMap.SampleLevel(foamState,uv,log2(max(1.2/water.shore.x,1))).zw;
  }
  fresh=max(fresh,beaten.x);
  old=max(old,beaten.y);
  const float amount=saturate(max(fresh*.95,.62*old)*water.gains.w);
  if(amount<=.015) return o;
  // The pattern is drawn larger the further away it is, so its holes stay wider
  // than a pixel. Two sizes fade into each other, which also hides that it repeats.
  const float tile=1/3.1,ratio=1.43; // metres across, each size is 2^1.43 times the last
  const float2 rest=at-water.drift.xy*water.view.z*.05;
  const float wide=max(length(dx),length(dy));
  const float size=clamp((log2(wide*tile*1024)-1.2)/ratio,0,6),first=floor(size),t=size-first;
  // The water carries it along. Two copies start over in turn, each while it
  // cannot be seen (Vlachos 2010, Water Flow in Portal 2).
  const float period=1.5;
  const bool moves=dot(speed,speed)>.0025;
  float hold=0,high=0,bubbles=0,total=0;
  [loop] for(int copy=0;copy<(moves ? 2 : 1);++copy) {
    const float phase=frac(water.view.z/period+.5*copy);
    const float2 here=moves ? rest-speed*(phase-.5)*period : rest;
    const float part=moves ? 1-abs(2*phase-1) : 1;
    [unroll] for(int k=0;k<2;++k) {
      const float share=part*(k ? t : 1-t);
      float s,c;
      sincos(.64*(first+k),s,c);
      const float2x2 turn=tile*exp2(-ratio*(first+k))*float2x2(c,s,-s,c);
      const float3 a=lace.SampleGrad(laceState,float3(mul(turn,here),0),mul(turn,dx),mul(turn,dy)).rgb;
      hold+=share*a.r;
      high+=share*a.g;
      bubbles+=share*a.b;
      total+=share*share;
    }
  }
  // Mixed patterns have less contrast.
  hold=saturate(.5+(hold-.5)/sqrt(total));
  const float strands=smoothstep(1-amount-.04,1-amount+.10,hold),film=smoothstep(1-amount-.35,1-amount+.05,hold)*(.15+.85*bubbles)*.45;
  o.cover=max(strands,film)*smoothstep(.015,.12,amount);
  // Thin foam is a film of single bubbles, thick foam a white cushion.
  o.thick=saturate(1.2*(amount-1+hold)+.5*fresh*fresh)*(.35+.65*high);
  // Right at the lens one texel covers many pixels and its slope would show as a block.
  const float close=saturate(1.3-size)*smoothstep(.12,.5,min(length(dx),length(dy))*tile*1024);
  // Cushions are round: light falls off towards their edges and between bubbles.
  if(front) o.slope=close*o.cover*clamp(.05*float2(ddx(high)*dy.y-ddy(high)*dx.y,ddy(high)*dx.x-ddx(high)*dy.x)/max(abs(dx.x*dy.y-dx.y*dy.x),1e-9),-.7,.7);
  return o;
}

// The scene shows its ground dry and in even light. Under water it gets what the
// surface lets through, gathered into bright lines. sun, sky and lamps are the
// light that the dry ground had, net is the lamps' light after the waves.
float3 Sunken(float3 bed,float3 at,float drop,float3 sun,float3 sky,float3 lamps,float3 net,float footprint) {
  const float3 loss=.5*water.taken.rgb;
  const float mu=max(water.inward.y,.3);
  const float3 dry=max(sun+sky+lamps,1e-4);
  const float gathered=Gathered(at.xz+water.inward.xz/mu*drop,drop,footprint);
  return bed*((sun*gathered*exp(-loss*drop/mu)+sky*exp(-1.2*loss*drop)+net*exp(-1.1*loss*drop))/dry);
}
#ifdef WATER_UNDER
float4 PSMain(float4 pos : SV_Position) : SV_Target0 {
  if(frame.sunColor.w<0) discard; // draft views
  const float3 eye=frame.cameraPos.xyz,ray=ViewRay(pos.xy);
  const float3 lens=eye+ray*(water.view.x/max(dot(ray,frame.viewProj[3].xyz),1e-3));
  if(!Within(water,lens.xz)) discard;
  // A cave under the bed of the water is dry.
  if(water.ground.w>0) {
    const float2 uv=GroundUV(water,eye.xz);
    if(GroundShare(water,uv)>.5 && groundMap.SampleLevel(groundState,uv,0).x+water.extent.z>eye.y+.05) discard;
  }
  if(lens.y>SurfaceHeight(water,lens.xz)) discard;
  const float jitter=Dither(pos.xy);
  const float4 scene=behind.Load(int3(pos.xy,0));
  float3 color=0;
  float metres=400;
  if(scene.w>0) {
    const float3 at=ScenePoint(pos.xy,scene.w),up=float3(0,1,0);
    metres=length(at-eye);
    color=scene.rgb;
    const float drop=water.extent.z-at.y;
    if(drop>0) {
      const float opening=frame.sunDir.w>0 ? SunOpening(at+.04*frame.sunDir.xyz,ShadowNoise(at,up,.01)) : 0;
      const Indirect probe=SkyLight(at+up*(frame.skyParams.w+.1));
      const float3 sky=SkyOnGround()*max(probe.sky,frame.skyParams.x)+probe.reflected*frame.skyVolumeScale.w+1e-4;
      color=Sunken(color,at,drop,SunLight(at)*opening*saturate(frame.sunDir.y),sky,0,0,metres/water.options.w);
    }
  }
  const Murk murk=Through(eye,ray,metres,jitter,10);
  return float4(clamp(color*murk.left+murk.added,0,60000),1);
}
#else
[earlydepthstencil]
float4 PSMain(WaterPoint i,bool front : SV_IsFrontFace) : SV_Target0 {
  const float3 eye=frame.cameraPos.xyz,up=float3(0,1,0);
  if(frame.sunColor.w<0) return float4(water.deep.rgb*2+float3(.01,.02,.03),1); // draft views
  const float metres=length(eye-i.world);
  const float3 v=(eye-i.world)/max(metres,1e-4);
  const float jitter=Dither(i.pos.xy);
  const float2 dx=ddx(i.at),dy=ddy(i.at);
  float shoal=100,shore=0; // metres of water below, from the ground map, and how much the shore's own waves count
  float4 sheet=0;
  if(water.ground.w>0) {
    const float2 uv=GroundUV(water,i.at);
    const float share=GroundShare(water,uv);
    if(share>0) {
      shoal=lerp(shoal,-groundMap.SampleLevel(groundState,uv,log2(1.9/water.shore.x)).x,share);
      shore=share*ShoreShare(water,shoal);
      if(shore>0) sheet=sheetMap.SampleGrad(sheetState,uv,dx*water.ground.z,dy*water.ground.z);
    }
  }
  const float3 gain=WaterGain(water,shoal)*OpenWaves(shore,sheet.y)*float3(1,Gusts(i.at,metres),Gusts(i.at+500,metres));
  Waves waves=ReadWaves(i.at,gain,dx,dy);
  const Wake wake=ReadWake(i.at,dx,dy);
  waves.slope+=shore*sheet.zw+wake.slope;

  // The scene straight behind this pixel.
  const float own=dot(i.world-eye,frame.viewProj[3].xyz);
  const float4 straight=behind.Load(int3(i.pos.xy,0));
  const bool ends=straight.w>0;
  const float3 below=ScenePoint(i.pos.xy,ends ? max(straight.w,own) : own+400);
  const float gap=ends ? length(below-i.world) : 400;
  // A meniscus: water climbs up what stands in it, about a centimetre wide and never thinner than a pixel.
  const float2 side=below.xz-i.world.xz;
  const float across=length(side),rim=max(.01,2*min(length(dx),length(dy)));
  if(front && ends) waves.slope+=side/max(across,1e-5)*sqrt(.01/rim)*exp(-across/rim)*smoothstep(.1,.3,length(v.xz));
  const Foam foam=ReadFoam(i.at,waves.fold,wake.foam,dx,dy,front);

  const float2 slope=waves.slope*(1-foam.cover*(.35+.5*foam.thick))-foam.slope;
  float3 n=normalize(float3(-slope.x,1,-slope.y));
  const float lost=waves.lost;
  const float alpha2=saturate(water.drift.w*water.drift.w+lost);
  const float flatNV=max(dot(n,v)*(front ? 1 : -1),.001);
  if(!front) n=-n;
  else {
    // Waves too small to see still turn towards the eye where the view is flat.
    const float2 side=v.xz*rsqrt(max(dot(v.xz,v.xz),1e-8));
    const float lean=min(.5*lost/max(v.y,.01),1.25*sqrt(.5*lost));
    n=normalize(n+float3(side.x,0,side.y)*lean);
  }
  const float facing=dot(n,v);
  if(facing<.02) n=normalize(n+(.02-facing)*1.02*v);

  const float3 sun=frame.sunDir.xyz,power=frame.sunDir.w>0 ? SunLight(i.world) : 0;
  const float2 noise=ShadowNoise(i.world,up,min(length(ddx(i.world)),length(ddy(i.world))));
  const float opening=frame.sunDir.w>0 ? SunOpening(i.world+.03*up,noise) : 0;
  const Indirect probe=SkyLight(i.world+up*(frame.skyParams.w+.1));
  const float sky=max(probe.sky,frame.skyParams.x);
  const float3 around=probe.reflected*frame.skyVolumeScale.w;
  const float3 fromSky=SkyOnGround()*sky+around;
  const float3 fromSun=power*opening*saturate(sun.y);

  // Reflection. What the picture does not show comes from the reflection
  // captures, and without those from the sky.
  const float rough=sqrt(sqrt(alpha2));
  float3 r=reflect(-v,n);
  r=normalize(float3(r.x,max(abs(r.y),.004),r.z));
  const float3 rock=.22*(frame.ground.rgb*frame.params.y+.5*fromSky+.35*power*saturate(sun.y));
  const float3 open=SkyAlong(r,sqrt(alpha2));
  float3 mirrored=lerp(rock,open,saturate(lerp(sky*sky,1,.6*r.y*sky)));
  float known=0;
  [branch] if(frame.lightAudit.z>0)
    mirrored=LocalReflection(i.world+.05*up,up,r,rough,mirrored,open,0,known);
  if(front) {
    float2 leaves;
    const float4 seen=Mirrored(i.world+.02*n,r,.3+.7*jitter,sqrt(lost),leaves);
    if(seen.w<1) {
      // The sky in the picture has clouds.
      const float4 q=mul(frame.viewProj,float4(r,0));
      const float2 uv=q.xy/max(q.w,1e-4)*float2(.5,-.5)+.5,edge=min(uv,1-uv);
      if(q.w>0 && all(edge>0)) {
        const float4 s=behind.Load(int3(frame.fogViewport.xy+uv/frame.fogViewport.zw,0));
        const float brightest=2.5*Bright(frame.skyHorizon.rgb)+.6*Bright(power);
        if(s.w<=0) mirrored=lerp(mirrored,s.rgb*min(1,brightest/max(Bright(s.rgb),1e-3)),saturate(9*min(edge.x,edge.y))*saturate(1-1.5*rough*rough));
      }
      // Land outside the picture looks like the land at its edge.
      const float hidden=Hidden(i.world,r)*(1-known);
      if(hidden>0) {
        const float4 rim=behind.Load(int3(leaves,0));
        mirrored=lerp(mirrored,rim.w>0 ? lerp(rock,min(rim.rgb,20),.7) : rock,hidden);
      }
    }
    mirrored=lerp(mirrored,seen.rgb,seen.w);
  }
  float f=Fresnel(flatNV,alpha2).x;

  // The view bends into the water and ends at the ground, or nowhere.
  const float3 deep=water.deep.rgb,loss=.5*water.taken.rgb;
  float3 body=0;
  float inside=opening; // sunlight where the water sends it back
  float3 into=refract(-v,n,1/1.333);
  float reach=400,drop=400;
  float3 floorAt=i.world+into*reach,bed=0;
  bool seesBed=false;
  if(front) {
    if(ends) {
      drop=max(i.world.y-below.y,0);
      reach=min(drop/max(-into.y,.1),gap);
      bed=straight.rgb;
      floorAt=below;
      seesBed=true;
      float share=1;
      [unroll] for(int k=0;k<3;++k) {
        float z;
        float2 bend=(ScreenPixel(i.world+into*reach,z)-i.pos.xy)*share;
        // Nothing is known outside the picture, so the bend eases off towards its edge.
        bend*=min(1,.4*max(Inside(i.pos.xy),0)/max(length(bend),1e-3));
        const float2 pixel=i.pos.xy+bend;
        const float4 s=behind.Load(int3(pixel,0));
        const float3 at=ScenePoint(pixel,s.w>0 ? s.w : 1);
        // Things in front of the water or above it cannot be seen through it.
        if(Inside(pixel)<1 || s.w<=own || at.y>i.world.y+.02) {share*=.45; continue;}
        bed=SceneColor(pixel);
        floorAt=at;
        drop=max(i.world.y-at.y,0);
        reach=min(drop/max(-into.y,.1),length(at-i.world));
      }
    }
  } else {
    // From below: the world above in a bright circle, a mirror around it.
    const float3 leaves=refract(-v,n,1.333);
    if(dot(leaves,leaves)<.5) f=1;
    else {
      body=SkyAlong(normalize(leaves),.1);
      float far=ends ? max(gap,.5) : 200;
      [unroll] for(int k=0;k<3;++k) {
        float z;
        const float2 pixel=ScreenPixel(i.world+leaves*far,z);
        if(z<=0 || Inside(pixel)<1) break;
        const float4 s=behind.Load(int3(pixel,0));
        if(s.w>0 && s.w<=own) break; // stands in the water, in front of the surface
        body=s.rgb;
        far=s.w>0 ? length(ScenePoint(pixel,s.w)-i.world) : 200;
      }
      f=saturate(WaterF0+(1-WaterF0)*pow(1-saturate(-dot(leaves,n)),5));
    }
    mirrored=Through(i.world,reflect(-v,n),200,jitter,0).added; // the depth below, upside down
  }

  // Lamps shine on the water, into it and onto its ground.
  const float3 bedSun=power*saturate(sun.y),bedSky=fromSky+1e-4;
  float3 lampGlint=0,lampLight=0,bedLamps=0,bedNet=0;
  const float bedMetres=length(floorAt-eye),footprint=bedMetres/water.options.w;
  const uint count=uint(frame.params.z);
  [branch] if(count) {
    const int cell=count>2 ? ViewCluster(i.world) : -1;
    const float a2=max(alpha2,3e-4);
    [loop] for(uint word=0;word*32<count;++word) {
      uint bits=LightMask(cell,word,count);
      [loop] while(bits) {
        const uint li=word*32+firstbitlow(bits);
        bits&=bits-1;
        if(li>=count) break;
        bool heights;
        const GpuLight L=ReadLamp(li,heights);
        if(L.colorIntensity.w<=0) continue;
        const float3 to=L.positionRange.xyz-i.world;
        const float d2=dot(to,to),ratio=d2/(L.positionRange.w*L.positionRange.w);
        if(ratio>=1) continue;
        const float3 l=to*rsqrt(max(d2,1e-8));
        const float window=saturate(1-ratio*ratio);
        float strength=window*window/(d2+1);
        if(L.direction.w>-1) strength*=smoothstep(L.direction.w,L.extra.x,dot(-l,L.direction.xyz));
        if(strength<=0) continue;
        float lit=1;
        [branch] if(!frame.localDebug.z && L.extra.y>=1)
          lit=lerp(1,LocalShadow(L,i.world+.02*up,up,up,saturate(l.y),noise,0).lit,LocalShadowStrength(L.extra.y));
        const float3 light=L.colorIntensity.rgb*(L.colorIntensity.w*strength*lit);
        lampLight+=light*saturate(l.y);
        lampGlint+=light*min(Glint(n,v,l,a2),60);
        if(seesBed && drop>.02 && l.y>0) {
          // Where this lamp's light entered the water.
          const float3 down=refract(-l,up,1/1.333);
          const float3 part=light*saturate(l.y);
          bedLamps+=part;
          bedNet+=part*Gathered(floorAt.xz+down.xz/min(down.y,-.2)*drop,drop,footprint);
        }
      }
    }
  }

  if(front) {
    if(seesBed) {
      // The scene shows its ground dry and in even light.
      const float open2=frame.sunDir.w>0 && Bright(exp(-loss*(reach+drop)))>.01 ? SunOpening(floorAt+.04*up,noise) : 0;
      inside=.5*(opening+open2);
      // Light that leaves water spreads out, and part of it is thrown back.
      // water_wet.hlsl has already darkened the ground.
      const float3 albedo=saturate(bed/max(bedSun*open2+bedSky+bedLamps,1e-4));
      body=Sunken(bed,floorAt,drop,bedSun*open2,bedSky,bedLamps,bedNet,footprint)*(.92/(1-.47*albedo))*exp(-loss*reach);
    }
    // Light that the water itself sends back. It comes from a depth, so the
    // edge of a shadow on water is soft.
    const float steep=-into.y,typical=.8/max(Bright(loss)*(1+steep),.01);
    if(frame.sunDir.w>0 && reach>typical)
      inside=.35*opening+.65*SunOpening(i.world+into*typical*(.35+1.1*jitter),noise);
    const float3 lit=fromSky*(1-exp(-loss*reach*(1+1.2*steep)))+(power*inside*saturate(sun.y)+lampLight)*(1-exp(-loss*reach*(1+steep/max(water.inward.y,.3))));
    body+=deep*lit;
    // Sunlight that shines through a crest.
    const float crest=saturate((i.world.y-water.extent.z)/max(.5*water.deep.w,.05)+.15);
    const float through=pow(saturate(dot(-v,normalize(float3(sun.x,.12,sun.z)))),4)*crest*saturate(1.2-sun.y);
    body+=power*opening*exp(-loss*1.1)*sqrt(deep)*(.16*through*saturate(water.deep.w));
  }

  const float3 glitter=power*opening*min(Glint(n,v,sun,max(alpha2,2.2e-5)),400)*(front ? 1 : 0);
  float3 color=(1-f)*body+f*mirrored+glitter+lampGlint;

  // Foam is a rough white cloud of bubbles. From below it stands in its own shadow.
  const float white=foam.cover*lerp(.72,.97,foam.thick);
  [branch] if(white>.003) {
    // Light wanders far inside it, so it looks soft, and its bubbles see the
    // horizon as much as the sky above.
    const float wrap=saturate((dot(n,sun)+.35)/1.35);
    const float3 pale=.45*(frame.skyHorizon.rgb-frame.skyTop.rgb)*frame.params.y*sky;
    const float3 light=power*opening*wrap+(fromSky+pale)*saturate(.6+.4*n.y)+lampLight;
    color=lerp(color,lerp(float3(.46,.51,.53),float3(.70,.725,.73),foam.thick)*light*(front ? 1 : .22),white);
  }
  // Water runs out thinly over the ground at its edge.
  if(front && ends) color=lerp(straight.rgb,color,smoothstep(0,.03,i.world.y-below.y+.004)*lerp(1,smoothstep(.001,.022,sheet.y),shore));

  if(!front) {
    const Murk murk=Through(eye,-v,metres,jitter,10);
    return float4(clamp(color*murk.left+murk.added,0,60000),1);
  }
  color=Fogged(color,-v,metres,i.pos.xy);
  color=ThroughClouds(color,-v,metres,i.pos.xy);
  return float4(clamp(color,0,60000),1);
}
#endif
