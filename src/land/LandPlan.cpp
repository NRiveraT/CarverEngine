#include "LandPlan.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <stdexcept>

namespace cave::land {

const std::vector<LandPlan::Value>& LandPlan::Values()
{
  static const std::vector<Value> values{
      {"size", &LandPlan::size, nullptr, 32, 1024, "width of the land in metres"},
      {"points", nullptr, &LandPlan::points, 256, 2048, "stored heights along one side: 256, 512, 1024 or 2048"},
      {"seed", nullptr, &LandPlan::seed, 0, 1000000, "another number gives other gullies"},
      {"feature", &LandPlan::feature, nullptr, 0, 8192, "width that holds one whole range. Larger: fewer, broader valleys. 0: the size"},
      {"edge", &LandPlan::edge, nullptr, 1, 256, "width of the flat border in metres"},
      {"rain", &LandPlan::rain, nullptr, 0, 3, "how deep streams cut"},
      {"crumble", &LandPlan::crumble, nullptr, 0, 3, "how much steep rock breaks off"},
      {"settle", &LandPlan::settle, nullptr, 0, 3, "how much stays on slopes and valley floors"},
      {"patchy", &LandPlan::patchy, nullptr, 0, 3, "how much the hardness changes from place to place"},
      {"layers", &LandPlan::layers, nullptr, 0, 2, "how strongly hard layers stand out"},
      {"layerheight", &LandPlan::layerheight, nullptr, 1, 100, "average thickness of a layer in metres"},
      {"tilt", &LandPlan::tilt, nullptr, 0, 1, "how much the layers lean"},
      {"round", &LandPlan::round, nullptr, 0, 1, "0: sharp young mountains, 1: old round hills"},
  };
  return values;
}

namespace {

const char* const kinds[]{"crest", "river", "road", "flat"};

[[noreturn]] void Fail(int line, const std::string& what)
{
  throw std::invalid_argument("Line " + std::to_string(line) + ": " + what);
}

std::string Text(float v)
{
  char buffer[32];
  for (int digits = 1; digits <= 9; ++digits) {
    std::snprintf(buffer, sizeof buffer, "%.*g", digits, v);
    if (std::strtof(buffer, nullptr) == v) break;
  }
  if (std::string(buffer).find('e') != std::string::npos) std::snprintf(buffer, sizeof buffer, "%.4f", v);
  return buffer;
}

struct Words {
  std::string word;
  std::vector<float> numbers;
};

Words Split(std::string line, int number)
{
  if (const auto hash = line.find('#'); hash != line.npos) line.resize(hash);
  std::istringstream in(line);
  Words w;
  in >> w.word;
  for (std::string token; in >> token;) {
    char* end = nullptr;
    const float v = std::strtof(token.c_str(), &end);
    if (*end || !std::isfinite(v)) Fail(number, "\"" + token + "\" is not a number.");
    w.numbers.push_back(v);
  }
  return w;
}

std::string LineText(const Line& l)
{
  std::string s = kinds[l.kind];
  if (l.kind == Line::Road) s += " " + Text(l.width);
  for (size_t i = 0; i < l.points.size(); ++i) {
    const Point& p = l.points[i];
    s += (i || l.kind == Line::Road ? "  " : " ") + Text(p.x) + " " + Text(p.y) + " " + Text(p.z);
  }
  if (l.kind == Line::Flat) s += " " + Text(l.width);
  return s;
}

std::string ValueText(const LandPlan& plan, const LandPlan::Value& v)
{
  return std::string(v.name) + " " + (v.whole ? std::to_string(plan.*v.whole) : Text(plan.*v.number));
}

// Reads one line into the plan. False when it holds no word.
bool Take(LandPlan& plan, const std::string& text, int number)
{
  const Words w = Split(text, number);
  if (w.word.empty()) return false;
  const auto& n = w.numbers;
  for (int k = 0; k < 4; ++k) {
    if (w.word != kinds[k]) continue;
    Line l;
    l.kind = Line::Kind(k);
    size_t at = 0;
    if (l.kind == Line::Flat) {
      if (n.size() != 4) Fail(number, "A flat needs four numbers: right, down, height, radius.");
      l.width = n[3];
    } else if (l.kind == Line::Road) {
      if (n.empty()) Fail(number, "A road starts with its width.");
      l.width = n[at++];
    }
    const size_t count = (n.size() - at) / 3;
    if (l.kind != Line::Flat && ((n.size() - at) % 3 || count < 2))
      Fail(number, "A " + w.word + " needs at least two points of three numbers each: right, down, height.");
    if ((l.kind == Line::Flat || l.kind == Line::Road) && !(l.width > 0 && l.width <= 256)) Fail(number, "The width must lie between 0 and 256 metres.");
    for (size_t i = 0; i < count; ++i) l.points.push_back({n[at + i * 3], n[at + i * 3 + 1], n[at + i * 3 + 2]});
    for (const Point& p : l.points)
      if (std::abs(p.x) > 4096 || std::abs(p.y) > 4096 || p.z < 0 || p.z > 512) Fail(number, "A height must lie between 0 and 512 metres, and a place within 4096.");
    plan.lines.push_back(std::move(l));
    return true;
  }
  for (const auto& v : LandPlan::Values()) {
    if (w.word != v.name) continue;
    if (n.size() != 1) Fail(number, std::string("\"") + v.name + "\" needs one number.");
    if (n[0] < v.low || n[0] > v.high) Fail(number, std::string("\"") + v.name + "\" must lie between " + Text(v.low) + " and " + Text(v.high) + ".");
    if (v.whole) plan.*v.whole = int(n[0]);
    else plan.*v.number = n[0];
    return true;
  }
  Fail(number, "Carver does not know the word \"" + w.word + "\".");
}

}  // namespace

LandPlan LandPlan::Read(const std::string& text)
{
  LandPlan plan;
  std::istringstream in(text);
  int number = 0;
  for (std::string line; std::getline(in, line);) Take(plan, line, ++number);
  if (plan.points != 256 && plan.points != 512 && plan.points != 1024 && plan.points != 2048)
    throw std::invalid_argument("\"points\" must be 256, 512, 1024 or 2048.");
  if (std::none_of(plan.lines.begin(), plan.lines.end(), [](const Line& l) { return l.kind == Line::Crest; }))
    throw std::invalid_argument("A land needs at least one crest.");
  for (const Line& l : plan.lines)
    for (const Point& p : l.points)
      if (p.x < 0 || p.y < 0 || p.x > plan.size || p.y > plan.size)
        throw std::invalid_argument(std::string("A point of a ") + kinds[l.kind] + " lies outside the land: " + Text(p.x) + " " + Text(p.y) + ".");
  return plan;
}

std::string LandPlan::Write(const std::string& old) const
{
  std::vector<std::string> out;
  std::vector<bool> written(Values().size(), false);
  size_t next = 0;       // lines are matched in order, so a comment stays beside its line
  size_t last = 0;       // new lines go behind the last known one
  std::istringstream in(old);
  int number = 0;
  for (std::string line; std::getline(in, line);) {
    ++number;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    LandPlan one;
    bool known = false;
    try { known = Take(one, line, number); } catch (const std::invalid_argument&) { continue; }
    if (!known) { out.push_back(line); continue; }
    const auto hash = line.find('#');
    const std::string comment = hash == line.npos ? "" : "  " + line.substr(hash);
    if (!one.lines.empty()) {
      if (next >= lines.size()) continue;
      out.push_back(one.lines[0] == lines[next] ? line : LineText(lines[next]) + comment);
      ++next;
      last = out.size();
      continue;
    }
    const std::string word = Split(line, number).word;
    for (size_t i = 0; i < Values().size(); ++i) {
      const Value& v = Values()[i];
      if (word != v.name || written[i]) continue;
      written[i] = true;
      const bool same = v.whole ? one.*v.whole == this->*v.whole : one.*v.number == this->*v.number;
      out.push_back(same ? line : ValueText(*this, v) + comment);
      last = out.size();
    }
  }
  if (out.empty()) out.push_back("# x runs right, y runs down, then the height. All in metres.");
  if (old.empty()) last = out.size();
  std::vector<std::string> added;
  const LandPlan plain;
  for (size_t i = 0; i < Values().size(); ++i) {
    const Value& v = Values()[i];
    const bool usual = v.whole ? plain.*v.whole == this->*v.whole : plain.*v.number == this->*v.number;
    if (!written[i] && !(usual && i > 1)) added.push_back(ValueText(*this, v));
  }
  for (; next < lines.size(); ++next) added.push_back(LineText(lines[next]));
  out.insert(out.begin() + std::ptrdiff_t(last), added.begin(), added.end());
  std::string text;
  for (const auto& l : out) text += l + "\n";
  return text;
}

const std::vector<Preset>& Presets()
{
  static const std::vector<Preset> presets{
      {"Alpine massif", "512 m wide, 134 m high, with snow", R"(# Alpine massif. x runs right, y runs down, then the height. All in metres.
size 512
points 1024
seed 5
edge 16

# how the water and the rock behave
rain .6
crumble 1
settle 1
patchy 1.8
layers .7
layerheight 13
tilt .35

# the main crest from west to east, its highest point is 134 m
crest 100 190 52  130 180 70  165 168 96  200 184 104  236 176 134  276 188 112  318 176 120  356 194 86  398 186 62  440 200 28
# spurs that branch off to the valley in the south
crest 100 190 52  88 236 40  98 292 50  90 346 38  112 398 46  160 412 50  212 404 62  262 416 48  318 408 64  372 418 44  430 408 18
crest 236 176 134  228 214 98  242 252 66  236 286 34
crest 318 176 120  332 222 82  326 262 50
crest 200 184 104  180 226 72  164 268 41
# spurs to the north
crest 236 176 134  250 130 88  238 92 48
crest 165 168 96  150 122 60  132 88 30
crest 318 176 120  334 130 74  326 94 40
# spurs of the lower crest in the south
crest 212 404 62  222 440 34
crest 318 408 64  332 444 32

# the valley, from its mouth upward
river 500 330 1  430 338 3  370 326 6  310 342 9  250 330 12  190 344 15  136 330 20
# a road to a flat place in the valley
road 5 470 320 3.5  420 328 5  370 312 8  325 317 10.5  285 312 12.5
flat 285 312 12.5 13
# a mountain path from there to the summit
road 3  280 300 12.5  264 312 17.1  238 317 18.6  224 316 18.6  208 312 19  196 304 20  187 298 22  176 292 28.5  166 285 35  152 272 40.9  140 264 47.8
road 3  140 264 47.8  152 248 57.1  164 240 64.8  188 204 83.8  180 200 88  196 192 95.6  220 208 110  228 196 115  220 184 122  240 176 133
)"},
      {"Soft hills", "512 m wide, 78 m high, old and round", R"(# Soft hills: old, round and green. x runs right, y runs down, then the height. All in metres.
size 512
points 1024
seed 21
edge 18

round 1
rain .45
crumble .3
settle .5
patchy .6
layers 0

# the northern hills and their spurs
crest 74 164 26  124 132 40  176 150 58  222 122 46  282 136 72  338 116 52  392 142 44  440 128 24
crest 176 150 58  164 200 40  180 236 24
crest 282 136 72  300 184 46  288 224 24
crest 392 142 44  400 192 28
crest 222 122 46  214 76 24
crest 338 116 52  350 70 26
# the southern hills and their spurs
crest 92 336 24  142 362 46  196 342 54  250 370 66  312 350 48  362 378 56  424 362 28
crest 250 370 66  240 414 38  252 448 20
crest 362 378 56  380 424 30
crest 142 362 46  126 408 26
crest 196 342 54  208 310 30

river 500 262 1  440 254 2  380 276 3  310 262 5  240 284 7  170 270 9  104 262 12
flat 330 256 6 10
)"},
      {"Small mountain", "160 m wide, 41 m high, for one level", R"(# One small mountain. x runs right, y runs down, then the height. All in metres.
size 160
points 512
seed 5
edge 6

rain .6
crumble 1
settle 1
patchy 1.8
layers .7
layerheight 5
tilt .35

# the main crest, its highest point is 41 m
crest 30 66 14  48 60 25  70 58 41  92 62 33  112 58 37  130 66 18
crest 70 58 41  66 78 24  72 98 9
crest 112 58 37  116 80 20  112 96 8
crest 70 58 41  76 38 22  72 26 9

river 156 116 .6  128 112 1.5  92 116 2.6  50 114 4
flat 92 122 .5 5
# a footpath from the valley to the summit
road 1.8  92 122 .5  84 114 1.2  68 102 7.86  58 94 6.28  56 78 12.8  48 66 18.9  46 68 20.1  40 66 21.7
road 1.8  40 66 21.7  50 60 26.8  52 62 27.1  60 60 30.9  68 64 34.9  66 58 38  64 56 37.8  70 58 40.2  76 56 42.9
)"},
  };
  return presets;
}

}  // namespace cave::land
