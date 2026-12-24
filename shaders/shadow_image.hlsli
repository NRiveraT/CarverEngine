// Shadows as an image, before the surfaces are shaded. The filter runs for one
// pixel in four and the results are blended back over each surface. Where the
// blend cannot hold the shadow, at sharp edges and outlines, it runs again for
// the pixel itself.
//
// The includer declares depthIn and halfIn, defines ShadowValue (one channel per
// light) and
//   ShadowValue Shadows(int2 pixel,ShadowValue wanted,out ShadowValue width)
//       filters the wanted channels. "width" is how many samples of this pass
//       lie between full light and full shade.
//   bool HalfFirst()   whether halfIn was drawn
// "settings.w" is how far a depth may lie off the pixel's plane, as part of it.
//
// The blend is three samples wide. It takes the noise out of a wide edge, but a
// narrow one it would soften or turn into a row of dots.
static const float Narrow=5;       // samples across an edge the blend must not touch
static const float Jump=3.4/Narrow; // no wider edge can change more within the blend

#ifdef HALF_RESOLUTION
// Every second pixel of every second row. A sample on a narrow edge is stored as
// zero, below the darkest shadow, and nothing is blended from it.
ShadowValue PSMain(float4 pos:SV_Position):SV_Target0 {
  const int2 pixel=int2(rect.xy)+2*int2(pos.xy);
  if (depthIn.Load(int3(pixel,0))<=0) return 1;
  ShadowValue width;
  const ShadowValue lit=Shadows(pixel,1,width);
  const ShadowValue narrow=step(1e-3,lit*(1-lit))*step(width,(ShadowValue)Narrow);
  return (1-narrow)*(254*lit+1)/255;
}
#else
float Step(int2 p,int2 way,float centre) {return GoesOn(p,way) ? Depth(p+way)-centre : centre-Depth(p-way);}
ShadowValue PSMain(float4 pos:SV_Position):SV_Target0 {
  const int2 pixel=int2(pos.xy);
  const float centre=depthIn.Load(int3(pixel,0));
  if (centre<=0) return 1;
  ShadowValue width;
  if (!HalfFirst()) return Shadows(pixel,1,width);
  // A tent one and a half samples wide in both directions: three samples across
  // on top of one, two in between. The same blur for every pixel, or the
  // grain left in the samples would show through as a pattern.
  const int2 base=(pixel-int2(rect.xy))>>1,odd=(pixel-int2(rect.xy))&1;
  const int2 last=(int2(rect.zw)-int2(rect.xy)-1)>>1;
  // All reads at once. The driver would wait for each round of a loop.
  ShadowValue samples[9],least=1,most=0;
  int i;
  [unroll] for (i=0;i<9;++i) {
    const int2 side=max(int2(i%3,i/3)-1,odd-1);
    samples[i]=halfIn.Load(int3(clamp(base+side,0,last),0));
    least=min(least,samples[i]);
    most=max(most,samples[i]);
  }
  // Away from the edges of shadows they are all the same. Then one of them on this
  // surface is enough, and the nearest is at most a pixel away.
  [branch] if (all(least==most) && all(least>0) && abs(depthIn.Load(int3(pixel-odd,0))-centre)<=settings.w*centre)
    return (255*least-1)/254;
  // Depth is linear across a plane.
  const float2 slope=float2(Step(pixel,int2(1,0),centre),Step(pixel,int2(0,1),centre));
  ShadowValue low=1,high=0,sum=0;
  float found=0;
  [unroll] for (i=0;i<9;++i) {
    const int2 side=int2(i%3,i/3)-1,at=base+side,away=2*side-odd;
    const float z=depthIn.Load(int3(pixel+away,0));
    const bool counts=all(side>=odd-1) && all(at>=0) && all(at<=last) &&
      abs(z-centre-dot(slope,float2(away)))<=settings.w*centre;
    const ShadowValue value=(255*samples[i]-1)/254;
    const float2 tent=1-abs(float2(away))/3;
    const float weight=counts ? tent.x*tent.y : 0;
    low=min(low,counts ? value : (ShadowValue)1);
    high=max(high,counts ? value : (ShadowValue)0);
    sum+=weight*value;
    found+=weight;
  }
  const ShadowValue blurred=sum/max(found,1e-4);
  const ShadowValue unsure=found<.2 ? (ShadowValue)1 : max(step((ShadowValue)Jump,high-low),step(low,(ShadowValue)-0.002));
  [branch] if (any(unsure>0)) return lerp(blurred,Shadows(pixel,unsure,width),unsure);
  return blurred;
}
#endif
