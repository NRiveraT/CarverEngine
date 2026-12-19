// im3d points, lines and triangles. HLSL port of im3d's OpenGL 3.1 example
// shader (examples/OpenGL31/im3d.glsl): vertices are fetched from a storage
// buffer and points/lines are expanded to screen-space quads in the vertex
// shader, so no geometry shader is needed.
//   points:    4-vertex strip per instance (instance = point)
//   lines:     4-vertex strip per instance (instance = line)
//   triangles: plain list, one vertex per vertex

#define kAntialiasing 2.0
#define MODE_TRIANGLES 0
#define MODE_LINES 1
#define MODE_POINTS 2

// Im3d::VertexData: float4 positionSize + uint colour (rgba8, MSB = r), 20 bytes.
[[vk::binding(0, 0)]] ByteAddressBuffer vertexData : register(t0, space0);

[[vk::binding(0, 1)]] cbuffer Im3dUniforms : register(b0, space1) {
  float4x4 viewProj;
  float2 viewport;
  uint mode;
  uint baseVertex;
};

struct VSOut {
  float4 pos : SV_Position;
  float4 color : COLOR0;
  noperspective float2 uv : TEXCOORD0;
  noperspective float edgeDistance : TEXCOORD1;
  noperspective float size : TEXCOORD2;
  nointerpolation uint mode : TEXCOORD3;
};

float4 LoadPositionSize(uint i) { return asfloat(vertexData.Load4((baseVertex + i) * 20)); }
float4 LoadColor(uint i)
{
  uint u = vertexData.Load((baseVertex + i) * 20 + 16);
  return float4((u >> 24) & 0xff, (u >> 16) & 0xff, (u >> 8) & 0xff, u & 0xff) / 255.0;
}

VSOut VSMain(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
  VSOut o = (VSOut)0;
  o.mode = mode;
  // Strip corners: 0 (-1,-1), 1 (1,-1), 2 (-1,1), 3 (1,1).
  float2 corner = float2((vertexId & 1) ? 1.0 : -1.0, (vertexId & 2) ? 1.0 : -1.0);

  if (mode == MODE_POINTS) {
    float4 ps = LoadPositionSize(instanceId);
    o.size = max(ps.w, kAntialiasing);
    o.color = LoadColor(instanceId);
    o.color.a *= smoothstep(0.0, 1.0, o.size / kAntialiasing);
    o.pos = mul(viewProj, float4(ps.xyz, 1.0));
    o.pos.xy += corner * (o.size / viewport) * o.pos.w;
    o.uv = corner * 0.5 + 0.5;
  } else if (mode == MODE_LINES) {
    uint vid0 = instanceId * 2;
    uint vid1 = vid0 + 1;
    uint vid = (vertexId % 2 == 0) ? vid0 : vid1;
    float4 ps = LoadPositionSize(vid);
    o.color = LoadColor(vid);
    o.size = ps.w;
    o.color.a *= smoothstep(0.0, 1.0, o.size / kAntialiasing);
    o.size = max(o.size, kAntialiasing);
    o.edgeDistance = o.size * corner.y;

    float4 pos0 = mul(viewProj, float4(LoadPositionSize(vid0).xyz, 1.0));
    float4 pos1 = mul(viewProj, float4(LoadPositionSize(vid1).xyz, 1.0));
    float2 dir = (pos0.xy / pos0.w) - (pos1.xy / pos1.w);
    dir = normalize(float2(dir.x, dir.y * viewport.y / viewport.x));
    float2 tng = float2(-dir.y, dir.x) * o.size / viewport;
    o.pos = (vertexId % 2 == 0) ? pos0 : pos1;
    o.pos.xy += tng * corner.y * o.pos.w;
  } else {
    float4 ps = LoadPositionSize(vertexId);
    o.color = LoadColor(vertexId);
    o.pos = mul(viewProj, float4(ps.xyz, 1.0));
  }
  return o;
}

float4 PSMain(VSOut i) : SV_Target0
{
  float4 c = i.color;
  if (i.mode == MODE_LINES) {
    float d = abs(i.edgeDistance) / i.size;
    c.a *= smoothstep(1.0, 1.0 - (kAntialiasing / i.size), d);
  } else if (i.mode == MODE_POINTS) {
    float d = length(i.uv - 0.5);
    c.a *= smoothstep(0.5, 0.5 - (kAntialiasing / i.size), d);
  }
  return c;
}
