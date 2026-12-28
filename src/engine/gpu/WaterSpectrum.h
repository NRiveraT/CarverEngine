#pragma once
#include <glm/glm.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace cave {
// What a wave field is made from.
struct WaveShape {
  float height=.5f;    // significant wave height, metres
  float length=0;      // metres between the main crests, 0 lets the wind decide
  float reach=40000;   // metres the wind has blown over
  float windDeg=0;
  bool operator==(const WaveShape&) const=default;
};

// Starting amplitudes for the wave field (Tessendorf 2001, "Simulating Ocean
// Water"), split into three bands so that swell and ripples both get enough
// texels. shaders/water_waves.hlsl moves them on in time and transforms them.
struct WaterSpectrum {
  static constexpr int side=256, bands=3, mips=8;
  static constexpr std::array<float,bands> patch{211.f,43.f,8.7f}; // metres, no common period
  static constexpr float gravity=9.81f, tau=6.28318530718f;
  std::vector<glm::vec4> start; // per band and wave: h(k) and the conjugate of h(-k)
  // Mean square slope that each mip level no longer holds. Shading turns it
  // into roughness, so distant water keeps its brightness.
  std::array<std::array<float,mips>,bands> lost{};
  float slope=0;  // mean square slope of all bands

  // Bands meet where the shorter one has six waves across its patch.
  static float From(int band) {return band ? 6*tau/patch[size_t(band)] : 0;}
  static float To(int band) {return band+1<bands ? 6*tau/patch[size_t(band)+1] : 1e9f;}

  // JONSWAP energy per angular frequency (Hasselmann et al. 1973), up to a factor.
  // Short waves hold more than it says (Donelan et al. 1985). Without them the
  // water looks like oil close by.
  static float Jonswap(float omega,float peak,float gamma=3.3f) {
    const float width=omega<=peak ? .07f : .09f;
    const float r=std::exp(-(omega-peak)*(omega-peak)/(2*width*width*peak*peak));
    return std::pow(omega,-5.f)*std::exp(-1.25f*std::pow(peak/omega,4.f))*std::pow(gamma,r)*std::max(omega/(2.5f*peak),1.f);
  }
  // Share of the energy per radian at an angle from the main direction
  // (Longuet-Higgins et al. 1963), normalised over the circle.
  static float Spread(float angle,float s) {
    const float norm=std::exp(std::lgamma(s+1)-std::lgamma(s+.5f))/(2*std::sqrt(tau/2));
    return norm*std::pow(std::abs(std::cos(.5f*angle)),2*s);
  }
  // Ripples shorter than a few centimetres belong to the shader.
  static float Fade(float k) {return std::exp(-k*k*.0004f);}
  // Angular frequency of the main waves. Wind raises waves of a given height
  // over a given distance to one length, so height is enough to ask for.
  static float Peak(const WaveShape& s) {
    float peak=0;
    if (s.length>0) peak=std::sqrt(gravity*tau/s.length);
    else {
      const float wind=std::max(s.height,.004f)/(4*std::sqrt(1.6e-7f*s.reach/gravity));
      peak=22*std::cbrt(gravity*gravity/(wind*s.reach));
    }
    return std::clamp(peak,.35f,std::sqrt(gravity*tau/.45f));
  }
  // What a wave keeps when 2^mip texels are averaged along one axis.
  static float Kept(float k,int band,int mip) {
    if (!mip) return 1;
    const float v=.5f*std::abs(k)*patch[size_t(band)]/side*float(1<<mip);
    return v>=tau/2 ? 0.f : v>1e-4f ? std::sin(v)/v : 1.f;
  }
  // Height variance of each band.
  static std::array<double,bands> Variance(const WaveShape& s) {
    std::array<double,bands> out{};
    const float peak=Peak(s);
    double total=0;
    for (int i=0;i<1200;++i) {
      const float omega=peak*(.4f+.012f*i),k=omega*omega/gravity,power=Jonswap(omega,peak)*Fade(k);
      int band=0;
      while (band+1<bands && k>To(band)) ++band;
      out[size_t(band)]+=power;
      total+=power;
    }
    const double scale=total>0 ? double(s.height)*s.height/(16*total) : 0;
    for (auto& v:out) v*=scale;
    return out;
  }

  // How much of each band's height a body of water has when all share the waves of `field`.
  static glm::vec3 Gains(const std::array<double,bands>& own,const std::array<double,bands>& field) {
    glm::vec3 gain(0);
    for (int k=0;k<bands;++k) if (field[size_t(k)]>1e-12) gain[k]=float(std::min(std::sqrt(own[size_t(k)]/field[size_t(k)]),4.));
    return gain;
  }

  static WaterSpectrum Make(const WaveShape& shape) {
    WaterSpectrum out;
    out.start.resize(size_t(bands)*side*side);
    const float peak=Peak(shape), windward=glm::radians(shape.windDeg);
    // Wind gusts from all sides over a pond.
    const float focus=std::clamp((std::log10(shape.reach)-1)/2.5f,.12f,1.f);

    uint64_t state=0x9E3779B97F4A7C15ull;
    const auto uniform=[&] { // splitmix64, the same on every compiler
      uint64_t z=state+=0x9E3779B97F4A7C15ull;
      z=(z^(z>>30))*0xBF58476D1CE4E5B9ull;
      z=(z^(z>>27))*0x94D049BB133111EBull;
      return float(((z^(z>>31))>>40)+1)/16777217.f;
    };
    std::vector<glm::vec2> h(size_t(bands)*side*side);
    std::vector<float> powers(h.size());
    double total=0;
    for (int band=0;band<bands;++band) {
      const float step=tau/patch[size_t(band)];
      for (int y=0;y<side;++y) for (int x=0;x<side;++x) {
        const float radius=std::sqrt(-2*std::log(uniform())), angle=tau*uniform();
        const size_t at=(size_t(band)*side+y)*side+x;
        h[at]=glm::vec2(0);
        const glm::vec2 k=step*glm::vec2(x-side/2,y-side/2);
        const float length=glm::length(k);
        // The first row and column have no opposite wave to pair with.
        if (!x || !y || length<=std::max(From(band),1e-5f) || length>To(band)) continue;
        const float omega=std::sqrt(gravity*length), towards=std::atan2(k.x,k.y);
        const float ratio=omega/peak;
        const float s=focus*(ratio>1 ? std::max(9.77f*std::pow(ratio,-2.5f),.6f) : 6.97f*std::pow(ratio,5.f)+.6f);
        const float density=Jonswap(omega,peak)*Spread(towards-windward,s)*Fade(length);
        // From energy per frequency and angle to variance per wave vector.
        const float power=std::max(density*.5f*std::sqrt(gravity/length)/length*step*step,0.f);
        // h(k) and the conjugate of h(-k) add up, and a real wave has half its
        // amplitude in each of k and -k.
        h[at]=radius*std::sqrt(.25f*power)*glm::vec2(std::cos(angle),std::sin(angle));
        powers[at]=power;
        total+=power;
      }
    }
    double square=total>0 ? double(shape.height)*shape.height/(16*total) : 0; // gives the height asked for
    double slopes=0;
    for (int band=0;band<bands;++band) for (int y=0;y<side;++y) for (int x=0;x<side;++x) {
      const glm::vec2 k=tau/patch[size_t(band)]*glm::vec2(x-side/2,y-side/2);
      slopes+=square*powers[(size_t(band)*side+y)*side+x]*glm::dot(k,k);
    }
    // Real water breaks long before its slopes get this steep.
    constexpr double steepest=.075;
    if (slopes>steepest) square*=steepest/slopes;
    const float gain=float(std::sqrt(square));
    for (int band=0;band<bands;++band) {
      const float step=tau/patch[size_t(band)];
      std::array<double,mips> kept{};
      double variance=0;
      for (int y=0;y<side;++y) for (int x=0;x<side;++x) {
        const glm::vec2 k=step*glm::vec2(x-side/2,y-side/2);
        const double steep=square*powers[(size_t(band)*side+y)*side+x]*glm::dot(k,k);
        variance+=steep;
        for (int mip=0;mip<mips;++mip) {
          const double c=Kept(k.x,band,mip)*Kept(k.y,band,mip);
          kept[size_t(mip)]+=steep*c*c;
        }
      }
      for (int mip=0;mip<mips;++mip) out.lost[size_t(band)][size_t(mip)]=float(std::max(variance-kept[size_t(mip)],0.));
      out.slope+=float(variance);
      const auto* waves=h.data()+size_t(band)*side*side;
      for (int y=0;y<side;++y) for (int x=0;x<side;++x) {
        const auto a=gain*waves[size_t(y)*side+x], b=gain*waves[size_t((side-y)%side)*side+(side-x)%side];
        out.start[(size_t(band)*side+y)*side+x]={a,b.x,-b.y};
      }
    }
    return out;
  }
};
}
