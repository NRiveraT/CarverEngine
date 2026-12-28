// land.exe scene.txt out_prefix [points] : whole mountains from drawn lines. C++20 with AVX2, processor only. Ported parts name their source and licence.
// THREADS=1 uses one core. OLD=<other out_prefix> with LIMIT=<x,y,radius> keeps the old heights outside the valleys around that place.
#include <algorithm>
#include <immintrin.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <queue>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
using std::vector; using std::max; using std::min;
struct V2 { float x,y; }; struct V3 { float x,y,z; };
static int threads=1;
struct Pool { // workers that stay alive; rows are independent, so the number of cores never changes the result
  vector<std::thread> t; std::atomic<uint32_t> turn{0}; std::atomic<int> next{0},busy{0}; const std::function<void(int)>* f=nullptr; int n=0,block=1; bool stop=false;
  void Work() { for (int a;(a=next.fetch_add(block))<n;) for (int i=a;i<min(n,a+block);++i) (*f)(i); }
  void Start(int k) { for (int i=1;i<k;++i) t.emplace_back([this]{ uint32_t seen=0; for (;;) { for (int s=0;s<4000 && turn.load(std::memory_order_acquire)==seen;++s) std::this_thread::yield(); turn.wait(seen); seen=turn.load(); if (stop) return; Work(); busy.fetch_sub(1); } }); }
  void Run(int count,const std::function<void(int)>& g) { f=&g; n=count; block=max(1,count/(int(t.size()+1)*4)); next=0; busy=int(t.size()); turn.fetch_add(1); turn.notify_all(); Work(); while (busy.load()>0) std::this_thread::yield(); }
  ~Pool() { stop=true; turn.fetch_add(1); turn.notify_all(); for (auto& x:t) x.join(); }
};
static Pool pool;
static void Rows(int n,const std::function<void(int)>& f) { if (threads<2 || n<48) for (int i=0;i<n;++i) f(i); else pool.Run(n,f); }
static float Smooth(float a,float b,float x) { x=std::clamp((x-a)/(b-a),0.f,1.f); return x*x*(3-2*x); }
static float Mix(float a,float b,float t) { return a+(b-a)*t; }
static float SMax(float a,float b,float k) { const float h=max(k-std::fabs(a-b),0.f)/k; return max(a,b)+h*h*k*.25f; }
static float SMin(float a,float b,float k) { return -SMax(-a,-b,k); }
static uint32_t Hash(int x,int y,uint32_t s) { uint32_t h=uint32_t(x)*0x8da6b343u^uint32_t(y)*0xd8163841u^s*0xcb1ab31fu; h^=h>>13; h*=0x5bd1e995u; h^=h>>15; h*=0x2c1b3c6du; return h^(h>>12); }
static float Noise(float x,float y,uint32_t s) { // gradient noise, about -1..1
  const int ix=int(std::floor(x)),iy=int(std::floor(y)); const float fx=x-ix,fy=y-iy;
  const auto g=[&](int i,int j){ const uint32_t h=Hash(ix+i,iy+j,s); static const float d[16][2]={{1,0},{.92f,.38f},{.71f,.71f},{.38f,.92f},{0,1},{-.38f,.92f},{-.71f,.71f},{-.92f,.38f},{-1,0},{-.92f,-.38f},{-.71f,-.71f},{-.38f,-.92f},{0,-1},{.38f,-.92f},{.71f,-.71f},{.92f,-.38f}}; const auto& v=d[h&15]; return v[0]*(fx-i)+v[1]*(fy-j); };
  const float u=fx*fx*fx*(fx*(fx*6-15)+10),v=fy*fy*fy*(fy*(fy*6-15)+10);
  return 1.5f*Mix(Mix(g(0,0),g(1,0),u),Mix(g(0,1),g(1,1),u),v);
}
static float Fbm(float x,float y,uint32_t s,int o) { float a=1,r=0,n=0; for (int i=0;i<o;++i) { r+=a*Noise(x,y,s+i); n+=a; a*=.5f; x=x*2+17.3f; y=y*2-9.1f; } return r/n; }

struct Line { vector<V3> p; float width=0; };
struct Scene {
  float size=512; int points=1024; uint32_t seed=1; vector<Line> crests,rivers,roads; vector<V3> flats; vector<float> flatR;
  std::map<std::string,float> v{{"steep",1.15f},{"cut",22},{"round",0},{"fill",7},{"floor",.035f},{"bands",0},{"bandheight",14},{"dip",.05f},{"cap",0},{"scree",1},{"repose",.70f},{"jag",.05f},{"rough",.6f},{"bank",1.1f},{"wild",1},{"smooth",0},{"edge",30},{"valley",26},{"cliffs",1.05f},{"hillslope",250},{"creep",0},{"water",1},{"settle",1},{"patchy",1},{"uplift",8},{"reach",1.45f},{"plateau",0},{"lift",26}};
  float operator[](const char* k) const { return v.at(k); }
};
static vector<V3> Curve(const vector<V3>& p) { // Catmull-Rom through the drawn points; heights go straight from point to point
  if (p.empty()) return p; if (p.size()<3) { vector<V3> r; for (size_t i=0;i+1<p.size();++i) for (int k=0;k<8;++k) { const float t=k/8.f; r.push_back({Mix(p[i].x,p[i+1].x,t),Mix(p[i].y,p[i+1].y,t),Mix(p[i].z,p[i+1].z,t)}); } r.push_back(p.back()); return r; }
  vector<V3> r; const int n=int(p.size());
  for (int i=0;i+1<n;++i) { const V3 a=p[max(0,i-1)],b=p[i],c=p[i+1],d=p[min(n-1,i+2)];
    for (int k=0;k<8;++k) { const float t=k/8.f,t2=t*t,t3=t2*t; const auto f=[&](float a,float b,float c,float d){ return .5f*(2*b+(c-a)*t+(2*a-5*b+4*c-d)*t2+(3*b-a-3*c+d)*t3); }; r.push_back({f(a.x,b.x,c.x,d.x),f(a.y,b.y,c.y,d.y),Mix(b.z,c.z,t)}); } }
  r.push_back(p.back()); return r;
}
static bool Load(const char* file,Scene& s) {
  std::ifstream in(file); if (!in) return false; std::string l;
  while (std::getline(in,l)) { if (const auto h=l.find('#');h!=l.npos) l.resize(h); std::istringstream q(l); std::string k; if (!(q>>k)) continue;
    const auto line=[&](bool road){ Line r; if (road) q>>r.width; vector<V3> p; for (V3 a;q>>a.x>>a.y>>a.z;) p.push_back(a); r.p=Curve(p); return r; };
    if (k=="crest") s.crests.push_back(line(false)); else if (k=="river") s.rivers.push_back(line(false)); else if (k=="road") s.roads.push_back(line(true));
    else if (k=="flat") { V3 a; float r; q>>a.x>>a.y>>a.z>>r; s.flats.push_back(a); s.flatR.push_back(r); }
    else if (k=="size") q>>s.size; else if (k=="points") q>>s.points; else if (k=="seed") q>>s.seed;
    else if (s.v.count(k)) q>>s.v[k]; else { std::printf("unknown word %s\n",k.c_str()); return false; } }
  return true;
}
struct Near { float d,z,t; int line; };
static Near Nearest(const vector<Line>& ls,V2 q) { Near b{1e9f,0,0,-1}; for (size_t i=0;i<ls.size();++i) { const auto& p=ls[i].p; for (size_t k=0;k+1<p.size();++k) { const float ax=p[k+1].x-p[k].x,ay=p[k+1].y-p[k].y,l=ax*ax+ay*ay; const float t=l>0?std::clamp(((q.x-p[k].x)*ax+(q.y-p[k].y)*ay)/l,0.f,1.f):0; const float d=std::hypot(q.x-p[k].x-ax*t,q.y-p[k].y-ay*t)-ls[i].width*.5f; if (d<b.d) b={d,Mix(p[k].z,p[k+1].z,t),float(k)+t,int(i)}; } } return b; }

struct Grid { int n=0; float dx=0; vector<float> h; float& operator()(int x,int y){return h[size_t(y)*n+x];} float operator()(int x,int y) const {return h[size_t(y)*n+x];} };
static Grid Make(int n,float size,float v=0) { return {n,size/(n-1),vector<float>(size_t(n)*n,v)}; }
static float Cubic(const Grid& g,float x,float y) { // cubic B-spline on the points: two smooth derivatives
  const float u=std::clamp(x/g.dx,0.f,g.n-1.001f),v=std::clamp(y/g.dx,0.f,g.n-1.001f); const int ix=int(u),iy=int(v); const float a=u-ix,b=v-iy;
  const auto w=[](float t,float* o){ o[0]=(1-t)*(1-t)*(1-t)/6; o[1]=(3*t*t*t-6*t*t+4)/6; o[2]=(-3*t*t*t+3*t*t+3*t+1)/6; o[3]=t*t*t/6; }; float wx[4],wy[4]; w(a,wx); w(b,wy);
  float r=0; for (int j=0;j<4;++j) for (int i=0;i<4;++i) r+=wx[i]*wy[j]*g(std::clamp(ix+i-1,0,g.n-1),std::clamp(iy+j-1,0,g.n-1)); return r;
}
static Grid Resize(const Grid& g,int n,float size) { Grid r=Make(n,size); Rows(n,[&](int y){ for (int x=0;x<n;++x) r(x,y)=Cubic(g,x*r.dx,y*r.dx); }); return r; }
static Grid Bicubic(const Grid& g,int n,float size) { // Catmull-Rom through the points, the bicubic doubling of Schott 2024
  Grid r=Make(n,size); Rows(n,[&](int y){ for (int x=0;x<n;++x) { const float u=min(x*r.dx/g.dx,g.n-1.001f),v=min(y*r.dx/g.dx,g.n-1.001f); const int ix=int(u),iy=int(v); const auto c=[](float a,float b,float c,float d,float t){ return b+.5f*t*((c-a)+t*((2*(a-b)+3*(c-b)-(d-b))+t*(3*(b-c)+(d-a)))); }; float q[4]; for (int j=0;j<4;++j) { const int Y=std::clamp(iy+j-1,0,g.n-1); q[j]=c(g(max(ix-1,0),Y),g(ix,Y),g(ix+1,Y),g(min(ix+2,g.n-1),Y),u-ix); } r(x,y)=c(q[0],q[1],q[2],q[3],v-iy); } }); return r;
}
static void Blur(Grid& g,float metres) { // three box passes in each direction
  const int r=int(metres/g.dx+.5f); if (r<1) return; Grid t=g; const int n=g.n;
  for (int k=0;k<3;++k) { Rows(n,[&](int y){ double s=0; for (int i=-r;i<=r;++i) s+=g(std::clamp(i,0,n-1),y); for (int x=0;x<n;++x) { t(x,y)=float(s/(2*r+1)); s+=g(min(n-1,x+r+1),y)-g(max(0,x-r),y); } });
    Rows(n,[&](int x){ double s=0; for (int i=-r;i<=r;++i) s+=t(x,std::clamp(i,0,n-1)); for (int y=0;y<n;++y) { g(x,y)=float(s/(2*r+1)); s+=t(x,min(n-1,y+r+1))-t(x,max(0,y-r)); } }); }
}
// Values known at some points, spread smoothly over all others: sum them up on coarser and coarser grids, then fill the holes from there.
static Grid Spread(const Grid& v,const vector<float>& w,float size) {
  struct L { Grid s; vector<float> w; }; vector<L> ls; ls.push_back({v,w}); for (size_t i=0;i<w.size();++i) ls[0].s.h[i]*=w[i];
  while (ls.back().s.n>4) { const L& a=ls.back(); const int m=(a.s.n+1)/2; L b{Make(m,size),vector<float>(size_t(m)*m,0.f)}; Rows(m,[&](int y){ for (int x=0;x<m;++x) { float s=0,q=0; for (int j=-1;j<=1;++j) for (int i=-1;i<=1;++i) { const int X=2*x+i,Y=2*y+j; if (X<0||Y<0||X>=a.s.n||Y>=a.s.n) continue; const float k=(i?.5f:1.f)*(j?.5f:1.f); s+=k*a.s(X,Y); q+=k*a.w[size_t(Y)*a.s.n+X]; } b.s(x,y)=s; b.w[size_t(y)*m+x]=q; } }); ls.push_back(std::move(b)); }
  Grid up=ls.back().s; for (size_t i=0;i<up.h.size();++i) up.h[i]/=max(1e-6f,ls.back().w[i]);
  for (int k=int(ls.size())-2;k>=0;--k) { Grid r=Resize(up,ls[k].s.n,size); for (size_t i=0;i<r.h.size();++i) { const float q=min(1.f,ls[k].w[i]); if (q>0) r.h[i]=Mix(r.h[i],ls[k].s.h[i]/ls[k].w[i],q); } up=std::move(r); }
  return up;
}
static Grid Diffuse(const Grid& v,const vector<float>& w,float size) {
  struct L { Grid s; vector<float> w; }; vector<L> ls; ls.push_back({v,w}); for (size_t i=0;i<w.size();++i) ls[0].s.h[i]*=w[i];
  while (ls.back().s.n>4) { const L& a=ls.back(); const int m=(a.s.n+1)/2; L b{Make(m,size),vector<float>(size_t(m)*m,0.f)}; Rows(m,[&](int y){ for (int x=0;x<m;++x) { float s=0,q=0; for (int j=-1;j<=1;++j) for (int i=-1;i<=1;++i) { const int X=2*x+i,Y=2*y+j; if (X<0||Y<0||X>=a.s.n||Y>=a.s.n) continue; const float k=(i?.5f:1.f)*(j?.5f:1.f); s+=k*a.s(X,Y); q+=k*a.w[size_t(Y)*a.s.n+X]; } b.s(x,y)=s; b.w[size_t(y)*m+x]=q; } }); ls.push_back(std::move(b)); }
  Grid up=ls.back().s; for (size_t i=0;i<up.h.size();++i) up.h[i]/=max(1e-6f,ls.back().w[i]);
  for (int k=int(ls.size())-2;k>=0;--k) { Grid r=Resize(up,ls[k].s.n,size); const auto& w=ls[k].w; const int n=r.n; for (size_t i=0;i<r.h.size();++i) if (w[i]>0) r.h[i]=ls[k].s.h[i]/w[i];
    // Hnaidi and others 2010, section 5.2, written from the paper: strict elevation constraints, Laplace everywhere else, 5(l-i) Jacobi steps on level i of l
    Grid t=r; for (int it=0;it<5*(k+1);++it) { Rows(n,[&](int y){ for (int x=0;x<n;++x) { const size_t i=size_t(y)*n+x; if (w[i]<=0) t.h[i]=.25f*(r(max(0,x-1),y)+r(min(n-1,x+1),y)+r(x,max(0,y-1))+r(x,min(n-1,y+1))); } }); std::swap(r.h,t.h); }
    up=std::move(r); }
  return up;
}

static double Now() { return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static std::map<std::string,double> spent; struct Clock { const char* n; double a=Now(); ~Clock(){ spent[n]+=Now()-a; } };
static const int DX[8]={1,1,0,-1,-1,-1,0,1},DY[8]={0,1,1,1,0,-1,-1,-1}; static const float DL[8]={1,1.41421356f,1,1.41421356f,1,1.41421356f,1,1.41421356f};


// ---------------------------------------------------------------------------------------------------------------------------
// Vector helpers: eight points at a time (AVX2). No fused steps, so every machine with AVX2 gives the same bits.
typedef __m256 F8;
static F8 K(float v){ return _mm256_set1_ps(v); } static F8 Ld(const float* p){ return _mm256_loadu_ps(p); } static void St(float* p,F8 v){ _mm256_storeu_ps(p,v); }
static F8 Add(F8 a,F8 b){ return _mm256_add_ps(a,b); } static F8 Sub(F8 a,F8 b){ return _mm256_sub_ps(a,b); } static F8 Mul(F8 a,F8 b){ return _mm256_mul_ps(a,b); }
static F8 Pow8(F8 x,float p) { // x^p for x>0, relative error about 1e-4
  const __m256i b=_mm256_castps_si256(x); const F8 e=_mm256_cvtepi32_ps(_mm256_sub_epi32(_mm256_srli_epi32(b,23),_mm256_set1_epi32(127)));
  const F8 m=_mm256_or_ps(_mm256_castsi256_ps(_mm256_and_si256(b,_mm256_set1_epi32(0x7fffff))),K(1)); const F8 s=_mm256_div_ps(Sub(m,K(1.41421356f)),Add(m,K(1.41421356f))),s2=Mul(s,s);
  const F8 l=Add(Add(e,K(.5f)),Mul(s,Add(K(2.88539008f),Mul(s2,Add(K(.96179669f),Mul(s2,K(.59897f)))))));
  const F8 y=_mm256_max_ps(Mul(l,K(p)),K(-126)); const F8 f=_mm256_floor_ps(y),r=Sub(y,f);
  const F8 q=Add(K(1),Mul(r,Add(K(.69314718f),Mul(r,Add(K(.24022651f),Mul(r,Add(K(.05550411f),Mul(r,Add(K(.00961813f),Mul(r,K(.00133336f)))))))))));
  return _mm256_castsi256_ps(_mm256_add_epi32(_mm256_castps_si256(q),_mm256_slli_epi32(_mm256_cvtps_epi32(f),23)));
}
// Simplex noise in three dimensions, as in the thermal shader below (Ashima Arts / Stefan Gustavson, MIT), point by point.
static float Simplex(float vx,float vy,float vz) {
  const auto m289=[](float x){ return x-std::floor(x*(1.f/289))*289; }; const auto perm=[&](float x){ return m289((x*34+1)*x); };
  const float s=(vx+vy+vz)/3; float i[3]={std::floor(vx+s),std::floor(vy+s),std::floor(vz+s)}; const float t=(i[0]+i[1]+i[2])/6; const float x0[3]={vx-i[0]+t,vy-i[1]+t,vz-i[2]+t};
  const float g[3]={x0[0]>=x0[1]?1.f:0.f,x0[1]>=x0[2]?1.f:0.f,x0[2]>=x0[0]?1.f:0.f},l[3]={1-g[0],1-g[1],1-g[2]};
  const float i1[3]={min(g[0],l[2]),min(g[1],l[0]),min(g[2],l[1])},i2[3]={max(g[0],l[2]),max(g[1],l[0]),max(g[2],l[1])}; const float o[4][3]={{0,0,0},{i1[0],i1[1],i1[2]},{i2[0],i2[1],i2[2]},{1,1,1}};
  for (float& a:i) a=m289(a); float r=0;
  for (int k=0;k<4;++k) { float x[3]; for (int a=0;a<3;++a) x[a]=x0[a]-o[k][a]+k/6.f; const float p=perm(perm(perm(i[2]+o[k][2])+i[1]+o[k][1])+i[0]+o[k][0]);
    const float j=p-49*std::floor(p/49),xx=std::floor(j/7),yy=std::floor(j-7*xx); const float a=xx*2/7+.5f/7-1+1.f/14,b=yy*2/7+.5f/7-1+1.f/14,h=1-std::fabs(a)-std::fabs(b); const float sh=h<=0?-1.f:0.f; float q[3]={a+(std::floor(a)*2+1)*sh,b+(std::floor(b)*2+1)*sh,h}; const float n=1/std::sqrt(max(1e-9f,q[0]*q[0]+q[1]*q[1]+q[2]*q[2]));
    float m=max(.6f-(x[0]*x[0]+x[1]*x[1]+x[2]*x[2]),0.f); m*=m; r+=m*m*n*(q[0]*x[0]+q[1]*x[1]+q[2]*x[2]); }
  return 42*r;
}

// Schott, Galin, Guerin, Paris, Peytavie 2024, "Terrain Amplification using Multi-scale Erosion". The three compute shaders
// erosion.glsl, thermal.glsl and deposition.glsl of github.com/H-Schott/MultiScaleErosion (MIT, copyright 2023 Schott), ported
// to rows of eight points on all cores, with their constants. Lengths and heights inside are in the metres of the paper: the
// whole land counts as 10 km, as in its main.cpp. A mountain of 512 m is a scale model of a range of 10 km.
struct Amplifier {
  int n=0,s=0; float cd=0,diag=0; vector<float> h,next,stream,sed,move,limit,hard; vector<float> flux[8],load[8]; // one empty ring around the points
  size_t At(int x,int y) const { return size_t(y+1)*s+x+8; } int off[8]; double cut=0,laid=0;
  void Start(const Grid& g,float up,const vector<float>& locked,const vector<float>& hardness) { // locked: 1 where nothing may move
    n=g.n; s=n+16; cd=g.dx*up; diag=cd*1.41421356f; const size_t S=size_t(s)*(n+2); h.assign(S,1e30f); next=h; stream.assign(S,0); sed=stream; move=stream; limit=stream; hard=stream; for (int k=0;k<8;++k) { flux[k].assign(S,0); load[k].assign(S,0); off[k]=DY[k]*s+DX[k]; }
    for (int y=0;y<n;++y) for (int x=0;x<n;++x) { const size_t i=size_t(y)*n+x,o=At(x,y); h[o]=next[o]=g.h[i]*up; move[o]=1-locked[i]; hard[o]=hardness[i]; } }
  void Finish(Grid& g,float up) { for (int y=0;y<n;++y) for (int x=0;x<n;++x) if (move[At(x,y)]>0) g(x,y)=h[At(x,y)]/up; }
  void Layers(const std::function<float(int,int,float)>& k) { Rows(n,[&](int y){ for (int x=0;x<n;++x) { const size_t o=At(x,y); hard[o]=k(x,y,h[o]); } }); }
  void Clear() { std::fill(stream.begin(),stream.end(),0.f); std::fill(sed.begin(),sed.end(),0.f); }
  // Every point hands its water (and sediment) to its lower neighbours, weighted with slope^1.3
  template<bool Load> void Share(int y) {
    F8 inv[8]; for (int k=0;k<8;++k) inv[k]=K(1/(DL[k]*cd)); const F8 zero=_mm256_setzero_ps();
    for (int x=0;x<n;x+=8) { const size_t o=At(x,y); const F8 z=Ld(&h[o]); F8 w[8],sum=zero; for (int k=0;k<8;++k) { const F8 d=Mul(Sub(z,Ld(&h[o+off[k]])),inv[k]); const F8 m=_mm256_cmp_ps(d,K(1e-7f),_CMP_GT_OQ); w[k]=_mm256_and_ps(Pow8(_mm256_max_ps(d,K(1e-7f)),1.3f),m); sum=Add(sum,w[k]); }
      const F8 each=_mm256_div_ps(K(1),_mm256_max_ps(sum,K(1e-12f))); const F8 a=Mul(Ld(&stream[o]),each),b=Load?Mul(Ld(&sed[o]),each):zero; for (int k=0;k<8;++k) { St(&flux[k][o],Mul(w[k],a)); if (Load) St(&load[k][o],Mul(w[k],b)); } } }
  void Below(size_t o,F8 z,F8& slope,F8& low) { slope=_mm256_setzero_ps(); low=z; for (int k=0;k<8;++k) { const F8 q=Ld(&h[o+off[k]]); const F8 d=Mul(Sub(z,q),K(1/(DL[k]*cd))); const F8 m=_mm256_cmp_ps(d,slope,_CMP_GT_OQ); slope=_mm256_blendv_ps(slope,d,m); low=_mm256_blendv_ps(low,q,m); } }
  void Lift(const Grid& to,const Grid& from,float up) { for (int y=0;y<n;++y) for (int x=0;x<n;++x) { const size_t o=At(x,y); if (move[o]>0) h[o]+=(to(x,y)-from(x,y))*up; } }
  void Erosion(int steps,float k=.0005f) { Clock c{"erosion"};
    for (int t=0;t<steps;++t) { Rows(n,[&](int y){ Share<false>(y); });
      Rows(n,[&](int y){ for (int x=0;x<n;x+=8) { const size_t o=At(x,y); F8 w=K(diag); for (int d=0;d<8;++d) w=Add(w,Ld(&flux[d][o-off[d]])); const F8 z=Ld(&h[o]); F8 slope,low; Below(o,z,slope,low);
          const F8 spe=Mul(Mul(Pow8(w,.8f),_mm256_min_ps(Mul(slope,slope),K(1))),Mul(K(k),Ld(&hard[o]))); const F8 v=_mm256_max_ps(Sub(z,_mm256_min_ps(spe,K(10000*k))),low);
          St(&next[o],_mm256_blendv_ps(z,v,_mm256_cmp_ps(Ld(&move[o]),K(.5f),_CMP_GT_OQ))); St(&stream[o],w); } });
      std::swap(h,next); } }
  void Thermal(int steps,float lo=.9f,float hi=1.4f) { Clock c{"thermal"}; const float matter=.00005f*cd*cd;
    for (int t=0;t<steps;++t) {
      if (t%32==0) Rows(n,[&](int y){ for (int x=0;x<n;++x) { const size_t o=At(x,y); limit[o]=Mix(lo,hi,Simplex(x*cd*.0023f,y*cd*.0023f,h[o]*.0023f)*.5f+.5f)*(hard[o]<.4f?3.f:hard[o]>1.8f?.6f:1.f); } }); // the threshold follows the height slowly: refreshed every 32 steps
      Rows(n,[&](int y){ if (y==0 || y==n-1) { for (int x=0;x<n;++x) next[At(x,y)]=h[At(x,y)]; return; }
        for (int x=0;x<n;x+=8) { const size_t o=At(x,y); const F8 z=Ld(&h[o]),a=Ld(&limit[o]); F8 in=_mm256_setzero_ps(),out=in; for (int d=0;d<8;++d) { const F8 q=Mul(Sub(Ld(&h[o+off[d]]),z),K(1/(DL[d]*cd))); in=Add(in,_mm256_and_ps(K(1),_mm256_cmp_ps(q,a,_CMP_GT_OQ))); out=Add(out,_mm256_and_ps(K(1),_mm256_cmp_ps(Sub(_mm256_setzero_ps(),q),a,_CMP_GT_OQ))); }
          St(&next[o],Add(z,Mul(Mul(K(matter),Sub(in,out)),Ld(&move[o])))); } next[At(0,y)]=h[At(0,y)]; next[At(n-1,y)]=h[At(n-1,y)]; });
      std::swap(h,next); } }
  void Deposition(int steps,float strength=1) { Clock c{"deposition"}; Clear(); const float rain=2.6f*cd*cd*.00001f;
    for (int t=0;t<steps;++t) { Rows(n,[&](int y){ Share<true>(y); });
      Rows(n,[&](int y){ for (int x=0;x<n;x+=8) { const size_t o=At(x,y); const F8 z=Ld(&h[o]); F8 slope,low; Below(o,z,slope,low); F8 w=K(rain),q=_mm256_and_ps(Ld(&sed[o]),_mm256_cmp_ps(slope,_mm256_setzero_ps(),_CMP_LE_OQ)); for (int d=0;d<8;++d) { w=Add(w,Ld(&flux[d][o-off[d]])); q=Add(q,Ld(&load[d][o-off[d]])); }
          const F8 power=Mul(Pow8(w,.3f),_mm256_min_ps(Mul(slope,slope),K(1))); const F8 more=Sub(Mul(K(strength),q),power); const F8 lay=Mul(_mm256_max_ps(_mm256_min_ps(q,Mul(more,K(.1f))),_mm256_setzero_ps()),Ld(&move[o]));
          St(&next[o],Add(z,lay)); St(&stream[o],w); St(&sed[o],Add(_mm256_max_ps(Sub(q,lay),_mm256_setzero_ps()),Mul(K(.1f),power))); } });
      std::swap(h,next); } }
};

// Loose rock slides to its resting angle: thermal erosion after Musgrave and others 1989 with a separate loose layer (Benes and Forsbach 2001), exchange per pair of points as in Jako and Toth 2011 (the engine's own MountainField::Settle does the same).
static void Slide(Grid& h,Grid& loose,const vector<float>& locked,float repose,int steps) { Clock c{"slide"}; const int n=h.n; vector<float> flux(h.h.size()*8);
  for (int t=0;t<steps;++t) {
    Rows(n,[&](int y){ for (int x=0;x<n;++x) { const size_t i=size_t(y)*n+x; float e[8],sum=0; for (int k=0;k<8;++k) { const int X=x+DX[k],Y=y+DY[k]; e[k]=0; if (X<0||Y<0||X>=n||Y>=n||locked[size_t(Y)*n+X]>0) continue; e[k]=max(0.f,h.h[i]-h(X,Y)-repose*DL[k]*h.dx); sum+=e[k]; } const float m=sum>0?min(loose.h[i],.125f*sum)/sum:0; for (int k=0;k<8;++k) flux[i*8+k]=e[k]*m; } });
    Rows(n,[&](int y){ for (int x=0;x<n;++x) { const size_t i=size_t(y)*n+x; float d=0; for (int k=0;k<8;++k) { d-=flux[i*8+k]; const int X=x-DX[k],Y=y-DY[k]; if (X>=0&&Y>=0&&X<n&&Y<n) d+=flux[(size_t(Y)*n+X)*8+k]; } h.h[i]+=d; loose.h[i]=max(0.f,loose.h[i]+d); } }); } }

struct Water { vector<int> order; vector<float> full; }; // order: from the outlets upward
// Priority-Flood with a small rise (Barnes, Lehman, Mulla 2014), written from the paper: from the lowest outlet upward, pits filled until they spill.
static Water Flood(const Grid& g,const vector<uint8_t>& kind,float eps=.0006f) {
  Clock c{"flood"}; const int n=g.n; const size_t N=g.h.size(); Water w; w.order.reserve(N); w.full=g.h; vector<uint8_t> seen(N,0);
  const auto key=[&](int i){ union{float f;uint32_t u;} a; a.f=w.full[i]+4096.f; return (uint64_t(a.u)<<32)|uint32_t(i); };
  std::priority_queue<uint64_t,vector<uint64_t>,std::greater<uint64_t>> q; for (int i=0;i<int(N);++i) if (kind[i]==1) { seen[i]=1; q.push(key(i)); }
  while (!q.empty()) { const int i=int(uint32_t(q.top())); q.pop(); w.order.push_back(i); const int x=i%n,y=i/n;
    for (int k=0;k<8;++k) { const int X=x+DX[k],Y=y+DY[k]; if (X<0||Y<0||X>=n||Y>=n) continue; const int j=Y*n+X; if (seen[j]) continue; seen[j]=1; w.full[j]=max(w.full[j],w.full[i]+eps*DL[k]); q.push(key(j)); } }
  return w;
}
// Multiple flow (Freeman 1991): water goes to every lower neighbour, weighted with slope^1.3 as in Schott 2024. Drawn crests take no water from their sides.
static void Gather(const Grid& g,const vector<uint8_t>& kind,const Water& w,vector<float>& area,vector<float>& share) {
  Clock c{"gather"}; const int n=g.n; const size_t N=g.h.size(); area.assign(N,g.dx*g.dx); share.assign(N*8,0.f);
  for (size_t o=N;o-->0;) { const int i=w.order[o]; const int x=i%n,y=i/n; float s[8],sum=0;
    for (int pass=0;pass<2 && sum<=0;++pass) for (int k=0;k<8;++k) { s[k]=0; const int X=x+DX[k],Y=y+DY[k]; if (X<0||Y<0||X>=n||Y>=n) continue; const int j=Y*n+X; if (!pass && kind[j]==2 && kind[i]!=2) continue; const float d=w.full[i]-w.full[j]; if (d>0) sum+=s[k]=std::pow(d/(DL[k]*g.dx),1.3f); }
    if (sum>0) for (int k=0;k<8;++k) if (s[k]>0) { const float q=s[k]/sum; share[size_t(i)*8+k]=q; area[size_t(y+DY[k])*n+x+DX[k]]+=area[i]*q; } }
}
static void Bmp(const std::string& f,int n,const std::function<void(int,int,float*)>& px) { const int row=(n*3+3)&~3; vector<uint8_t> d(54+size_t(row)*n,0); const auto put=[&](int o,uint32_t v){ memcpy(&d[o],&v,4); }; d[0]='B'; d[1]='M'; put(2,uint32_t(d.size())); put(10,54); put(14,40); put(18,n); put(22,n); d[26]=1; d[28]=24; Rows(n,[&](int y){ for (int x=0;x<n;++x) { float c[3]; px(x,n-1-y,c); for (int k=0;k<3;++k) d[54+size_t(y)*row+x*3+2-k]=uint8_t(std::clamp(c[k],0.f,1.f)*255); } }); std::ofstream(f,std::ios::binary).write((char*)d.data(),d.size()); }

// land.exe diff a.land b.land scene.txt [x,y] : what moved between two results, and whether built ground did
static int Diff(char** v,int c) {
  const auto read=[](const char* f,int& n,float& dx){ std::ifstream in(f,std::ios::binary); uint32_t h[4]; float o[4]; in.read((char*)h,16); in.read((char*)o,16); n=int(h[2]); dx=o[0]; vector<float> r(size_t(n)*n); in.read((char*)r.data(),r.size()*4); return r; };
  int n,m; float dx; const auto a=read(v[2],n,dx),b=read(v[3],m,dx); if (n!=m) return 1; Scene s; Load(v[4],s); float cx=0,cy=0; if (c>5) sscanf(v[5],"%f,%f",&cx,&cy);
  size_t moved[4]{},flat=0,flatMoved=0; float far=0,most=0; for (int y=0;y<n;++y) for (int x=0;x<n;++x) { const size_t i=size_t(y)*n+x; const float d=std::fabs(a[i]-b[i]); const V2 q{x*dx,y*dx}; most=max(most,d); moved[0]+=d>0; moved[1]+=d>.01f; moved[2]+=d>.1f; moved[3]+=d>1; if (d>.1f) far=max(far,std::hypot(q.x-cx,q.y-cy)); bool in=!s.roads.empty() && Nearest(s.roads,q).d<=0; for (size_t k=0;k<s.flats.size();++k) in|=std::hypot(q.x-s.flats[k].x,q.y-s.flats[k].y)<=s.flatR[k]; if (in) { ++flat; flatMoved+=memcmp(&a[i],&b[i],4)!=0; } }
  const double t=100./(double(n)*n); std::printf("moved at all %.1f %%, more than 1 cm %.1f %%, 10 cm %.1f %%, 1 m %.1f %%, most %.1f m, furthest point that moved 10 cm: %.0f m away. Built ground: %zu points, %zu changed\n",moved[0]*t,moved[1]*t,moved[2]*t,moved[3]*t,most,far,flat,flatMoved); return 0;
}

int main(int argc,char** argv) {
  if (argc>4 && !strcmp(argv[1],"diff")) return Diff(argv,argc);
  Scene s; if (argc<3 || !Load(argv[1],s)) { std::puts("land scene.txt out_prefix [points]"); return 1; } if (argc>3) s.points=atoi(argv[3]);
  threads=getenv("THREADS")?atoi(getenv("THREADS")):int(std::thread::hardware_concurrency()); pool.Start(threads); const std::string out=argv[2]; const bool quiet=getenv("QUIET")!=nullptr;
  const double begin=Now(); const float size=s.size,up=10000/size; vector<uint8_t> kind; vector<float> pin,area,share,locked; Grid h; Water w;
  const auto edgeOf=[&](V2 q){ const float r=.24f*size,x=max(0.f,std::fabs(q.x-size/2)-size/2+r),y=max(0.f,std::fabs(q.y-size/2)-size/2+r); return min(r-std::hypot(x,y),min(min(q.x,q.y),min(size-q.x,size-q.y))); }; // rounded corners
  // Drawn crests wander a little between the drawn points: ScalarField2::Warp of Schott 2024 (MIT), 1.5 % of the width, wavelength 20 %, four octaves
  [[maybe_unused]] const auto warp=[&](V2 q){ const float a=.015f*size*s["wild"],l=.2f*size; return V2{q.x+a*Fbm(q.x/l,q.y/l,s.seed+300,4),q.y+a*Fbm(q.x/l+31,q.y/l+47,s.seed+310,4)}; };
  const auto lines=[&](int n){ Clock c{"lines"}; const size_t N=size_t(n)*n; kind.assign(N,0); pin.assign(N,0); const float dx=size/(n-1); Rows(n,[&](int y){ for (int x=0;x<n;++x) { const size_t i=size_t(y)*n+x; const V2 q{x*dx,y*dx};
      if (const Near c=s.crests.empty()?Near{0,0,0,0}:Nearest(s.crests,q);edgeOf(q)<=max(s["edge"]*(.6f+.5f*Noise(q.x/70,q.y/70,s.seed+9)+.2f*Noise(q.x/25,q.y/25,s.seed+13)),dx*.5f) || c.d>s["reach"]*c.z*(1+.35f*Noise(q.x/70,q.y/70,s.seed+10))+14) { kind[i]=1; continue; } // a crest shapes the land within a radius that grows with its height (constraint radius, Hnaidi 2010)
      if (const Near r=Nearest(s.crests,q);r.d<dx*.71f) { kind[i]=2; pin[i]=max(.5f,r.z); } if (!s.rivers.empty()) if (const Near r=Nearest(s.rivers,q);r.d<dx*.71f) { kind[i]=1; pin[i]=r.z; } } }); };
  // Built ground: distance to the nearest flat or road, and its height
  const auto built=[&](V2 q,float& z){ float d=1e9f; if (!s.roads.empty()) { const Near r=Nearest(s.roads,q); d=r.d; z=r.z; } for (size_t i=0;i<s.flats.size();++i) { const float e=std::hypot(q.x-s.flats[i].x,q.y-s.flats[i].y)-s.flatR[i]; if (e<d || e<0) { d=e; z=s.flats[i].z; if (e<0) break; } } return d; };
  const auto flatten=[&](Grid& g,vector<float>* locked){ if (locked) locked->assign(g.h.size(),0.f); if (s.flats.empty() && s.roads.empty()) return; const float bank=s["bank"]; Rows(g.n,[&](int y){ for (int x=0;x<g.n;++x) { float z=0; const float d=built({x*g.dx,y*g.dx},z); float& v=g(x,y); if (d<1.5f) { v=z; if (locked) (*locked)[size_t(y)*g.n+x]=1; } else if (d<80) { const float r=(d-1.5f)*bank; v=std::clamp(v,z-r*.8f,z+r+.02f*r*r); } } }); }; // cuts and embankments of an even slope beside built ground
  // What the drawn lines still miss is spread between them (Hnaidi and others 2010, with the pull and push of Gortler and others 1996). Done on 8 m, so the notches that erosion cut into a crest stay.
  const auto hold=[&](Grid& g){ Clock c{"hold lines"}; const int m=65; Grid v=Make(m,size); vector<float> q(size_t(m)*m,0.f); for (int y=0;y<g.n;++y) for (int x=0;x<g.n;++x) { const size_t i=size_t(y)*g.n+x; if (!kind[i] || (kind[i]==1 && pin[i]==0)) continue; const size_t o=size_t(int(y*g.dx/v.dx+.5f))*m+int(x*g.dx/v.dx+.5f); float now=g.h[i]; if (kind[i]==2) { const int r=int(4/g.dx+.5f); for (int b=max(0,y-r);b<=min(g.n-1,y+r);++b) for (int a=max(0,x-r);a<=min(g.n-1,x+r);++a) now=max(now,g(a,b)); } v.h[o]+=pin[i]-now; q[o]+=1; } // a crest may lie up to 4 m beside its line
    for (int y=0;y<m;++y) for (int x=0;x<m;++x) { const size_t o=size_t(y)*m+x; if (q[o]>0) { v.h[o]/=q[o]; q[o]=1; } else if (edgeOf({x*v.dx,y*v.dx})<v.dx*1.5f) q[o]=1; } const Grid r=Spread(v,q,size); Rows(g.n,[&](int y){ for (int x=0;x<g.n;++x) g(x,y)+=Cubic(r,x*g.dx,y*g.dx); }); };
  const auto exact=[&](Grid& g){ Grid v=Make(g.n,size); vector<float> q(g.h.size(),0.f); for (size_t i=0;i<q.size();++i) if (kind[i]) { q[i]=1; v.h[i]=kind[i]==1&&pin[i]==0?0:pin[i]-g.h[i]; } const Grid r=Diffuse(v,q,size); for (size_t i=0;i<q.size();++i) if (locked[i]==0) g.h[i]+=r.h[i]; };

  // Hard and soft layers through the whole land, slightly tilted and of uneven thickness: how easily each one is cut (k). They steer the slope as k^-1/2, because the slope enters the law squared
  vector<float> tops; { float z=-60; for (int i=0;z<600;++i) { z+=s["bandheight"]*(.45f+1.1f*((Hash(i,7,s.seed)&1023)/1023.f)); tops.push_back(z); } }
  const auto tilt=[&](V2 q){ return 60+s["dip"]*(.8f*(q.x-size/2)+.6f*(q.y-size/2))+2.5f*Noise(q.x/80,q.y/80,s.seed+70); };
  vector<float> cutK(2600,1.f),sumK(2600,0.f); if (s["bands"]>0) for (int j=0;j<2600;++j) { const float t=j*.25f-60; const size_t i=std::lower_bound(tops.begin(),tops.end(),t)-tops.begin(); if (i>0 && i<tops.size()) { const float mid=tops[i-1]+.5f*(tops[i]-tops[i-1]); cutK[j]=std::exp(s["bands"]*Mix(1.f,-2.f,Smooth(0,.8f,tops[i]-t)*Smooth(mid,mid+.8f,t))); } } for (int j=1;j<2600;++j) sumK[j]=sumK[j-1]+.25f*std::sqrt(cutK[j]);
  const auto layer=[&](V2 q,float z){ return s["bands"]>0?cutK[std::clamp(int((z+tilt(q))*4),0,2599)]:1.f; };
  // The river profile z(chi) in layered rock is the integral of k^-1/2 along chi: a height that was solved for even rock is moved to where the same travel time ends in the layers
  const auto bend=[&](V2 q,float z,float top){ const float o=tilt(q); const auto F=[&](float v){ const float u=std::clamp(v*4,0.f,2598.f); const int j=int(u); return Mix(sumK[j],sumK[j+1],u-j); }; const float f0=F(o),want=f0+(F(o+top)-f0)*z/top; float a=0,b=top+4; for (int i=0;i<18;++i) { const float m=(a+b)/2; (F(o+m)<want?a:b)=m; } return a; };
  const float plateau=s["plateau"];

  // 1. The range. Steady river profiles solved from the outlets upward (Steer 2021, after github.com/philippesteer/Saleve, MIT): height = height below + uplift x travel time, on water spread over several neighbours.
  // m = 0.4 (0.8 / 2, the exponents of Schott 2024). A0: below this area loose rock instead of rivers sets the slope (debris term of Schott 2023), which gives straight upper slopes.
  // The uplift comes from the drawn crests: (drawn height - height of the mouth) / travel time (chi, Perron and Royden 2013), spread between the lines by diffusion.
  const float A0=std::pow(s["hillslope"],.4f); Grid lift;
  for (int n=64;n<=256;n*=2) { const double t0=Now(); lines(n); const size_t N=size_t(n)*n; const float dx=size/(n-1);
    if (n==64) { h=Make(n,size,plateau); vector<float> q(N,0.f); for (size_t i=0;i<N;++i) if (kind[i]) { q[i]=1; h.h[i]=pin[i]; } h=Spread(h,q,size); lift=Make(n,size,plateau>0?s["lift"]:1); if (plateau>0) for (size_t i=0;i<N;++i) h.h[i]=kind[i]?pin[i]:plateau; } else { h=Resize(h,n,size); lift=Resize(lift,n,size); }
    Rows(n,[&](int y){ for (int x=0;x<n;++x) h(x,y)+=(n==64?6:1)*dx*.12f*s["wild"]*Fbm(x*dx/60*n/64,y*dx/60*n/64,s.seed+n,4); });
    for (int it=0,rounds=n==64?40:n==128?20:10;it<rounds;++it) { for (size_t i=0;i<N;++i) if (kind[i]) h.h[i]=pin[i]; w=Flood(h,kind); Gather(h,kind,w,area,share); Clock c{"range"}; vector<float> chi(N,0.f),foot(N,0.f);
      for (size_t o=0;o<N;++o) { const int i=w.order[o]; if (kind[i]==1) { h.h[i]=foot[i]=pin[i]; continue; } float z=0,b=0,t=0,d=0; const int x=i%n,y=i/n; for (int k=0;k<8;++k) if (const float q=share[size_t(i)*8+k];q>0) { const size_t j=size_t(y+DY[k])*n+x+DX[k]; z+=q*h.h[j]; b+=q*foot[j]; t+=q*chi[j]; d+=q*DL[k]*dx; }
        const float travel=d/(std::pow(area[i],.4f)+A0); chi[i]=t+travel; foot[i]=b; h.h[i]=z+lift.h[i]*travel; if (plateau>0) h.h[i]=min(h.h[i],plateau+2*Noise(x*dx/50,y*dx/50,s.seed+80)); } // cut off at the age of the land: what no river has reached yet is still the old plain (Steer 2021, eq. for t < age)
      if (plateau>0) continue;
      Grid v=Make(n,size); vector<float> q(N,0.f); for (size_t i=0;i<N;++i) if (kind[i]==2 && chi[i]>0) { v.h[i]=std::clamp((pin[i]-foot[i])/chi[i],0.f,400.f); q[i]=1; } const Grid r=Spread(v,q,size); for (size_t i=0;i<N;++i) lift.h[i]=Mix(lift.h[i],r.h[i],it?.5f:1.f); }
    if (!quiet) std::printf("range %d (%.1f m): %.0f ms\n",n,dx,Now()-t0); }
  if (s["creep"]>0) Blur(h,s["creep"]); if (s["bands"]>0 && plateau>0) Rows(h.n,[&](int y){ for (int x=0;x<h.n;++x) h(x,y)=bend({x*h.dx,y*h.dx},h(x,y),plateau); }); lines(256); hold(h); const Grid coarse=h; if (getenv("COARSE")) { Bmp(out+"_coarse.bmp",h.n,[&](int x,int y,float* c){ const int n=h.n; const float gx=(h(min(n-1,x+1),y)-h(max(0,x-1),y))/(2*h.dx),gy=(h(x,min(n-1,y+1))-h(x,max(0,y-1)))/(2*h.dx); c[0]=c[1]=c[2]=max(0.f,(gx*.55f+gy*.45f+.7f)/std::sqrt(1+gx*gx+gy*gy))*.8f+.08f; }); }

  // 2. Amplification (Schott and others 2024): erosion, loose rock, deposits, then twice the points, with the numbers of steps of PredefinedErosion() in its main.cpp
  struct Stage { int n,e,t,d; }; const Stage stages[]={{256,3000,600,2000},{512,1500,1000,700},{1024,700,2000,200},{2048,400,6000,150}}; Grid deposit; vector<float> hard;
  double cut=0,laid=0;
  for (const Stage& a:stages) { if (a.n>s.points) break; const double t0=Now(); if (a.n>h.n) { h=Bicubic(h,a.n,size); deposit=Resize(deposit,a.n,size); } else deposit=Make(a.n,size); lines(a.n); flatten(h,&locked); const size_t N=h.h.size(); hard.assign(N,1.f);
    // Hard and soft rock: a map that multiplies k, as noiseBuffer in spe_shader.glsl of Schott 2023 (the hardness buffer of the 2024 release is bound but never read)
    Rows(a.n,[&](int y){ for (int x=0;x<a.n;++x) { const float X=x*h.dx,Y=y*h.dx; hard[size_t(y)*a.n+x]=std::exp(1.2f*s["patchy"]*(Fbm(X/50,Y/50,s.seed+400,5)*1.6f)); } });
    Amplifier f; f.Start(h,up,locked,hard); Grid g=h; { 
      // Erosion takes turns with the uplift that brings the drawn lines back to their height (Schott 2023 adds it in every step)
      const int turns=max(1,int(s["uplift"]*a.e/3000+.5f)); f.Clear(); for (int t=0;t<turns;++t) { if (s["bands"]>0) f.Layers([&](int x,int y,float z){ return hard[size_t(y)*a.n+x]*layer({x*h.dx,y*h.dx},z/up); }); f.Erosion(int(a.e*s["water"])/turns); if (t+1<turns) { Grid u=h; f.Finish(u,up); const Grid from=u; hold(u); f.Lift(u,from,up); } } f.Finish(g,up); for (size_t i=0;i<N;++i) { const float d=h.h[i]-g.h[i]; if (d>0) cut+=double(d)*h.dx*h.dx; deposit.h[i]=max(0.f,deposit.h[i]-max(0.f,d)); }
      if (s["smooth"]>0) { Grid soil=h; f.Finish(soil,up); const Grid was=soil; Blur(soil,s["smooth"]); f.Lift(soil,was,up); } // creep of the soil: diffusion, the hillslope term k_h of Schott 2023
      const Grid rock=g; f.Thermal(int(a.t*s["scree"])); f.Deposition(int(a.d*s["settle"])); f.Finish(g,up); for (size_t i=0;i<N;++i) { const float d=g.h[i]-rock.h[i]; laid+=double(d)*h.dx*h.dx; deposit.h[i]=max(0.f,deposit.h[i]+d); } h=g; Slide(h,deposit,locked,s["repose"],int(400*s["scree"])); }
    hold(h); if (!quiet) std::printf("amplify %d (%.2f m): %.0f ms\n",a.n,h.dx,Now()-t0); }
  exact(h); { vector<float> fast=locked; for (size_t i=0;i<fast.size();++i) if (kind[i]==2) fast[i]=1; Slide(h,deposit,fast,s["repose"],1500); } // loose rock settles again around the held lines
  const int n=h.n; const size_t N=h.h.size(); const float dx=h.dx; Rows(n,[&](int y){ for (int x=0;x<n;++x) { const V2 q{x*dx,y*dx}; h(x,y)*=Smooth(0,24,min(min(q.x,q.y),min(size-q.x,size-q.y))); } }); flatten(h,&locked);
  // Limited edit: the old land stays bit for bit outside a circle around the moved place, with a soft border inside it
  vector<float> keep(N,1.f); Grid was[5]; bool limited=false; if (getenv("OLD") && getenv("LIMIT")) { std::ifstream f(std::string(getenv("OLD"))+".land",std::ios::binary); char head[32]; f.read(head,32); for (Grid& g:was) { g=Make(n,size); f.read((char*)g.h.data(),N*4); } float cx,cy,cr; if (f && sscanf(getenv("LIMIT"),"%f,%f,%f",&cx,&cy,&cr)==3) { limited=true;
    for (int y=0;y<n;++y) for (int x=0;x<n;++x) { const size_t i=size_t(y)*n+x; const float k=keep[i]=1-Smooth(cr*.5f,cr,std::hypot(x*dx-cx,y*dx-cy)); h.h[i]=k<=0?was[0].h[i]:Mix(was[0].h[i],h.h[i],k); deposit.h[i]=k<=0?was[2].h[i]:Mix(was[2].h[i],deposit.h[i],k); } } }
  { vector<uint8_t> rim(N,0); for (size_t i=0;i<N;++i) rim[i]=i%n==0||i%n==size_t(n-1)||i<size_t(n)||i>=N-n; const Water f=Flood(h,rim,.0005f); size_t rest=0; float deep=0; for (size_t i=0;i<N;++i) if (f.full[i]>h.h[i]) { const float d=f.full[i]-h.h[i]; if (locked[i]==0 && keep[i]>0 && (limited || d<1.5f)) { deposit.h[i]+=d; h.h[i]=f.full[i]; } else if (limited) { ++rest; deep=max(deep,d); } } if (limited) std::printf("limited edit: %zu points outside would need filling, deepest %.2f m\n",rest,deep); }
  // 3. Maps from the finished surface
  Grid hand=Make(n,size),flow=Make(n,size),wear=Make(n,size); { for (size_t i=0;i<N;++i) kind[i]=(i%n==0||i%n==size_t(n-1)||i<size_t(n)||i>=N-n)?1:0; w=Flood(h,kind,.0001f); Gather(h,kind,w,area,share); Clock c{"maps"};
    for (size_t o=0;o<N;++o) { const int i=w.order[o]; flow.h[i]=area[i]; if (kind[i]==1 || area[i]>1200) { hand.h[i]=0; continue; } float z=0; const int x=i%n,y=i/n; for (int k=0;k<8;++k) if (const float q=share[size_t(i)*8+k];q>0) { const size_t j=size_t(y+DY[k])*n+x+DX[k]; z+=q*(hand.h[j]+max(0.f,h.h[i]-h.h[j])); } hand.h[i]=z; }
    Grid env=h; Blur(env,14); for (size_t i=0;i<N;++i) wear.h[i]=max(0.f,env.h[i]-h.h[i]); }
  if (limited) for (size_t i=0;i<N;++i) if (keep[i]<=0) { flow.h[i]=was[1].h[i]; wear.h[i]=was[3].h[i]; hand.h[i]=was[4].h[i]; }
  if (getenv("CHECK")) { // numbers real mountains obey, read_craft.md section 3
    const auto slope=[&](int x,int y){ const int r=1; const float gx=(h(min(n-1,x+r),y)-h(max(0,x-r),y))/(2*r*dx),gy=(h(x,min(n-1,y+r))-h(x,max(0,y-r)))/(2*r*dx); return std::sqrt(gx*gx+gy*gy); };
    const auto next=[&](int i){ int b=-1; float m=0; for (int k=0;k<8;++k) if (share[size_t(i)*8+k]>m) { m=share[size_t(i)*8+k]; b=(i/n+DY[k])*n+i%n+DX[k]; } return b; };
    std::map<int,vector<float>> bins; size_t rivers=0,uphill=0; for (size_t i=0;i<N;++i) if (area[i]>300 && h.h[i]>4 && locked[i]==0) { int j=int(i); float len=0; for (int k=0;k<16 && j>=0;++k) { const int q=next(j); if (q<0) break; len+=std::hypot(float(q%n-j%n),float(q/n-j/n))*dx; if (k==0) { ++rivers; uphill+=h.h[q]>h.h[i]+.01f; } j=q; } if (len>4 && j>=0 && h.h[i]>h.h[j]) bins[int(std::floor(std::log2(area[i])*2))].push_back((h.h[i]-h.h[j])/len); }
    double sx=0,sy=0,xx=0,xy=0,m=0; for (auto& [k,v]:bins) if (v.size()>60) { std::nth_element(v.begin(),v.begin()+v.size()/2,v.end()); const double X=(k+.5)/2*std::log(2.),Y=std::log(v[v.size()/2]); if (!quiet) std::printf("   area %.0f m2: slope %.3f\n",std::exp(X),std::exp(Y)); sx+=X; sy+=Y; xx+=X*X; xy+=X*Y; ++m; }
    size_t pits=0,loose=0,steepLoose=0,all=0,steepAll=0; double wet=0; for (int y=1;y<n-1;++y) for (int x=1;x<n-1;++x) { const size_t i=size_t(y)*n+x; bool low=true; for (int k=0;k<8;++k) low&=h(x+DX[k],y+DY[k])>=h.h[i]; pits+=low && w.full[i]>h.h[i]+.02f; if (w.full[i]>h.h[i]+.1f) wet+=dx*dx; const float g=slope(x,y); if (h.h[i]>4) { ++all; steepAll+=g>.7813f; } if (deposit.h[i]>.3f) { ++loose; steepLoose+=g>.7813f; } }
    std::printf("check: theta %.2f, pits %zu, standing water %.0f m2, river steps that go up %.3f %%, deposits thicker than 0.3 m on %.1f %% of the land, %.1f %% of them steeper than 38 degrees, %.0f %% of the mountain steeper than 38 degrees, rock cut %.0f m3, laid %.0f m3\n",-(m*xy-sx*sy)/(m*xx-sx*sx),pits,wet,rivers?100.*uphill/rivers:0,100.*loose/N,loose?100.*steepLoose/loose:0,all?100.*steepAll/all:0,cut,laid); }
  const double total=Now()-begin; uint64_t hash=1469598103934665603ull; for (const float v:h.h) { uint32_t u; memcpy(&u,&v,4); hash=(hash^u)*1099511628211ull; }
  float top=0,miss=0; int cn=0; for (float v:h.h) top=max(top,v); for (const auto& c:s.crests) for (size_t k=0;k<c.p.size();k+=8) { const V3 p=c.p[k]; float best=-1e9f; for (int j=-9;j<=9;++j) for (int i=-9;i<=9;++i) best=max(best,Cubic(h,p.x+i,p.y+j)); miss+=std::fabs(best-p.z); ++cn; }
  std::printf("%d points, %.2f m, %d threads: %.0f ms, hash %016llx, highest %.1f m, drawn crest points missed by %.1f m on average\n",n,dx,threads,total,(unsigned long long)hash,top,cn?miss/cn:0.f); for (auto& [k,v]:spent) std::printf("  %s %.0f",k.c_str(),v); std::puts("");
  if (out!="-") { std::ofstream f(out+".land",std::ios::binary); const uint32_t head[8]={0x444e414c,1,uint32_t(n),uint32_t(n),0,0,0,0}; f.write((const char*)head,16); float o[4]={dx,0,0,0}; f.write((const char*)o,16); for (const Grid* g:{&h,&flow,&deposit,&wear,&hand}) f.write((const char*)g->h.data(),N*4);
    const auto shade=[&](int x,int y,float* c,bool maps){ const float gx=(h(min(n-1,x+1),y)-h(max(0,x-1),y))/(2*dx),gy=(h(x,min(n-1,y+1))-h(x,max(0,y-1)))/(2*dx); const float l=1/std::sqrt(1+gx*gx+gy*gy); const float lit=max(0.f,(gx*.55f+gy*.45f+.7f)*l)*.95f+.08f; const size_t i=size_t(y)*n+x; float r=.8f,g=.8f,b=.78f; if (maps) { const float sl=std::sqrt(gx*gx+gy*gy); const bool sc=deposit.h[i]>.4f&&sl>.45f; if (sc) { r=.75f; g=.66f; b=.5f; } else if (sl<.55f) { r=.45f; g=.62f; b=.32f; } if (flow.h[i]>1200) { r=.2f; g=.4f; b=.9f; } } c[0]=r*lit; c[1]=g*lit; c[2]=b*lit; };
    Bmp(out+"_shade.bmp",n,[&](int x,int y,float* c){ shade(x,y,c,false); }); Bmp(out+"_maps.bmp",n,[&](int x,int y,float* c){ shade(x,y,c,true); }); }
}
