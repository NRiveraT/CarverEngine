// Viewport and scissor cover only the dirty tile. Conventional shadow Z.
float4 VSMain(uint id : SV_VertexID) : SV_Position {
  float2 p=float2((id<<1)&2,id&2)*2-1;
  return float4(p,1,1);
}
void PSMain() {}
