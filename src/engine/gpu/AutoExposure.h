#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace cave {
// Turns a brightness histogram into a gain. Bin zero is black. The others
// cover 24 stops of scene luminance (shaders/exposure.hlsl).
struct AutoExposure {
  static constexpr float lowest=-12,binsPerStop=254.f/24;
  static constexpr float middleGrey=.18f;
  using Bins=std::array<uint32_t,256>;

  float stops=0;     // the current gain, log2
  bool ready=false;  // false until the first image has been measured

  // The gain that shows the middle brightness as middle grey. Skips the darkest
  // half and the brightest twentieth, so glints and shadows do not steer it.
  static bool Measure(const Bins& bins,float& gain) {
    double total=0;
    for (size_t i=1;i<bins.size();++i) total+=bins[i];
    if (total<=0) return false;
    const double lo=total*.5,hi=total*.95;
    double seen=0,sum=0,count=0;
    for (size_t i=1;i<bins.size();++i) {
      const double from=std::max(seen,lo);
      seen+=bins[i];
      // Bins are cut at the limits. Whole bins would make the image step.
      const double part=std::min(seen,hi)-from;
      if (part>0) {
        sum+=part*(double(i)-.5);
        count+=part;
      }
    }
    if (count<=0) return false;
    gain=std::log2(middleGrey)-float(sum/count/binsPerStop+lowest);
    return true;
  }
  // How far a camera that is already set for the light of the day ("set", in stops) opens for this
  // picture, whose middle brightness would need "middle". A picture up to two stops below middle grey is
  // an ordinary one of dark things in shade and stays as it is.
  static float Open(float middle,float set) {return std::max(0.f,middle-set-2.f);}
  // Eyes adjust to brightness quickly and to darkness slowly.
  void Adapt(float target,float limit,float seconds) {
    limit=std::clamp(limit,0.f,10.f);
    target=std::clamp(target,-limit,limit);
    if (!ready) stops=target;
    else stops+=(target-stops)*(1-std::exp(-std::clamp(seconds,0.f,.25f)*(target<stops ? 3.f : 1.f)));
    ready=true;
  }
  float Gain() const {return ready ? std::exp2(stops) : 1.f;}
};
}
