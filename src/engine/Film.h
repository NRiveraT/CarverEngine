#pragma once
// Many moments of one automated run in one picture (--film out.png). A still cannot show that something moves, is
// dragged or answers a key. A strip can, and every run of the same script gives the same strip (--step).

#include <SDL3/SDL_surface.h>

#include <glm/glm.hpp>

#include <memory>
#include <string>
#include <vector>

namespace cave {

struct Film {
  std::string path;           // the strip, .png. Empty: no film
  std::string raw;            // a folder that also gets every moment in full size
  std::vector<int> at;        // these frames, or
  int from = 5, every = 5;    // every so many frames
  int tile = 480;             // width of one moment, pixels
  int columns = 4;
  glm::ivec4 crop{0};         // part of the picture to show (x, y, width, height). Zero: all of it

  bool On() const { return !path.empty(); }
  bool Wants(int frame) const;
  void Moment(int frame, double seconds);  // what the next picture shows
  void Add(SDL_Surface* picture);
  bool Save() const;

private:
  struct Shot {
    std::shared_ptr<SDL_Surface> picture;
    std::string label;
  };
  std::vector<Shot> shots_;
  std::string label_;
  int frame_ = 0;
};

}  // namespace cave
