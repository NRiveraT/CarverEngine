#pragma once
#include <engine/gpu/Reflections.h>
#include <algorithm>
#include <cmath>

namespace cave::carver::probe {
using Field=ReflectionField;
using Color=glm::vec3;
constexpr int levels=6;
constexpr int sampleCount=128;
static_assert(Field::side==32 && Field::faceSize==1365);

// Carver stores the two cyclic axes after the face axis, on both signs.
// Crossing U therefore maps (u,v) to (v,old axis), and V to (old axis,u).
inline Color SampleLevel(const glm::vec4* cube,glm::vec3 d,int level)
{
  const auto a=glm::abs(d);
  int axis=a.x>=a.y && a.x>=a.z ? 0 : (a.y>=a.z ? 1 : 2);
  int face=2*axis+(d[axis]<0);
  int size=Field::side>>level;
  int base=(1024-size*size)*4/3;
  auto read=[&](int f,int x,int y) {
    return Color(cube[f*Field::faceSize+base+y*size+x]);
  };
  auto tap=[&](int x,int y) {
    const bool u=x<0 || x>=size, v=y<0 || y>=size;
    int edge=(face&1)?0:size-1;
    int i=std::clamp(x,0,size-1),j=std::clamp(y,0,size-1);
    int fx=2*((axis+1)%3)+(x<0), fy=2*((axis+2)%3)+(y<0);
    if(u && v) return (read(face,i,j)+read(fx,j,edge)+read(fy,edge,i))/3.f;
    if(u) return read(fx,j,edge);
    if(v) return read(fy,edge,i);
    return read(face,x,y);
  };
  float x=(.5f+.5f*d[(axis+1)%3]/a[axis])*size-.5f;
  float y=(.5f+.5f*d[(axis+2)%3]/a[axis])*size-.5f;
  int i=int(std::floor(x)),j=int(std::floor(y));
  return glm::mix(glm::mix(tap(i,j),tap(i+1,j),x-i),
                  glm::mix(tap(i,j+1),tap(i+1,j+1),x-i),y-j);
}

inline Color Sample(const glm::vec4* cube,glm::vec3 d,float mip)
{
  int lo=int(mip);
  auto c=SampleLevel(cube,d,lo);
  if(lo==levels-1 || mip==lo) return c;
  return glm::mix(c,SampleLevel(cube,d,lo+1),mip-lo);
}

// GameEngine prefilter.glsl with V=N. The reflected tangent-space ray,
// weight and solid-angle LOD depend only on roughness and sample number.
struct Ray { glm::vec3 direction; float mip; };
struct Kernel {
  std::array<Ray,sampleCount> rays{};
  int count=0;
  float weight=0;
};
inline Kernel GGXKernel(int level)
{
  constexpr float pi=3.14159265359f;
  constexpr float texelArea=4*pi/(6*Field::side*Field::side);
  float rough=float(level)/(levels-1), alpha=rough*rough, a2=alpha*alpha;
  Kernel kernel;
  for(unsigned i=0;i<sampleCount;++i) {
    float v=0;
    float bit=.5f;
    for(unsigned b=i;b;b>>=1,bit*=.5f) if(b&1) v+=bit;
    float phi=2*pi*i/sampleCount;
    float h2=std::min(1.f,(1-v)/(1+(a2-1)*v));
    float z=2*h2-1;
    if(z<=0) continue;
    float radius=std::sqrt(std::max(0.f,1-z*z));
    float den=h2*(a2-1)+1;
    float pdf=.25f*a2/std::max(pi*den*den,1e-7f)+1e-4f;
    float lod=-.5f*std::log2(sampleCount*pdf*texelArea);
    kernel.rays[kernel.count++]={{radius*std::cos(phi),radius*std::sin(phi),z},
                                  std::clamp(lod,0.f,float(levels-1))};
    kernel.weight+=z;
  }
  return kernel;
}

// Integrate the mirror mip before prefiltering. The Jacobian converts
// an equal-area grid on a cube face to solid angle on the sphere.
inline float MeanLuminance(const glm::vec4* cube)
{
  float mass=0,light=0;
  constexpr int side=Field::side;
  for(int y=0;y<side;++y) for(int x=0;x<side;++x) {
    const float u=(2.f*x+1)/side-1,v=(2.f*y+1)/side-1;
    const float r2=1+u*u+v*v;
    const float w=1.f/(r2*std::sqrt(r2));
    Color sum(0);
    for(unsigned f=0;f<6;++f) sum+=Color(cube[f*Field::faceSize+y*side+x]);
    mass+=6*w;
    light+=w*glm::dot(sum,Color(.2126f,.7152f,.0722f));
  }
  return light/mass;
}

// All faces must be captured before convolution. Keep source mips intact
// until the last sample, then overwrite only RGB below the mirror level.
template<class Cancel>
bool Prefilter(glm::vec4* cube,Cancel stopped)
{
  constexpr int baseSize=Field::side*Field::side;
  constexpr int tail=Field::faceSize-baseSize;
  std::array<Color,6*tail> filtered;
  static_assert(sizeof(filtered)<=32768);
  for(int level=1;level<levels;++level) {
    const auto kernel=GGXKernel(level);
    const int size=Field::side>>level;
    const int offset=(baseSize-size*size)*4/3-baseSize;
    for(int f=0;f<6;++f) for(int y=0;y<size;++y) {
      if(stopped()) return false;
      for(int x=0;x<size;++x) {
        glm::vec3 n(0);
        n[f/2]=f%2?-1.f:1.f;
        n[(f/2+1)%3]=(2.f*x+1)/size-1;
        n[(f/2+2)%3]=(2.f*y+1)/size-1;
        n=glm::normalize(n);
        auto up=std::abs(n.z)<.999f ? glm::vec3(0,0,1) : glm::vec3(1,0,0);
        auto t=glm::normalize(glm::cross(up,n));
        auto b=glm::cross(n,t);
        Color sum(0);
        for(int i=0;i<kernel.count;++i) {
          const auto& ray=kernel.rays[i];
          auto l=ray.direction;
          sum+=Sample(cube,t*l.x+b*l.y+n*l.z,ray.mip)*l.z;
        }
        filtered[f*tail+offset+y*size+x]=sum/kernel.weight;
      }
    }
  }
  for(int f=0;f<6;++f) for(int i=0;i<tail;++i) {
    auto& texel=cube[f*Field::faceSize+baseSize+i];
    texel=glm::vec4(filtered[f*tail+i],texel.w);
  }
  return true;
}
} // namespace cave::carver::probe
