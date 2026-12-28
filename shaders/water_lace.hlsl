// The pattern of foam, drawn once and repeated. Bubbles gather in a net of
// strands around open holes, and moving water pulls the net out of shape.
// r: how long foam holds on here, spread evenly over 0 to 1, so an amount of
// 0.3 covers three tenths of the water. g: height, for light. b: single bubbles.
float2 Hash(int2 p) {
  uint2 q=uint2(p)*uint2(1597334677u,3812015801u);
  uint h=(q.x^q.y)*1597334677u;
  h^=h>>15;
  h*=2246822519u;
  h^=h>>13;
  return float2(h&65535u,h>>16)/65535.;
}
int2 Wrap(int2 p,int n) {return ((p%n)+n)%n;}
// Distances to the nearest and second nearest point of a jittered grid.
float2 Cells(float2 uv,int n,int seed) {
  const float2 p=uv*n;
  const int2 base=int2(floor(p));
  float2 best=float2(8,8);
  [loop] for(int y=-1;y<=1;++y) [loop] for(int x=-1;x<=1;++x) {
    const int2 cell=base+int2(x,y);
    const float d=length(cell+Hash(Wrap(cell,n)+seed)-p);
    if(d<best.x) best=float2(d,best.x);
    else best.y=min(best.y,d);
  }
  return best;
}
// Smooth noise around 0, x value, yz how it changes along uv.
float3 Noise(float2 uv,int n,int seed) {
  const float2 p=uv*n;
  const int2 base=int2(floor(p));
  const float2 f=p-base,u=f*f*f*(f*(f*6-15)+10),du=30*f*f*(f*(f-2)+1);
  float2 g[4];
  float v[4];
  [unroll] for(int k=0;k<4;++k) {
    const int2 corner=int2(k&1,k>>1);
    const float turn=6.2831853*Hash(Wrap(base+corner,n)+seed).x;
    g[k]=float2(cos(turn),sin(turn));
    v[k]=dot(g[k],f-corner);
  }
  const float bend=v[0]-v[1]-v[2]+v[3];
  const float2 slope=g[0]+u.x*(g[1]-g[0])+u.y*(g[2]-g[0])+u.x*u.y*(g[0]-g[1]-g[2]+g[3])+du*(u.yx*bend+float2(v[1],v[2])-v[0]);
  return 1.5*float3(v[0]+u.x*(v[1]-v[0])+u.y*(v[2]-v[0])+u.x*u.y*bend,slope*n);
}
float Patch(float2 uv,int n,int seed) {return saturate(.5+.75*Noise(uv,n,seed).x);}
// Foam opens in holes that grow until only strands are left between them.
// 0 in the middle of a hole, 1 on a strand.
float Strand(float2 cells,float width) {return 1-smoothstep(0,width,cells.y-cells.x);}

float4 PSMain(float4 pos : SV_Position) : SV_Target0 {
  const float2 uv=pos.xy/1024;
  // Where this foam came from: water turns it in eddies and gathers it where it sinks.
  static const int3 across=int3(3,8,19);
  static const float3 pull=float3(.0050,.0014,.00028);
  float2 from=uv;
  [loop] for(int step=0;step<4;++step) {
    float2 move=0;
    [loop] for(int k=0;k<3;++k) {
      const float2 eddy=Noise(from,across[k],50+across[k]).yz;
      move+=pull[k]*(float2(eddy.y,-eddy.x)+.5*Noise(from,across[k],150+across[k]).yz);
    }
    from+=move/4;
  }
  const float large=Strand(Cells(from,7,3),.6*(.5+Patch(uv,5,9)));
  const float middle=Strand(Cells(lerp(uv,from,.65),17,29),.6*(.4+1.1*Patch(uv,9,21)));
  const float small=Strand(Cells(lerp(uv,from,.4),43,71),.65);
  const float tiny=Strand(Cells(uv,103,131),.8);
  const float patchy=.55*Patch(from,3,17)+.3*Patch(from,7,61)+.15*Patch(uv,17,62);
  const float held=.36*large+.30*middle+.18*small+.10*tiny+.55*(patchy-.5);
  // The pattern's own distribution, measured once, turned into an even one.
  const float hold=1/(1+exp(-1.7*(held-.549)/.192));
  return float4(hold,saturate(.5*small+.5*tiny+.4*middle),tiny,1);
}
