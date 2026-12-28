// view.exe tag level... : how close is the drawn rock to the exact rock? 48 views from standing height at random places, always the same.
// Bad: picture points nearer than 25 m whose light is more than 25 degrees off, or that show nothing or the back of a triangle.
// The exact pictures are kept in truth/. WORST=n lists the n worst views; SAVE=file writes the worst as a picture (exact, drawn, bad points).
#include <carver/CaveMesh.h>
#include <carver/Layout.h>
#include <carver/Sdf.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <thread>
#include <vector>
using namespace cave; using namespace cave::carver;
constexpr int W=192,H=120,N=48; constexpr float FAR_=25;
struct Px { glm::vec3 n; float t; };
struct Eye { glm::vec3 p,f,r,u; float yaw,pitch; };
static Eye Look(glm::vec3 p,float yaw,float pitch) { Eye e; e.p=p; e.yaw=yaw; e.pitch=pitch; const float y=glm::radians(yaw),q=glm::radians(pitch); e.f={-std::sin(y)*std::cos(q),std::sin(q),-std::cos(y)*std::cos(q)}; e.r={std::cos(y),0,-std::sin(y)}; e.u=glm::cross(e.r,e.f); return e; }
static bool Ray(const CaveSdf& sdf,glm::vec3 o,glm::vec3 d,float far,float& t) { t=.03f; float last=sdf.Eval(o+d*t); if (last>=0) return false; while (t<far) { const float b=t; t+=std::clamp(-last*.4f,.006f,.5f); const float now=sdf.Eval(o+d*t); if (now>=0) { float a=b,c=t; for (int i=0;i<14;++i) { const float m=.5f*(a+c); (sdf.Eval(o+d*m)>=0 ? c : a)=m; } t=c; return true; } last=now; } return false; }
int main(int argc,char** argv) {
  const std::string tag=argv[1]; double sumBad=0,sumAll=0; const char* save=std::getenv("SAVE"); const int worst=std::getenv("WORST")?atoi(std::getenv("WORST")):0;
  for (int a=2;a<argc;++a) {
    Layout layout; std::string error; if (!LoadLayout(argv[a],layout,&error)) continue; std::string name=argv[a]; name=name.substr(name.find_last_of("/\\")+1); name=name.substr(0,name.find('.'));
    const CaveSdf sdf(layout); std::vector<Px> truth(size_t(N)*W*H); std::vector<Eye> eyes; const std::string file="truth/"+name+(std::getenv("CL_OLD") ? "_old.bin" : ".bin"); const auto box=sdf.Bounds();
    if (FILE* f=fopen(file.c_str(),"rb")) { eyes.resize(N); fread(eyes.data(),sizeof(Eye),N,f); fread(truth.data(),sizeof(Px),truth.size(),f); fclose(f); }
    else {
      std::mt19937 r(7); const auto u=[&]{return float(r())/4294967296.f;};
      for (int tries=0;tries<200000 && int(eyes.size())<N;++tries) { const glm::vec3 o(glm::mix(box.min.x,box.max.x,u()),glm::mix(box.min.y,box.max.y+2,u()),glm::mix(box.min.z,box.max.z,u())); const float yaw=360*u(); float t; if (!Ray(sdf,o,{0,-1,0},60,t)) continue; const auto p=o-glm::vec3(0,t,0); const auto g=-sdf.Gradient(p,.02f); if (g.y<.75f*glm::length(g)) continue; bool room=true; for (float h=.1f;h<1.9f;h+=.15f) room&=sdf.Eval(p+glm::vec3(0,h,0))<0; if (!room) continue; const auto e=Look(p+glm::vec3(0,1.7f,0),yaw,-12);
        int near=0; for (int k=0;k<9;++k) { float s; near+=Ray(sdf,e.p,glm::normalize(e.f+e.r*((k%3-1)*.6f)+e.u*((k/3-1)*.35f)),12,s) && s>1.f; } if (near<4) continue; eyes.push_back(e); }
      if (int(eyes.size())<N) { std::printf("%s: only %zu places to stand\n",name.c_str(),eyes.size()); if (eyes.empty()) continue; while (int(eyes.size())<N) eyes.push_back(eyes[eyes.size()%7%eyes.size()]); }
      std::atomic<int> next{0}; std::vector<std::thread> all; const float k=std::tan(glm::radians(60.f)/2)/(H*.5f);
      for (int i=0;i<14;++i) all.emplace_back([&]{ for (int y;(y=next++)<N*H;) { const auto& e=eyes[y/H]; for (int x=0;x<W;++x) { const auto d=glm::normalize(e.f+e.r*((x+.5f-W*.5f)*k)-e.u*((y%H+.5f-H*.5f)*k)); auto& q=truth[size_t(y)*W+x]; float t; if (Ray(sdf,e.p,d,60,t)) { const auto p=e.p+d*t; const auto g=-sdf.Gradient(p,.004f); const float l=glm::length(g); q={l>1e-6f?g/l:-d,t}; } else q={glm::vec3(0),1e9f}; } } }); for (auto& t:all) t.join();
      if (FILE* f=fopen(file.c_str(),"wb")) { fwrite(eyes.data(),sizeof(Eye),N,f); fwrite(truth.data(),sizeof(Px),truth.size(),f); fclose(f); }
    }
    CaveMesher mesher; mesher.Update(layout); std::vector<Px> drawn(truth.size(),{glm::vec3(0),1e9f}); std::vector<unsigned char> back(truth.size()); const float K=(H*.5f)/std::tan(glm::radians(60.f)/2); std::atomic<int> next{0}; std::vector<std::thread> all;
    for (int i=0;i<14;++i) all.emplace_back([&]{ for (int v;(v=next++)<N;) { const auto& e=eyes[v]; Px* out=&drawn[size_t(v)*W*H]; unsigned char* bk=&back[size_t(v)*W*H]; for (const auto& [key,c]:mesher.Chunks()) { const auto& m=c.mesh; for (size_t t=0;t+2<m.indices.size();t+=3) {
      const Vertex* p[3]; glm::vec3 q[5]; float z[3]; int behind=0; for (int i=0;i<3;++i) { p[i]=&m.vertices[m.indices[t+i]]; z[i]=glm::dot(p[i]->position-e.p,e.f); behind+=z[i]<.03f; } if (behind==3) continue; if (std::min({z[0],z[1],z[2]})>62) continue;
      const auto n=glm::cross(p[1]->position-p[0]->position,p[2]->position-p[0]->position); const bool away=glm::dot(n,e.p-p[0]->position)<0; struct V { glm::vec3 s; glm::vec3 n; }; V poly[4]; int count=0;
      for (int i=0;i<3;++i) { const int j=(i+1)%3; const auto put=[&](glm::vec3 at,glm::vec3 nn){ const auto d=at-e.p; const float zz=std::max(glm::dot(d,e.f),1e-4f); poly[count++]={{W*.5f+K*glm::dot(d,e.r)/zz,H*.5f-K*glm::dot(d,e.u)/zz,1/zz},nn}; }; if (z[i]>=.03f) put(p[i]->position,p[i]->normal); if ((z[i]>=.03f)!=(z[j]>=.03f)) { const float s=(.03f-z[i])/(z[j]-z[i]); put(glm::mix(p[i]->position,p[j]->position,s),glm::mix(p[i]->normal,p[j]->normal,s)); } }
      for (int f=1;f+1<count;++f) { const V &A=poly[0],&B=poly[f],&C=poly[f+1]; const float area=(B.s.x-A.s.x)*(C.s.y-A.s.y)-(C.s.x-A.s.x)*(B.s.y-A.s.y); if (std::abs(area)<1e-7f) continue; const int x0=std::max(0,int(std::min({A.s.x,B.s.x,C.s.x})-.5f)),x1=std::min(W-1,int(std::max({A.s.x,B.s.x,C.s.x}))),y0=std::max(0,int(std::min({A.s.y,B.s.y,C.s.y})-.5f)),y1=std::min(H-1,int(std::max({A.s.y,B.s.y,C.s.y})));
        for (int y=y0;y<=y1;++y) for (int x=x0;x<=x1;++x) { const float px=x+.5f,py=y+.5f; const float b0=((B.s.x-px)*(C.s.y-py)-(C.s.x-px)*(B.s.y-py))/area,b1=((C.s.x-px)*(A.s.y-py)-(A.s.x-px)*(C.s.y-py))/area,b2=1-b0-b1; if (b0<0||b1<0||b2<0) continue; const float iz=b0*A.s.z+b1*B.s.z+b2*C.s.z; const float X=(px-W*.5f)/K,Y=(py-H*.5f)/K; const float d=std::sqrt(1+X*X+Y*Y)/iz; auto& o=out[size_t(y)*W+x]; if (d>=o.t) continue; const auto nn=A.n*(b0*A.s.z)+B.n*(b1*B.s.z)+C.n*(b2*C.s.z); const float l=glm::length(nn); o={l>1e-9f?nn/l:glm::vec3(0,1,0),d}; bk[size_t(y)*W+x]=away; } } } } } }); for (auto& t:all) t.join();
    struct Score { float share; int view; }; std::vector<Score> scores; double bad=0,all_=0,red=0,far=0; const float lim=std::cos(glm::radians(25.f)); std::vector<unsigned char> mark(truth.size());
    for (int v=0;v<N;++v) { double b=0,c=0; for (int i=0;i<W*H;++i) { const size_t k=size_t(v)*W*H+i; const auto &t=truth[k],&d=drawn[k]; if (t.t>FAR_) continue; ++c; const bool away=std::abs(d.t-t.t)>.25f; static const bool byFar=std::getenv("BYFAR")!=nullptr; const bool wrong=byFar ? away : back[k] || d.t>1e8f || glm::dot(t.n,d.n)<lim; if (wrong) {++b; mark[k]=1;} red+=back[k]; far+=away; } bad+=b; all_+=c; scores.push_back({float(b/std::max(c,1.)),v}); }
    std::sort(scores.begin(),scores.end(),[](auto x,auto y){return x.share>y.share;}); sumBad+=bad/std::max(all_,1.); sumAll+=1;
    std::printf("%-6s %-18s wrong light %5.2f %%, backs %.3f %%, more than 25 cm off %5.2f %%, worst view %4.1f %%\n",tag.c_str(),name.c_str(),100*bad/all_,100*red/all_,100*far/all_,100*scores[0].share);
    for (int i=0;i<worst;++i) { const auto& e=eyes[scores[i].view]; std::printf("     view %d: %.1f %%  --camera %.2f,%.2f,%.2f,%.1f,%.1f\n",scores[i].view,100*scores[i].share,e.p.x,e.p.y,e.p.z,e.yaw,e.pitch); }
    if (save) { const int M=std::min(6,std::max(worst,1)),w=W*3+8,h=H*M,row=(w*3+3)&~3; std::vector<unsigned char> f(54+size_t(row)*h,40); auto put=[&](int a,uint32_t q){memcpy(&f[a],&q,4);}; f[0]='B'; f[1]='M'; put(2,uint32_t(f.size())); put(6,0); put(10,54); put(14,40); put(18,w); put(22,h); f[26]=1; f[27]=0; f[28]=24; f[29]=0; put(30,0); put(34,row*h); put(38,0); put(42,0); put(46,0); put(50,0);
      const auto shade=[&](const Px& q){ if (q.t>1e8f) return glm::vec3(.55f,.65f,.8f); const float sun=std::max(glm::dot(q.n,glm::normalize(glm::vec3(.45f,.8f,.4f))),0.f),sky=.5f+.5f*q.n.y; return glm::vec3(.62f,.55f,.46f)*(.25f+.35f*sky+.6f*sun); };
      const std::vector<int> pick=[&]{ std::vector<int> v; if (const char* only=std::getenv("VIEWS")) { for (const char* c=only;*c;) { char* e; v.push_back(int(strtol(c,&e,10))); c=*e==','?e+1:e; } } else for (int i=0;i<M;++i) v.push_back(scores[i].view); return v; }();
      for (int i=0;i<std::min(M,int(pick.size()));++i) for (int y=0;y<H;++y) for (int x=0;x<W;++x) { const size_t k=size_t(pick[i])*W*H+y*W+x; const glm::vec3 cs[3]={shade(truth[k]),back[k]?glm::vec3(.9f,.1f,.1f):shade(drawn[k]),mark[k]?glm::vec3(1,.2f,.1f):shade(truth[k])*.5f}; for (int s=0;s<3;++s) for (int c=0;c<3;++c) f[54+size_t(row)*(h-1-(i*H+y))+(s*(W+4)+x)*3+c]=(unsigned char)(255*std::pow(glm::clamp(cs[s][2-c],0.f,1.f),1/1.6f)); }
      if (FILE* o=fopen(save,"wb")) { fwrite(f.data(),1,f.size(),o); fclose(o); } }
    std::fflush(stdout);
  }
  if (sumAll>1) std::printf("%-6s mean of all levels: wrong light %.2f %%\n",tag.c_str(),100*sumBad/sumAll);
}
