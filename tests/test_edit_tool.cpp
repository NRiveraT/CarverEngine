#include <doctest/doctest.h>

#include <live/EditTool.h>

#include <set>

using namespace cave;

TEST_CASE("edit tools: every tool stands at its own place, and the keys 1 to 0 choose ten different ones")
{
  std::set<char> keys;
  for (size_t i = 0; i < kTools.size(); ++i) {
    CHECK(kTools[i].tool == EditTool(i));
    if (kTools[i].key) CHECK(keys.insert(kTools[i].key).second);
  }
  CHECK(keys.size() == 10);
  for (char key : std::string_view("1234567890")) {
    REQUIRE(ToolForKey(key));
    CHECK(ToolForKey(key)->key == key);
  }
  CHECK_FALSE(ToolForKey('x'));
  CHECK_FALSE(ToolForKey(0));
}

TEST_CASE("edit tools: what a tool places first belongs to that tool")
{
  for (const ToolInfo& info : kTools)
    if (!info.firstItem.empty()) CHECK(ToolForItem(info.firstItem) == info.tool);
  // Everything that can be placed is said once, and found by its id. An id that ends in a dot is a whole kind.
  std::set<std::string_view> ids;
  for (const ItemInfo& item : kItems) {
    INFO(item.id);
    CHECK(ids.insert(item.id).second);
    CHECK(Places(item.tool));
    CHECK(FindItem(item.id.back() == '.' ? std::string(item.id) + "7" : std::string(item.id)) == &item);
    CHECK_FALSE(std::string_view(item.label).empty());
    CHECK_FALSE(std::string_view(item.tip).empty());
    const PlaceItem entry{std::string(item.id), item.label, &item};
    CHECK(entry.tip == item.tip);
    CHECK(entry.pictogram == item.pictogram);
  }
  CHECK(ToolForItem("cave.mountain.0") == EditTool::Land);
  CHECK(ToolForItem("scene.actor.Door") == EditTool::Object);
  CHECK(ToolForItem("scene.model.Crate") == EditTool::Object);
  CHECK(ToolForItem("cave.passagewall") == EditTool::Tunnel);
  CHECK(ToolForItem("cave.shape.path") == EditTool::Tunnel);
  CHECK(ToolForItem("cave.shape.boulder") == EditTool::Block);
  CHECK(ToolForItem("nothing") == EditTool::Select);
}

TEST_CASE("edit tools: one tool for whatever the editor is doing, placing before all others")
{
  CHECK(ToolOf({}) == EditTool::Select);
  CHECK(ToolOf({.placing = "scene.box", .sculpt = true}) == EditTool::Block);
  CHECK(ToolOf({.sculpt = true}) == EditTool::Sculpt);
  CHECK(ToolOf({.paint = true}) == EditTool::Paint);
  CHECK(ToolOf({.scatter = true}) == EditTool::Scatter);
  CHECK(ToolOf({.bevel = true}) == EditTool::Bevel);
  CHECK(ToolOf({.measure = true, .bevel = true}) == EditTool::Measure);
}

TEST_CASE("edit tools: every hint has parts the hint line can draw, and says how to leave the tool")
{
  const auto check = [](std::string_view hint, bool leaves) {
    INFO(hint);
    CHECK_FALSE(hint.empty());
    if (leaves) CHECK(hint.find("Esc: ") != std::string_view::npos);
    while (!hint.empty()) {
      const size_t end = hint.find('|');
      const std::string_view part = hint.substr(0, end);
      const size_t colon = part.find(": ");
      REQUIRE(colon != std::string_view::npos);
      CHECK(colon > 0);
      CHECK(colon + 2 < part.size());
      hint = end == std::string_view::npos ? std::string_view() : hint.substr(end + 1);
    }
  };
  for (const ToolInfo& info : kTools) {
    check(info.hint, info.tool != EditTool::Select);
    for (int bits = 0; bits < 32; ++bits) {
      HintState state{info.tool, info.firstItem, (bits & 1) != 0, (bits & 2) != 0, (bits & 4) != 0, (bits & 8) != 0, (bits & 16) != 0};
      check(HintFor(state), false);
    }
  }
  for (const ItemInfo& item : kItems)
    for (const bool second : {false, true}) check(HintFor({.tool = item.tool, .placing = item.id, .second = second}), true);
}
