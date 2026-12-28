// land.exe scene.txt out_prefix [points] : whole mountains from drawn lines. Plain C++20, processor only.
// THREADS=1 uses one core. OLD=<other out_prefix> with LIMIT=<x,y,radius> keeps the old heights outside the valleys around that place.
#include <algorithm>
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
  std::map<std::string,float> v{{"steep",1.15f},{"cut",22},{"round",0},{"fill",7},{"floor",.035f},{"bands",0},{"bandheight",14},{"dip",.05f},{"cap",0},{"scree",1},{"repose",.72f},{"jag",.05f},{"rough",.6f},{"bank",1.1f},{"wild",1},{"smooth",0},{"edge",30},{"valley",26},{"cliffs",1.05f}};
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

static double Now() { return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static std::map<std::string,double> spent; struct Clock { const char* n; double a=Now(); ~Clock(){ spent[n]+=Now()-a; } };
static const int DX[8]={1,1,0,-1,-1,-1,0,1},DY[8]={0,1,1,1,0,-1,-1,-1}; static const float DL[8]={1,1.41421356f,1,1.41421356f,1,1.41421356f,1,1.41421356f};

struct Water { vector<int> order; vector<float> full; }; // order: from the outlets upward
// Priority flood (Barnes, Lehman, Mulla 2014): visits the points from the lowest outlet upward and raises pits until they spill.
static Water Flood(const Grid& g,const vector<uint8_t>& kind) {
  Clock c{"flood"}; const int n=g.n; const size_t N=g.h.size(); Water w; w.order.reserve(N); w.full=g.h; vector<uint8_t> seen(N,0);
  const auto key=[&](int i){ union{float f;uint32_t u;} a; a.f=w.full[i]+4096.f; return (uint64_t(a.u)<<32)|uint32_t(i); };
  std::priority_queue<uint64_t,vector<uint64_t>,std::greater<uint64_t>> q; const float eps=.0006f;
  for (int i=0;i<int(N);++i) if (kind[i]==1) { seen[i]=1; q.push(key(i)); }
  while (!q.empty()) { const int i=int(uint32_t(q.top())); q.pop(); w.order.push_back(i); const int x=i%n,y=i/n;
    for (int k=0;k<8;++k) { const int X=x+DX[k],Y=y+DY[k]; if (X<0||Y<0||X>=n||Y>=n) continue; const int j=Y*n+X; if (seen[j]) continue; seen[j]=1; w.full[j]=max(w.full[j],w.full[i]+eps*DL[k]); q.push(key(j)); } }
  return w;
}
// Water spreads over all lower neighbours on open slopes and gathers in one bed once enough land drains through a point.
static void Gather(const Grid& g,const vector<uint8_t>& kind,const Water& w,vector<float>& area,vector<float>& share,float bed,uint32_t seed) {
  Clock c{"gather"}; const int n=g.n; const size_t N=g.h.size(); area.assign(N,g.dx*g.dx); share.assign(N*8,0.f);
  for (size_t o=N;o-->0;) { const int i=w.order[o]; const int x=i%n,y=i/n; float s[8],sum=0,top=0; const float A=area[i];
    for (int pass=0;pass<2 && top<=0;++pass) for (int k=0;k<8;++k) { s[k]=0; const int X=x+DX[k],Y=y+DY[k]; if (X<0||Y<0||X>=n||Y>=n) continue; const int j=Y*n+X; if (!pass && kind[j]==2 && kind[i]!=2) continue; const float d=w.full[i]-w.full[j]; if (d<=0) continue; s[k]=d/DL[k]*(1+.25f*((Hash(X,Y,seed+k)&255)/255.f)); top=max(top,s[k]); }
    if (top<=0 || kind[i]==1) { if (top<=0) continue; }
    const float p=1.4f+9*min(1.f,A/bed); for (int k=0;k<8;++k) if (s[k]>0) { s[k]=std::pow(s[k]/top,p); if (s[k]<.02f) s[k]=0; sum+=s[k]; }
    for (int k=0;k<8;++k) if (s[k]>0) { const float q=s[k]/sum; share[size_t(i)*8+k]=q; area[size_t(y+DY[k])*n+x+DX[k]]+=A*q; } }
}
static void Bmp(const std::string& f,int n,const std::function<void(int,int,float*)>& px) { const int row=(n*3+3)&~3; vector<uint8_t> d(54+size_t(row)*n,0); const auto put=[&](int o,uint32_t v){ memcpy(&d[o],&v,4); }; d[0]='B'; d[1]='M'; put(2,uint32_t(d.size())); put(10,54); put(14,40); put(18,n); put(22,n); d[26]=1; d[28]=24; Rows(n,[&](int y){ for (int x=0;x<n;++x) { float c[3]; px(x,n-1-y,c); for (int k=0;k<3;++k) d[54+size_t(y)*row+x*3+2-k]=uint8_t(std::clamp(c[k],0.f,1.f)*255); } }); std::ofstream(f,std::ios::binary).write((char*)d.data(),d.size()); }

int main(int argc,char** argv) {
  Scene s; if (argc<3 || !Load(argv[1],s)) { std::puts("land scene.txt out_prefix [points]"); return 1; } if (argc>3) s.points=atoi(argv[3]);
  threads=getenv("THREADS")?atoi(getenv("THREADS")):int(std::thread::hardware_concurrency()); pool.Start(threads); const std::string out=argv[2]; const bool quiet=getenv("QUIET")!=nullptr;
  const double begin=Now(); const float size=s.size; const float steep=s["steep"],river=s["cut"],round=s["round"],bands=s["bands"],bandH=s["bandheight"],cap=s["cap"],fill=s["fill"];
  // The crest gets its own small towers and notches between the drawn points.
  const auto crestZ=[&](V2 q,float z,float t){ const float u=t/8-std::floor(t/8); return z*(1+min(1.f,6*u*(1-u))*s["jag"]*(1.6f*Noise(q.x/34,q.y/34,s.seed+50)+.9f*Noise(q.x/13,q.y/13,s.seed+51)+.4f*Noise(q.x/5,q.y/5,s.seed+52))); };
  Grid h,fit; vector<uint8_t> kind; vector<float> pin,area,share; Water w; Grid loose,looseTop; Grid h0;
  const auto flatten=[&](Grid& g){ if (s.flats.empty() && s.roads.empty()) return; const float bank=s["bank"]; Rows(g.n,[&](int y){ for (int x=0;x<g.n;++x) { const V2 q{x*g.dx,y*g.dx}; float& v=g(x,y);
      for (int pass=0;pass<2;++pass) { float d=1e9f,z=0; if (pass==0) { if (s.roads.empty()) continue; const Near r=Nearest(s.roads,q); d=r.d; z=r.z; } else for (size_t i=0;i<s.flats.size();++i) { const float e=std::hypot(q.x-s.flats[i].x,q.y-s.flats[i].y)-s.flatR[i]; if (e<d) { d=e; z=s.flats[i].z; } }
        const float m=1.5f; if (d<m) v=z; else if (d<80) { const float r=(d-m)*bank+.07f*(d-m)*(d-m); v=v>z?min(v,z+SMin(r,v-z,min(6.f,r+.01f))):max(v,z-r*.8f); } } } }); };
  vector<int> sizes; for (int n=s.points;;n=(n+1)/2) { sizes.push_back(n); if (n<=80) break; } std::reverse(sizes.begin(),sizes.end());
  const auto surfaceAt=[&](int n){ // outlets, river beds and crests on this grid
    Clock c{"lines"}; const size_t N=size_t(n)*n; kind.assign(N,0); pin.assign(N,0); const float dx=size/(n-1);
    Rows(n,[&](int y){ for (int x=0;x<n;++x) { const size_t i=size_t(y)*n+x; const V2 q{x*dx,y*dx}; const float e=min(min(q.x,q.y),min(size-q.x,size-q.y)); 
      const float edge=s["edge"]*(.55f+.45f*Noise(q.x/60,q.y/60,s.seed+9)); if (e<=max(edge,dx*.5f)) { kind[i]=1; pin[i]=0; }
      const Near r=Nearest(s.crests,{q.x+2.5f*Noise(q.x/21,q.y/21,s.seed+7),q.y+2.5f*Noise(q.x/21,q.y/21,s.seed+8)}); if (r.d<dx*.71f && kind[i]==0) { kind[i]=2; pin[i]=max(.5f,crestZ(q,r.z,r.t)); }
      if (!s.rivers.empty()) { const Near v=Nearest(s.rivers,q); const float half=s["valley"]*.5f*(1+.55f*Noise(q.x/52,q.y/52,s.seed+11)+.25f*Noise(q.x/19,q.y/19,s.seed+12)); if (v.d<max(dx*.71f,half)) { kind[i]=1; pin[i]=v.z-fill; } } } }); };
  for (size_t l=0;l<sizes.size();++l) {
    const int n=sizes[l]; const double t0=Now(); surfaceAt(n); const size_t N=size_t(n)*n; const float dx=size/(n-1);
    if (l==0) { h=Make(n,size); fit=Make(n,size,1); Rows(n,[&](int y){ for (int x=0;x<n;++x) { const V2 q{x*dx,y*dx}; const Near c=Nearest(s.crests,q); float base=0,d=min(min(q.x,q.y),min(size-q.x,size-q.y)); if (!s.rivers.empty()) { const Near r=Nearest(s.rivers,q); if (r.d<d) { d=r.d; base=r.z; } } h(x,y)=base+max(0.f,c.z-base)*d/(d+c.d+1)+s["wild"]*(6*Noise(q.x/70,q.y/70,s.seed)+5*Noise(q.x/33,q.y/33,s.seed+1)+3*Noise(q.x/16,q.y/16,s.seed+2)); } }); h0=h; }
    else { const Grid from=h; h=Make(n,size); const float bend=s["wild"]*1.1f*from.dx; Rows(n,[&](int y){ for (int x=0;x<n;++x) { const float X=x*dx,Y=y*dx,c=from.dx*7; h(x,y)=Cubic(from,X+bend*Noise(X/c,Y/c,s.seed+110+uint32_t(l)),Y+bend*Noise(X/c,Y/c,s.seed+130+uint32_t(l))); } }); fit=Resize(fit,n,size); Rows(n,[&](int y){ for (int x=0;x<n;++x) { const V2 q{x*dx,y*dx}; h(x,y)+=s["wild"]*dx*.35f*(Noise(q.x/dx/5,q.y/dx/5,s.seed+20+uint32_t(l))+Noise(q.x/dx/2.3f,q.y/dx/2.3f,s.seed+40+uint32_t(l))); } }); }
    const int rounds=n<=80?40:n<=160?24:n<=320?12:n<=640?6:n<=1300?3:1; const float bed=(river/steep)*(river/steep);
    for (int it=0;it<rounds;++it) {
      for (size_t i=0;i<N;++i) if (kind[i]==1) h.h[i]=pin[i];
      if (it==0) flatten(h);
      w=Flood(h,kind); Gather(h,kind,w,area,share,bed,s.seed+uint32_t(l)*100);
      { Clock c{"profile"}; vector<float> foot(N,0.f); const float A0=bed; const float keep=it<rounds/2?.25f:.4f; Grid up=h;
        for (size_t o=0;o<N;++o) { const int i=w.order[o]; if (kind[i]==1) { up.h[i]=pin[i]; foot[i]=pin[i]; continue; }
          float z=0,d=0,b=0; const int x=i%n,y=i/n; for (int k=0;k<8;++k) if (const float q=share[size_t(i)*8+k];q>0) { const size_t j=size_t(y+DY[k])*n+x+DX[k]; z+=q*up.h[j]; d+=q*DL[k]*dx; b+=q*foot[j]; }
          const float A=area[i]; const V2 q{x*dx,y*dx}; // slope of the steady river profile, limited to the resting angle near the crest
          float S=river/std::sqrt(A+A0); if (round>0) S*=std::sqrt(A)/(std::sqrt(A)+round);
          S*=fit.h[i];
          const float hard=1+.35f*Noise(q.x/48,q.y/48,s.seed+60)+.2f*Noise(q.x/17,q.y/17,s.seed+61); S*=hard;
          if (bands>0) { const float zz=(z+s["dip"]*(q.x*.8f+q.y*.6f)+4*Noise(q.x/90,q.y/90,s.seed+70))/bandH; const float f=zz-std::floor(zz); const int no=int(std::floor(zz)); const float strong=.55f+.45f*((Hash(no,3,s.seed)&255)/255.f); const float cliff=Smooth(.52f,.60f,f)*(1-Smooth(.90f,.98f,f)); S*=Mix(1-.55f*bands*strong,1+4.5f*bands*strong,cliff); }
          if (cap>0 && z>cap+2*Noise(q.x/60,q.y/60,s.seed+80)) S=.03f;
          up.h[i]=z+S*d; foot[i]=b; }
        for (size_t i=0;i<N;++i) h.h[i]=Mix(up.h[i],h.h[i],kind[i]==1?0:it+1==rounds?.15f:keep);
        if (l<4 || it+1<rounds || rounds==1) { // the slopes below each crest grow or shrink until the crest stands as high as drawn
          Grid v=Make(n,size); vector<float> q(N,0.f); vector<float> want(N,0.f),much(N,0.f); for (size_t o=N;o-->0;) { const int i=w.order[o]; if (kind[i]==1) continue; const int x=i%n,y=i/n; if (kind[i]!=2) for (int k=0;k<8;++k) { const int X=x+DX[k],Y=y+DY[k]; if (X<0||Y<0||X>=n||Y>=n) continue; const size_t j=size_t(Y)*n+X; if (kind[j]==2 && up.h[i]-foot[i]>1.5f && pin[j]-foot[i]>1) { want[i]+=std::clamp((pin[j]-foot[i])/(up.h[i]-foot[i]+river/std::sqrt(bed)*dx),.4f,2.5f); much[i]+=1; } } if (much[i]>0) for (int k=0;k<8;++k) if (const float q=share[size_t(i)*8+k];q>0) { const size_t j=size_t(y+DY[k])*n+x+DX[k]; want[j]+=q*want[i]; much[j]+=q*much[i]; } }
          for (size_t i=0;i<N;++i) if (kind[i]!=1 && much[i]>.05f) { v.h[i]=std::clamp(fit.h[i]*std::pow(want[i]/much[i],.6f),.12f,4.f); q[i]=min(1.f,much[i]); } else if (kind[i]==1 && (i%7)==0) { v.h[i]=fit.h[i]; q[i]=.02f; }
          if (n<=640) { fit=Spread(v,q,size); Blur(fit,6); } }
      }
      if (it+1<rounds) flatten(h);
    }
    { Clock c{"crest"}; Grid v=Make(n,size); vector<float> q(N,0.f); // what is still missing at the crest, spread down each side
      Rows(n,[&](int y){ for (int x=0;x<n;++x) { const size_t i=size_t(y)*n+x; if (kind[i]==1) { q[i]=1; continue; } if (kind[i]==2) continue; float a=0,m=0; for (int k=0;k<8;++k) { const int X=x+DX[k],Y=y+DY[k]; if (X<0||Y<0||X>=n||Y>=n) continue; const size_t j=size_t(Y)*n+X; if (kind[j]==2) { a+=pin[j]-steep*.8f*DL[k]*dx; m+=1; } } if (m>0) { v.h[i]=std::clamp(a/m-h.h[i],-70.f,70.f); q[i]=1; } } });
      Grid r=Spread(v,q,size); for (size_t i=0;i<N;++i) { if (kind[i]==0) h.h[i]+=r.h[i]; else if (kind[i]==2) h.h[i]=pin[i]; } }
    // Loose rock: steep faces shed it, it slides to its resting angle and stays at the foot. Done on the grid nearest to 2 m.
    if (s["scree"]>0 && (l+1==sizes.size() || size/(sizes[l+1]-1)<1.4f) && looseTop.h.empty()) { Clock c{"scree"};
      loose=Make(n,size); const float rep=s["repose"]; vector<float> shed(N,0.f),out(N); Rows(n,[&](int y){ if (y<1||y>=n-1) return; for (int x=1;x<n-1;++x) { const float gx=(h(x+1,y)-h(x-1,y))/(2*dx),gy=(h(x,y+1)-h(x,y-1))/(2*dx),g=std::sqrt(gx*gx+gy*gy); if (g>s["cliffs"]) shed[size_t(y)*n+x]=s["scree"]*.03f*min(1.5f,g-s["cliffs"])*(1+.6f*Noise(x*dx/30,y*dx/30,s.seed+90)); } });
      Grid next=loose; vector<float> flux(N*8); const int T=int(360*min(1.f,2/dx*.6f+.4f)); for (int t=0;t<T;++t) {
        Rows(n,[&](int y){ for (int x=0;x<n;++x) { const size_t i=size_t(y)*n+x; if (t<T*2/3) loose.h[i]+=shed[i]; } });
        Rows(n,[&](int y){ for (int x=0;x<n;++x) { const size_t i=size_t(y)*n+x; const float a=h.h[i]+loose.h[i]; float sum=0; float e[8]; for (int k=0;k<8;++k) { const int X=x+DX[k],Y=y+DY[k]; e[k]=0; if (X<0||Y<0||X>=n||Y>=n) continue; const size_t j=size_t(Y)*n+X; e[k]=max(0.f,a-h.h[j]-loose.h[j]-rep*DL[k]*dx); sum+=e[k]; } const float move=sum>0?min(loose.h[i],.22f*sum)/sum:0; for (int k=0;k<8;++k) flux[i*8+k]=e[k]*move; } });
        Rows(n,[&](int y){ for (int x=0;x<n;++x) { const size_t i=size_t(y)*n+x; float v=loose.h[i]; for (int k=0;k<8;++k) { v-=flux[i*8+k]; const int X=x-DX[k],Y=y-DY[k]; if (X>=0&&Y>=0&&X<n&&Y<n) v+=flux[(size_t(Y)*n+X)*8+k]; } next.h[i]=v; } }); std::swap(next.h,loose.h); }
      Blur(loose,dx); looseTop=loose; for (size_t i=0;i<N;++i) looseTop.h[i]+=h.h[i]; }
    for (float v:h.h) if (!(std::fabs(v)<5000)) { std::printf("bad height %f on grid %d\n",v,n); return 2; }
    if (!quiet) std::printf("grid %4d (%.2f m): %.0f ms\n",n,dx,Now()-t0);
  }
  const int n=h.n; const size_t N=h.h.size(); const float dx=h.dx; Grid rock=h; Grid deposit=Make(n,size);
  { Clock c{"finish"}; if (s["smooth"]>0) Blur(h,s["smooth"]);
    Rows(n,[&](int y){ for (int x=0;x<n;++x) { const V2 q{x*dx,y*dx}; float& v=h(x,y); const float before=v; // small roughness of bare rock
      const float gx=(rock(min(n-1,x+1),y)-rock(max(0,x-1),y))/(2*dx),gy=(rock(x,min(n-1,y+1))-rock(x,max(0,y-1)))/(2*dx); const float g=Smooth(.5f,1.1f,std::sqrt(gx*gx+gy*gy)); const float a=1-std::fabs(Noise(q.x/9,q.y/9,s.seed+30)),b=1-std::fabs(Noise(q.x/4,q.y/4,s.seed+31)); v+=g*s["rough"]*(1.5f*(a-.7f)+.7f*(b-.7f)); 
      if (!looseTop.h.empty()) { const float t=Cubic(loose,q.x,q.y); if (t>.05f) { const float top=Cubic(looseTop,q.x,q.y); v=Mix(v,SMax(v,top,1.f),Smooth(.1f,.9f,t)); } }
      if (!s.rivers.empty()) { const Near r=Nearest(s.rivers,q); const float wob=1+.5f*Noise(q.x/45,q.y/45,s.seed+33); const float bank=max(0.f,r.d-3.5f*wob); const float floor=r.z+s["floor"]*bank*wob+.9f*Smooth(0,3,bank)+.25f*Noise(q.x/14,q.y/14,s.seed+34)*Smooth(4,12,bank)-.5f; const float edge=min(min(q.x,q.y),min(size-q.x,size-q.y)); const float in=Smooth(8,45,edge); if (r.d<150) v=Mix(v,SMax(v,floor,2.5f),in); }
      deposit(x,y)=max(0.f,v-max(before,rock(x,y))); } });
    // Fans: where a side valley with enough water meets the floor
    if (!s.rivers.empty()) { struct Fan { float x,y,z,a; }; vector<Fan> fans; for (size_t o=0;o<N;++o) { const int i=w.order[o]; if (area[i]<1500 || kind[i]==1 || deposit.h[i]<.4f || deposit.h[i]>2.2f) continue; const float x=(i%n)*dx,y=(i/n)*dx; const Near r=Nearest(s.rivers,{x,y}); if (r.d<8 || r.d>120) continue; fans.push_back({x,y,h.h[i],area[i]}); }
      std::stable_sort(fans.begin(),fans.end(),[](const Fan& a,const Fan& b){ return a.a>b.a; }); vector<Fan> few; for (const auto& f:fans) { bool ok=true; for (const auto& g:few) ok&=std::hypot(f.x-g.x,f.y-g.y)>32; if (ok) few.push_back(f); } if (!quiet) std::printf("%zu fans\n",few.size());
      Rows(n,[&](int y){ for (int x=0;x<n;++x) for (const auto& f:few) { const float d=std::hypot(x*dx-f.x,y*dx-f.y); if (d>90) continue; const float lift=min(5.f,.045f*std::sqrt(f.a)); const float a=std::atan2(y*dx-f.y,x*dx-f.x); const float c=f.z+lift-max(0.f,d-45)*max(0.f,d-45)*.012f-d*.13f*(1+.18f*Noise(a*4,d/30,s.seed+35)); float& v=h(x,y); const float b=SMax(v,c,1.5f); deposit(x,y)+=b-v; v=b; } }); }
    flatten(h); }
  // Limited edit: outside the valleys around the moved place the old land stays, bit for bit
  if (getenv("OLD") && getenv("LIMIT")) { std::ifstream f(std::string(getenv("OLD"))+".land",std::ios::binary); char head[32]; f.read(head,32); vector<float> old(N); f.read((char*)old.data(),N*4); float cx,cy,cr; if (f && sscanf(getenv("LIMIT"),"%f,%f,%f",&cx,&cy,&cr)==3) { Rows(n,[&](int y){ for (int x=0;x<n;++x) { const size_t i=size_t(y)*n+x; const float k=1-Smooth(cr*.6f,cr,std::hypot(x*dx-cx,y*dx-cy)); h.h[i]=k<=0?old[i]:Mix(old[i],h.h[i],k); } }); flatten(h); } }
  // Final maps from the finished surface
  Grid hand=Make(n,size),flow=Make(n,size),wear=Make(n,size); { for (size_t i=0;i<N;++i) if (kind[i]==1 && pin[i]!=0) kind[i]=0; w=Flood(h,kind); Gather(h,kind,w,area,share,60.f,s.seed); Clock c{"maps"};
    for (size_t o=0;o<N;++o) { const int i=w.order[o]; flow.h[i]=area[i]; if (kind[i]==1 || area[i]>1200) { hand.h[i]=0; continue; } float z=0; const int x=i%n,y=i/n; for (int k=0;k<8;++k) if (const float q=share[size_t(i)*8+k];q>0) { const size_t j=size_t(y+DY[k])*n+x+DX[k]; z+=q*(hand.h[j]+max(0.f,h.h[i]-h.h[j])); } hand.h[i]=z; }
    Grid env=h; Blur(env,14); for (size_t i=0;i<N;++i) wear.h[i]=max(0.f,env.h[i]-h.h[i]); }
  const double total=Now()-begin; uint64_t hash=1469598103934665603ull; for (const float v:h.h) { uint32_t u; memcpy(&u,&v,4); hash=(hash^u)*1099511628211ull; }
  float top=0,miss=0; int cn=0; for (float v:h.h) top=max(top,v); for (const auto& c:s.crests) for (size_t k=0;k<c.p.size();k+=8) { const V3 p=c.p[k]; float best=-1e9f; for (int j=-6;j<=6;++j) for (int i=-6;i<=6;++i) best=max(best,Cubic(h,p.x+i,p.y+j)); miss+=std::fabs(best-p.z); ++cn; }
  std::printf("%d points, %.2f m, %d threads: %.0f ms, hash %016llx, highest %.1f m, drawn crest points missed by %.1f m on average\n",n,dx,threads,total,(unsigned long long)hash,top,cn?miss/cn:0.f); for (auto& [k,v]:spent) std::printf("  %s %.0f",k.c_str(),v); std::puts("");
  if (out!="-") { std::ofstream f(out+".land",std::ios::binary); const uint32_t head[8]={0x444e414c,1,uint32_t(n),uint32_t(n),0,0,0,0}; f.write((const char*)head,16); float o[4]={dx,0,0,0}; f.write((const char*)o,16); for (const Grid* g:{&h,&flow,&deposit,&wear,&hand}) f.write((const char*)g->h.data(),N*4);
    const auto shade=[&](int x,int y,float* c,bool maps){ const float gx=(h(min(n-1,x+1),y)-h(max(0,x-1),y))/(2*dx),gy=(h(x,min(n-1,y+1))-h(x,max(0,y-1)))/(2*dx); const float l=1/std::sqrt(1+gx*gx+gy*gy); const float lit=max(0.f,(gx*.55f+gy*.45f+.7f)*l)*.95f+.08f; const size_t i=size_t(y)*n+x; float r=.8f,g=.8f,b=.78f; if (maps) { const float sl=std::sqrt(gx*gx+gy*gy); const bool sc=deposit.h[i]>.4f&&sl>.45f; if (sc) { r=.75f; g=.66f; b=.5f; } else if (sl<.55f) { r=.45f; g=.62f; b=.32f; } if (flow.h[i]>1200) { r=.2f; g=.4f; b=.9f; } } c[0]=r*lit; c[1]=g*lit; c[2]=b*lit; };
    Bmp(out+"_shade.bmp",n,[&](int x,int y,float* c){ shade(x,y,c,false); }); Bmp(out+"_maps.bmp",n,[&](int x,int y,float* c){ shade(x,y,c,true); }); }
}
