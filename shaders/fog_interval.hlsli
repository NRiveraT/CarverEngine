// Signed distances along a unit view ray, measured from its closest point
// to the lamp. The caller has already clipped the ray to the range sphere.
// Inside the forward cone iff a + b*t >= cosHalf * sqrt(perp2 + t*t).
float2 FogConeInterval(float2 limits,float perp2,float axisAtClosest,float axisSlope,float cosHalf)
{
  // Reverse negative slopes so the axial distance always increases.
  float a=axisAtClosest, b=abs(axisSlope);
  float2 span=axisSlope<0.f ? float2(-limits.y,-limits.x) : limits;
  float A=(b-cosHalf)*(b+cosHalf);
  float B=a*b;
  float C=a*a-cosHalf*cosHalf*perp2;
  // Squaring produces A*t^2 + 2*B*t + C. Factor the discriminant
  // before evaluating to retain precision on narrow cones.
  float disc=a*a+A*perp2;
  if(A<0.f && (a<=0.f || disc<=0.f)) return float2(0.f,0.f);
  float root=cosHalf*sqrt(max(0.f,disc));

  // For a ray steeper than the cone, only the later root faces forward.
  // For a shallower ray both roots bound the interval. Rationalize the
  // entry root to avoid cancellation as A approaches zero (parallel).
  if(a>0.f) {
    // At a nearly parallel apex B and the discriminant can both underflow.
    span.x=max(span.x,-C/max(B+root,1e-24f));
    if(A<0.f) span.y=min(span.y,-(B+root)/A);
  } else if(A>0.f) {
    span.x=max(span.x,(root-B)/A);
  } else {
    // Parallel and on or behind the apex. Only a generator survives.
    if(a<0.f || perp2>0.f) return float2(0.f,0.f);
    span.x=max(span.x,0.f);
  }
  return axisSlope<0.f ? float2(-span.y,-span.x) : span;
}

// Stable 1-exp(-x) for optically thin pieces of a split segment.
float FogBeamOpacity(float x)
{
  return x<.01f ? x*(1.f-x*(.5f-x/6.f)) : 1.f-exp(-x);
}

// Cumulative mass of an exponential density profile over a normalized
// segment. Evaluate from the dense end so descending rays stay finite.
float FogCumulative(float f,float slope)
{
  f=clamp(f,0.f,1.f);
  float depth=abs(slope);
  if(f==0.f || f==1.f || depth<=1e-6f) return f;
  float ratio=FogBeamOpacity(depth*f)/FogBeamOpacity(depth);
  return slope<0.f ? exp(-depth*(1.f-f))*ratio : ratio;
}

// Fraction of the whole segment's opacity contributed by [a,b], in
// metres from its start. Weights of disjoint partitions sum to one.
float FogBeamWeight(float a,float b,float sigma,float lengthM)
{
  a=max(a,0.f);
  b=min(b,lengthM);
  if(b<=a) return 0.f;
  float tau=sigma*lengthM;
  if(tau<=1e-6f) return (b-a)/lengthM;
  return exp(-sigma*a)*FogBeamOpacity(sigma*(b-a))/FogBeamOpacity(tau);
}

// Split at soft cone boundaries so a thin shoulder gets its own sample.
// The clipped inner cone may touch either end, leaving an empty shoulder.
float2 FogBeamAngles(float2 outerPhi,float2 innerPhi,int i)
{
  float lo=max(outerPhi.x,innerPhi.x), hi=min(outerPhi.y,innerPhi.y);
  if(hi<=lo || (lo==outerPhi.x && hi==outerPhi.y)) {
    float stepPhi=(outerPhi.y-outerPhi.x)*.25f;
    return float2(outerPhi.x+stepPhi*float(i),
                  i==3 ? outerPhi.y : outerPhi.x+stepPhi*float(i+1));
  }
  float mid=.5f*(lo+hi);
  if(i==0) return float2(outerPhi.x,lo);
  if(i==1) return float2(lo,mid);
  if(i==2) return float2(mid,hi);
  return float2(hi,outerPhi.y);
}
