#include <doctest/doctest.h>
#include <game/ModelDependencies.h>

using namespace cave;

TEST_CASE("35E player mesh resolves in a fresh level without opening an editor")
{
  if (!std::filesystem::exists("assets/catalog/571145597863075298.asset")) return;
  ActorAsset player;
  REQUIRE(LoadActor("assets/player.actor.json",player));
  std::vector<ActorAsset> actors;
  Scene scene;
  auto error=ModelDependencies::Resolve(scene,player,actors);
  INFO(error);
  REQUIRE(error.empty());
  REQUIRE(IsSkinned(scene,"Mannequin"));
  REQUIRE(scene.models.size()==2);
  REQUIRE(FindModel(scene,"sphere"));
  auto& m=scene.models[scene.models.front().name=="Mannequin" ? 0 : 1];
  REQUIRE(m.assetId=="571145597863075298");
  REQUIRE_FALSE(m.slots.empty());
  m.slots.front().material="LevelOverride";
  m.name="Renamed";
  REQUIRE(ModelDependencies::Resolve(scene,player,actors).empty());
  CHECK(scene.models.size()==2);
  CHECK(m.slots.front().material=="LevelOverride");
  for (auto& c:player.components) if (auto* part=std::get_if<MeshPart>(&c);part && part->modelId==m.assetId)
    CHECK(part->model=="Renamed");
  Scene next;
  REQUIRE(ModelDependencies::Resolve(next,player,actors).empty());
  CHECK(IsSkinned(next,"Mannequin"));
}
