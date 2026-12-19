#include <doctest/doctest.h>

#include <engine/scene/Scene.h>
#include <live/History.h>

using namespace cave;

TEST_CASE("Scene round-trips through JSON")
{
  Scene a = MakeDefaultScene();
  a.lights[0].type = LightType::Spot;
  a.render.sun.azimuthDeg = 123.0f;
  const json j = a;
  CHECK(j["lights"][0]["type"] == "Spot");
  Scene b;
  j.get_to(b);
  CHECK(json(b) == j);
}

TEST_CASE("Missing fields keep defaults, unknown fields are ignored")
{
  json j = json::parse(R"({ "render": { "ambient": 0.7, "notAField": 1 } })");
  Scene s;
  j.get_to(s);
  CHECK(s.render.ambient == doctest::Approx(0.7f));
  CHECK(s.render.exposure == doctest::Approx(RenderSettings{}.exposure));
  CHECK(s.objects.empty());
}

TEST_CASE("Snapshot history undo/redo")
{
  SnapshotHistory h;
  h.Reset(json{{"v", 1}});
  CHECK_FALSE(h.Commit(json{{"v", 1}}));
  CHECK(h.Commit(json{{"v", 2}}));
  CHECK(h.Commit(json{{"v", 3}}));
  CHECK(h.Undo()["v"] == 2);
  CHECK(h.Undo()["v"] == 1);
  CHECK_FALSE(h.CanUndo());
  CHECK(h.Redo()["v"] == 2);
  CHECK(h.Commit(json{{"v", 9}}));  // drops the redo branch
  CHECK_FALSE(h.CanRedo());
}
