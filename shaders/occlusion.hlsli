// Shared by the two ambient occlusion passes. A texel of the target stands for
// the scene pixel at texel*scale, so the surface shader can find it exactly.
// Targets hold visibility and distance along the view axis.
[[vk::binding(0,3)]] cbuffer Occlusion : register(b0,space3) {
  float4 ray;     // pixel*ray.xy+ray.zw is the view position at distance one, y down.
                  // The position at any distance in a view without perspective.
  float4 rect;    // first pixel, end pixel of the view
  float4 tuning;  // near, zero without perspective, far, radius (m), strength
  float4 options; // pixels per target texel, thickness (m), pixels per metre at 1 m, frame
};
static const float Sky=60000;
