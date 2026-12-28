#include <doctest/doctest.h>

#include <engine/ViewOptions.h>

using namespace cave;

TEST_CASE("editor screen: settings from before it keep every panel that was always open")
{
  json old = ViewportSettings{};
  for (const char* added : {"placeOpen", "checksOpen", "caveStatsOpen", "oldPanels"}) old.erase(added);
  old["layoutVersion"] = kPanelLayout - 1;
  const auto view = old.get<ViewportSettings>();
  CHECK(view.placeOpen);
  CHECK(view.checksOpen);
  CHECK(view.caveStatsOpen);
  CHECK_FALSE(view.oldPanels);
  CHECK(view.layoutVersion < kPanelLayout);
}

TEST_CASE("editor screen: which panels are open is kept")
{
  ViewportSettings view;
  view.placeOpen = view.checksOpen = false;
  view.contentOpen = view.oldPanels = true;
  view.layoutVersion = kPanelLayout;
  CHECK(json(json::parse(json(view).dump()).get<ViewportSettings>()) == json(view));
}

TEST_CASE("editor screen: another arrangement brings its panels and helpers, not how you work")
{
  ViewportSettings now, other;
  now.placeOpen = false;
  now.snapMove = 0.25f;
  now.show.grid = false;
  other.placeOpen = other.logOpen = true;
  other.snapMove = 1.0f;
  other.show.grid = true;
  now.TakePanels(other);
  CHECK(now.placeOpen);
  CHECK(now.logOpen);
  CHECK(now.snapMove == 0.25f);
  CHECK(now.show.grid);
}
