// Scalar math shared by the camera shaders and the CPU regression tests.
float RockFade(float distanceToEye)
{
  return 1.f-smoothstep(4.f,12.f,distanceToEye);
}
float RockShellOffset(float shift,float pad,float snow,float distanceToEye)
{
  return clamp(shift,-pad,pad)*(1.f-snow)*RockFade(distanceToEye);
}
float RockRayLength(float depth,float facing)
{
  // Fade the projected depth at tangency. Never infer a hole from a
  // tangent-plane miss, even when the visible surface curves away.
  return min(.24f,depth/max(.25f,facing))*smoothstep(0.f,.25f,facing);
}
// Heights run downwards from the top of the relief. All distances are
// metres along a normalized light ray. Never trace beyond a local light.
float RockTraceReach(float depth,float start,float nl,float lightDistance)
{
  return min(lightDistance,depth*min(2.f,start/max(nl,1e-5f)));
}
float RockBlockerSlope(float depth,float start,float sampleDepth,float travel)
{
  return (start-sampleDepth-2.f/255.f)*depth/max(travel,1e-6f);
}
float RockHorizonVisibility(float horizon,float nl,float weight)
{
  return 1.f-weight*smoothstep(0.f,.05f,nl)*smoothstep(0.f,.05f,horizon-nl);
}
