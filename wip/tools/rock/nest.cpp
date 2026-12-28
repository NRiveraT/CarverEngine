// Is the nested outline right everywhere? Sign against point in polygon, never steeper than 1, true arcs, how fast.
#include <carver/Terrain.h>
#include <carver/Sdf.h>
#include <chrono>
#include <cstdio>
#include <random>
using namespace cave; using namespace cave::carver;
using V=std::vector<glm::vec2>;
static bool In(const V& o,glm::vec2 p) { bool in=false; for (size_t i=0,j=o.size()-1;i<o.size();j=i++) if ((o[i].y>p.y)!=(o[j].y>p.y) && p.x<(o[j].x-o[i].x)*(p.y-o[i].y)/(o[j].y-o[i].y)+o[i].x) in=!in; return in; }
static bool Simple(const V& o) { const int n=int(o.size()); const auto c=[](glm::vec2 a,glm::vec2 b,glm::vec2 q){return (b.x-a.x)*(q.y-a.y)-(b.y-a.y)*(q.x-a.x);}; for (int i=0;i<n;++i) for (int j=i+2;j<n;++j) { if (i==0&&j==n-1) continue; const auto a=o[i],b=o[(i+1)%n],d=o[j],e=o[(j+1)%n]; if (c(a,b,d)*c(a,b,e)<=0 && c(d,e,a)*c(d,e,b)<=0) return false; } return true; }
int main() {
  std::mt19937 g(5); auto u=[&](float a,float b){return a+(b-a)*float(g()%100000)/100000.f;};
  std::vector<std::pair<std::string,V>> all={{"square",{{0,0},{8,0},{8,8},{0,8}}},{"L",{{0,0},{8,0},{8,3},{3,3},{3,8},{0,8}}},{"U",{{0,0},{9,0},{9,8},{6,8},{6,3},{3,3},{3,8},{0,8}}},{"comb",{{0,0},{12,0},{12,6},{10,6},{10,2},{8,2},{8,6},{6,6},{6,2},{4,2},{4,6},{2,6},{2,2},{0,2}}},
    {"spiral",{{0,0},{12,0},{12,12},{2,12},{2,4},{8,4},{8,8},{6,8},{6,6},{4,6},{4,10},{10,10},{10,2},{0,2}}},{"arrow",{{0,0},{6,3},{12,0},{6,12}}},{"clockwise L",{{0,8},{3,8},{3,3},{8,3},{8,0},{0,0}}}};
  for (int k=0;k<400;++k) { const int n=5+int(g()%40); V o; for (int i=0;i<n;++i) { const float a=6.2831853f*(i+u(-.3f,.3f))/n, r=u(2,12); o.push_back({r*std::cos(a),r*std::sin(a)}); } if (g()&1) std::reverse(o.begin(),o.end()); if (Simple(o)) all.push_back({"star "+std::to_string(n),o}); }
  for (int k=0;k<4000 && all.size()<1000;++k) { const int n=5+int(g()%7); V o; for (int i=0;i<n;++i) o.push_back({u(-10,10),u(-10,10)}); if (Simple(o)) all.push_back({"wild "+std::to_string(n),o}); }
  size_t bad=0,badShapes=0,steep=0,points=0; float worst=0,most=0;
  for (auto& [name,o]:all) {
    TerrainField::Form f; f.outline=o; f.edge=0; f.Nest(); size_t b=0;
    for (int i=0;i<3000;++i) { const glm::vec2 p(u(-14,14),u(-14,14)); const float w=f.Walls(p); if (std::abs(w)<1e-3f) continue; ++points; if ((w<0)!=In(o,p)) ++b; }
    if (b) { ++badShapes; bad+=b; if (badShapes<6) std::printf("wrong side: %s, %zu of 3000 points\n",name.c_str(),b); }
    for (const float r:{.3f,1.f,4.f}) { f.edge=r; f.Nest(); for (int i=0;i<1000;++i) { const glm::vec2 p(u(-14,14),u(-14,14)),q=p+glm::vec2(u(-.01f,.01f),u(-.01f,.01f)); const float s=std::abs(f.Walls(p)-f.Walls(q))/std::max(glm::distance(p,q),1e-5f); most=std::max(most,s); if (s>1.02f) ++steep; } }
  }
  std::printf("%zu outlines, %zu points: %zu on the wrong side in %zu outlines, steeper than 1: %zu, steepest %.3f\n",all.size(),points,bad,badShapes,steep,most);
  { TerrainField::Form f; f.outline=all[0].second; f.edge=1; f.Nest(); float e=0; for (float d:{0.f,1.f,3.f}) for (int i=1;i<9;++i) { const float a=glm::radians(180+i*10.f); const glm::vec2 c(1-d,1-d); /* arc of radius 1, moved out by d along both walls */ e=std::max(e,std::abs(f.Walls(c+glm::vec2(std::cos(a),std::sin(a)))-d)); } std::printf("square, radius 1: arc is off by %.5f m at offsets 0, 1 and 3 m; radius in use %.3f\n",e,f.bend); }
  for (int n:{6,24,96}) { TerrainField::Form f; for (int i=0;i<n;++i) f.outline.push_back({8*std::cos(6.2831853f*i/n),8*std::sin(6.2831853f*i/n)}); f.edge=.5f; f.Nest(); float sum=0; const auto t=std::chrono::steady_clock::now(); for (int i=0;i<200000;++i) sum+=f.Walls({(i%997)*.02f-10,(i%499)*.04f-10}); const double a=std::chrono::duration<double,std::nano>(std::chrono::steady_clock::now()-t).count()/200000; const auto s=std::chrono::steady_clock::now(); for (int i=0;i<200000;++i) sum+=SdPolygon(f.outline,{(i%997)*.02f-10,(i%499)*.04f-10}); const double b=std::chrono::duration<double,std::nano>(std::chrono::steady_clock::now()-s).count()/200000; std::printf("%d sides: %.0f ns, today's distance %.0f ns (%.1f)\n",n,a,b,sum*0); }
}
