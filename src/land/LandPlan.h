#pragma once
// The text file behind a mountain (levels/<name>.land.txt): lines and values, in metres. One word per line, then numbers:
//   crest  x y height  x y height ...      a ridge, the land is held at these heights
//   river  x y height  x y height ...      from the mouth upward
//   road   width  x y height ...           flat   x y height radius       ground that erosion must not touch
//   rain .6                                a value, see LandPlan::Values
// x runs right, y runs down, 0 0 is one corner of the land. # starts a comment, which survives when Carver writes the file.
#include <cstdint>
#include <string>
#include <vector>

namespace cave::land {

struct Point { float x=0, y=0, z=0; bool operator==(const Point&) const = default; };

struct Line {
  enum Kind { Crest, River, Road, Flat } kind=Crest;
  std::vector<Point> points;  // a flat has one
  float width=0;              // of a road, or the radius of a flat
  bool operator==(const Line&) const = default;
};

struct LandPlan {
  float size=512;       // width and depth of the land
  int points=1024;      // stored heights along one side
  int seed=1;
  float feature=0;      // width of land that holds one whole range of mountains. 0: as wide as the land. Larger: fewer and broader valleys
  float edge=16;        // width of the flat border
  float rain=.6f;       // how deep streams cut
  float crumble=1;      // how much steep rock breaks off and slides
  float settle=1;       // how much stays on slopes and valley floors
  float patchy=1.8f;    // how much the hardness changes from place to place
  float layers=.7f;     // how strongly hard layers stand out
  float layerheight=13; // average thickness of a layer
  float tilt=.35f;      // rise of the layers per metre
  float round=0;        // 0: sharp young mountains, 1: old round hills
  std::vector<Line> lines;
  bool operator==(const LandPlan&) const = default;

  struct Value { const char* name; float LandPlan::* number; int LandPlan::* whole; float low, high; const char* help; };
  static const std::vector<Value>& Values();

  float Feature() const { return feature>0 ? feature : size; }

  // Throws std::invalid_argument with the number of the line and what is wrong there.
  static LandPlan Read(const std::string& text);
  // Writes the plan into the old text: comments, order and unchanged lines stay as they are.
  std::string Write(const std::string& old={}) const;
};

// Ready-made plans to start from. An empty text when the name is unknown.
struct Preset { const char* name; const char* help; const char* text; };
const std::vector<Preset>& Presets();

}  // namespace cave::land
