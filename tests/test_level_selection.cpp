#include <doctest/doctest.h>
#include <live/LevelCommands.h>
#include <engine/GizmoInput.h>
#include <live/History.h>
#include <engine/scene/Content.h>
using namespace cave;

TEST_CASE("Outliner preserves the type and composition of protected Carver objects")
{
  using namespace carver;
  Scene scene;
  Layout layout;
  Shape land;
  land.id=11;
  land.name="Wash / connected sand bed";
  land.terrain.kind=TerrainKind::Landmass;
  land.layer.visible=false;
  land.terrain.depth=4.14f;
  Shape cut;
  cut.id=12;
  cut.name="Undercut";
  cut.layer.locked=true;
  cut.mode=ShapeMode::Carve;
  cut.primitives.resize(3);
  cut.primitives[0].kind=cut.primitives[2].kind=PrimitiveKind::Box;
  cut.primitives[1].kind=PrimitiveKind::Ellipsoid;
  auto fill=cut;
  fill.id=13;
  fill.layer={};
  fill.mode=ShapeMode::Fill;
  fill.primitives.resize(1);
  fill.primitives[0].kind=PrimitiveKind::Cone;
  layout.shapes={land,cut,fill};
  const auto saved=LevelSnapshot(scene,layout);
  const auto rows=LevelItems{scene,layout}.Rows();
  REQUIRE(rows.size()==3);
  CHECK(rows[0].type=="Landmass");
  CHECK(rows[0].parts.empty());
  CHECK(rows[0].rank==1);
  CHECK(rows[1].type=="Subtractive");
  CHECK(rows[1].parts=="Box x2, Ellipsoid");
  CHECK(rows[1].rank==2);
  CHECK(rows[2].type=="Additive");
  CHECK(rows[2].parts=="Cone");
  CHECK(rows[2].rank==3);
  CHECK_FALSE(layout.shapes[0].Editable());
  CHECK_FALSE(layout.shapes[1].Editable());
  CHECK(layout.shapes[2].Editable());
  CHECK(LevelSnapshot(scene,layout)==saved);

  Shape path;
  path.terrain.kind=TerrainKind::SurfacePath;
  path.layer.locked=true;
  CHECK(std::string(LevelItems::ShapeType(path))=="Surface path");
  path.terrain.kind=TerrainKind::None;
  path.pathPoints={{0,0,0},{0,0,2}};
  CHECK(LevelItems::ShapeParts(path)=="Path");
  cut.primitives[0].relax={1};
  CHECK(std::string(LevelItems::ShapeType(cut))=="Smooth");
  CHECK(LevelItems::ShapeParts(cut).empty());
}

TEST_CASE("Batch details resolve in pick order and never edit stale or mixed selections")
{
  std::vector<Light> lights(3);
  lights[0].id=1;lights[1].id=2;lights[2].id=3;
  lights[0].range=7;lights[2].range=19;
  LevelSelection picked;
  picked.Pick({LevelKind::Light,3});
  picked.Pick({LevelKind::Light,1},true);
  auto group=picked.Resolve(LevelKind::Light,lights);
  REQUIRE(group.size()==2);
  CHECK(group.back()==&lights[0]);
  for (auto* light:group) light->castShadows=false;
  CHECK_FALSE(lights[0].castShadows);
  CHECK(lights[1].castShadows);
  CHECK_FALSE(lights[2].castShadows);
  CHECK(lights[0].range==7);
  CHECK(lights[2].range==19);
  picked.Pick({LevelKind::Object,2},true);
  CHECK(picked.Resolve(LevelKind::Light,lights).empty());
  picked.Pick({LevelKind::Object,2},false,true);
  lights.pop_back();
  CHECK(picked.Resolve(LevelKind::Light,lights).empty());
}

TEST_CASE("35A mixed level selection uses typed IDs and centers bounds on real geometry")
{
  LevelSelection s;
  LevelKey shape{LevelKind::Shape,1},brush{LevelKind::Object,1};
  s.Pick(shape);s.Pick(brush,true);s.Pick(brush,true);
  CHECK(s.keys.size()==2);CHECK(s.Primary()==brush);
  s.Pick(brush,false,true);CHECK(s.Primary()==shape);
  Scene scene;carver::Layout layout;
  if (!std::filesystem::exists("levels/BobOmbBattlefield.scene.json")) return;
  REQUIRE(LoadScene("levels/BobOmbBattlefield.scene.json",scene));
  REQUIRE(carver::LoadLayout("levels/BobOmbBattlefield.carver.json",layout));
  LevelItems items{scene,layout};
  REQUIRE_FALSE(scene.objects.empty());
  REQUIRE_FALSE(layout.shapes.empty());
  auto path=std::max_element(layout.shapes.begin(),layout.shapes.end(),[](auto& a,auto& b){
    return a.pathPoints.size()<b.pathPoints.size();
  });
  auto k=items.CarverKey(path->id);
  s.Pick(k);s.Pick({LevelKind::Object,scene.objects.front().id},true);
  CHECK(s.keys.size()==2);
  auto bounds=items.Bounds(k,{});
  CHECK(bounds.Valid());
  CHECK(glm::length(bounds.max-bounds.min)>10.f);
}

TEST_CASE("35B Battlefield mixed edit is a single reversible snapshot")
{
  if (!std::filesystem::exists("levels/BobOmbBattlefield.scene.json")) return;
  Scene scene;carver::Layout layout;
  REQUIRE(LoadScene("levels/BobOmbBattlefield.scene.json",scene));
  REQUIRE(carver::LoadLayout("levels/BobOmbBattlefield.carver.json",layout));
  LevelSelection set;
  set.Pick({LevelKind::Shape,layout.shapes.front().id});
  set.Pick({LevelKind::Object,scene.objects.front().id},true);
  SnapshotHistory history;
  auto prior=LevelSnapshot(scene,layout);
  history.Reset(prior);
  LevelCommands edit{scene,layout};
  REQUIRE(edit.Duplicate(set));
  auto pos=scene.objects.front().transform.position;
  const glm::vec3 delta{3,1,-4};
  edit.TransformSet(set,{},delta);
  CHECK(scene.objects.back().transform.position==pos+delta);
  CHECK(layout.shapes.back().pos==layout.shapes.front().pos+delta);
  auto after=LevelSnapshot(scene,layout);
  REQUIRE(history.Commit(after));
  CHECK(history.Undo()==prior);
  CHECK_FALSE(history.CanUndo());
  CHECK(history.Redo()==after);
  edit.Erase(set);
  CHECK(scene.objects.size()==prior["scene"]["objects"].size());
  CHECK(layout.shapes.size()==prior["layout"]["shapes"].size());
}

TEST_CASE("35B dependent copies remap internal IDs and preserve external links")
{
  Scene s;carver::Layout l;
  carver::Chamber c;c.id=l.NewId();c.wallPaths.emplace_back().id=l.NewId();
  l.chambers.push_back(c);
  carver::Passage p;p.id=l.NewId();p.from=c.id;p.fromAttach={carver::AttachKind::Chamber,c.id};
  l.passages.push_back(p);
  ActorInstance a;a.id=s.NewId();s.actors.push_back(a);
  a.id=s.NewId();a.bindings={{1,s.actors.front().id},{2,a.id}};s.actors.push_back(a);
  LevelSelection set;
  set.Pick({LevelKind::Chamber,c.id});set.Pick({LevelKind::Passage,p.id},true);set.Pick({LevelKind::Actor,a.id},true);
  LevelCommands commands{s,l};
  REQUIRE(commands.Duplicate(set));
  CHECK(l.passages.back().from==l.chambers.back().id);
  CHECK(l.passages.back().fromAttach.id==l.chambers.back().id);
  CHECK(l.chambers.back().wallPaths.front().id!=c.wallPaths.front().id);
  CHECK(s.actors.back().bindings.front().instance==1);
  CHECK(s.actors.back().bindings.back().instance==s.actors.back().id);
  s.render.fogZones.resize(FogZone::limit);s.render.fogZones.front().id=s.NewId();
  set.Pick({LevelKind::Fog,s.render.fogZones.front().id},true);
  const auto before=LevelSnapshot(s,l);
  CHECK_FALSE(commands.Duplicate(set));
  CHECK(LevelSnapshot(s,l)==before);
}

TEST_CASE("35C Battlefield links keep world pose, brush order, and survive paired undo and reload")
{
  if (!std::filesystem::exists("levels/BobOmbBattlefield.scene.json")) return;
  Scene scene;carver::Layout layout;
  REQUIRE(LoadScene("levels/BobOmbBattlefield.scene.json",scene));
  REQUIRE(carver::LoadLayout("levels/BobOmbBattlefield.carver.json",layout));
  LevelHierarchy tree{scene};
  LevelCommands edit{scene,layout};
  const auto parent=LevelKey{LevelKind::Shape,layout.shapes.front().id};
  const auto child=LevelKey{LevelKind::Object,scene.objects.front().id};
  const auto pose=edit.Anchor(child).position;
  LevelSelection selected;
  selected.Pick(child);
  REQUIRE(tree.ParentTo(selected,parent));
  CHECK(edit.Anchor(child).position==pose);
  selected.Pick(parent);
  CHECK_FALSE(tree.ParentTo(selected,child));
  tree.Edit(parent).folder="Mountain";
  selected.Pick(child,true);
  tree.Group(selected,false);
  selected={};
  tree.Pick(selected,parent,false,false);
  REQUIRE(selected.keys.size()==2);
  const glm::vec3 delta{7,0,1};
  edit.TransformSet(selected,{},delta);
  CHECK(edit.Anchor(child).position==pose+delta);
  // The inspector already changed the primary child. Propagate to the
  // selected parent without applying the translation twice to its child.
  const auto parentPose=edit.Anchor(parent).position;
  selected.Pick(child,true);
  scene.objects.front().transform.position+=delta;
  edit.TransformSet(selected,pose,delta,glm::mat3(1),glm::vec3(1),false,glm::mat3(1),child);
  CHECK(edit.Anchor(parent).position==parentPose+delta);
  CHECK(edit.Anchor(child).position==pose+delta+delta);
  edit.TransformSet(selected,{},-delta);
  CHECK(edit.Anchor(child).position==pose+delta);
  selected.Pick(parent,true);
  auto before=LevelSnapshot(scene,layout);
  SnapshotHistory history;
  history.Reset(before);
  REQUIRE(edit.Duplicate(selected));
  auto copy=selected.Primary();
  auto copyChild=selected.keys.front();
  REQUIRE(tree.Parent(copyChild)==copy);
  CHECK(tree.Find(copy)->group!=tree.Find(parent)->group);
  CHECK(tree.Find(copy)->folder=="Mountain");
  LevelSelection one;one.Pick(copy);
  edit.TransformSet(one,{},delta);
  CHECK(edit.Anchor(copyChild).position==pose+delta+delta);
  auto after=LevelSnapshot(scene,layout);
  REQUIRE(history.Commit(after));
  CHECK(history.Undo()==before);
  auto redone=history.Redo();
  scene=redone.at("scene").get<Scene>();
  layout=redone.at("layout").get<carver::Layout>();
  tree.Validate(layout);
  CHECK(LevelSnapshot(scene,layout)==after);
  const auto path=std::filesystem::temp_directory_path()/("carver-hierarchy-"+NewContentId());
  std::filesystem::create_directories(path);
  REQUIRE(SaveScene((path/"world.scene.json").string(),scene));
  REQUIRE(carver::SaveLayout((path/"world.carver.json").string(),layout));
  Scene loaded;carver::Layout terrain;
  REQUIRE(LoadScene((path/"world.scene.json").string(),loaded));
  REQUIRE(carver::LoadLayout((path/"world.carver.json").string(),terrain));
  LevelHierarchy loadedTree{loaded};
  loadedTree.Validate(terrain);
  CHECK(loadedTree.Parent(copyChild)==copy);
  CHECK(loaded.objects.front().id==child.id);
  CHECK(terrain.shapes.front().id==parent.id);
  CHECK(json(loaded.organization)==json(scene.organization));
  CHECK(loaded.objects.back().transform.position==scene.objects.back().transform.position);
  std::filesystem::remove(path/"world.scene.json");
  std::filesystem::remove(path/"world.carver.json");
  std::filesystem::remove(path);
  edit.Erase(one);
  CHECK_FALSE(tree.Parent(copyChild));
  CHECK(edit.Anchor(copyChild).position==pose+delta+delta);
}

TEST_CASE("35C orphaned hierarchy and duplicate links cannot invalidate a level")
{
  Scene scene; carver::Layout layout;
  for (int i=0;i<3;i++) scene.objects.emplace_back().id=scene.NewId();
  using K=LevelKind;
  LevelKey a{K::Object,1},b{K::Object,2},c{K::Object,3};
  scene.organization={{a,b},{b,a},{a,c},{c,{K::Shape,3}}};
  LevelHierarchy tree{scene};
  tree.Validate(layout);
  CHECK(tree.Parent(a)==b);
  CHECK_FALSE(tree.Parent(b));
  CHECK_FALSE(tree.Parent(c));
  CHECK(scene.organization.size()==1);
  LevelSelection selection;selection.Pick(a,true);selection.Pick(b,true);
  tree.Group(selection,false);
  selection={};
  tree.Pick(selection,b,false,true);
  REQUIRE(selection.keys.size()==2);
  tree.Pick(selection,a,false,true);
  CHECK(selection.keys.empty());
}

TEST_CASE("35B cylinder scaling preserves the untouched axes across successive edits")
{
  Scene scene;carver::Layout layout;
  auto cylinder=carver::MakeShapePreset(carver::ShapePreset::Cylinder);
  cylinder.id=layout.NewId();
  layout.shapes.push_back(cylinder);
  LevelSelection set;set.Pick({LevelKind::Shape,cylinder.id});
  LevelCommands edit{scene,layout};
  const auto original=carver::PrimitiveExtent(cylinder.primitives.front());
  edit.TransformSet(set,{}, {},glm::mat3(1),{1,1,2});
  const auto& part=layout.shapes.front().primitives.front();
  CHECK(carver::PrimitiveExtent(part)==original*glm::vec3(1,1,2));
  edit.TransformSet(set,{}, {},glm::mat3(1),{2,.5f,1});
  CHECK(carver::PrimitiveExtent(part)==original*glm::vec3(2,.5f,2));
  edit.TransformSet(set,{}, {},glm::mat3(1),{.5f,1,1});
  CHECK(carver::PrimitiveExtent(part)==original*glm::vec3(1,.5f,2));
}

TEST_CASE("35G duplicate a reordered brush pair, then delete the copy of the cutter")
{
  Scene scene;
  carver::Layout layout;
  Object a,b;
  a.id = scene.NewId();
  b.id = scene.NewId();
  a.cutBevels.entries.push_back({b.id,{0,0,0},{1,0,0},.2f});
  scene.objects = {b,a};
  LevelSelection selection;
  selection.Pick({LevelKind::Object,a.id});
  selection.Pick({LevelKind::Object,b.id},true);
  LevelCommands commands{scene,layout};
  REQUIRE(commands.Duplicate(selection));
  REQUIRE(scene.objects.size() == 4);
  const auto newOther = scene.objects[2].id;
  REQUIRE(scene.objects[3].cutBevels.entries.size() == 1);
  CHECK(scene.objects[3].id < newOther);
  CHECK(scene.objects[3].cutBevels.entries[0].other == newOther);
  selection.Pick({LevelKind::Object,newOther});
  commands.Erase(selection);
  REQUIRE(scene.objects.size() == 3);
  CHECK(scene.objects[2].cutBevels.entries.empty());
  CHECK(scene.objects[1].cutBevels.entries.size() == 1);
}

TEST_CASE("35H disappearing gizmos release hover and drag ownership without swallowing the next pick")
{
  Im3d::Context context;
  context.getAppData().m_viewDirection = Im3d::Vec3(0,0,-1);
  auto frame = [&](bool down) {
    SetGizmoButton(context,down);
    context.reset();
  };
  frame(false);
  context.m_appId = 31;
  REQUIRE(context.makeHot(10,1.f,true));
  frame(true);
  CHECK(context.m_appHotId == 31);
  context.makeActive(10);
  frame(true);
  CHECK(context.m_appActiveId == 31);
  // Delete, switch to a covered view or enter Play: the old gizmo is
  // never called to clear its own ID.
  frame(false);
  CHECK(context.m_appActiveId == Im3d::Id_Invalid);
  CHECK(context.m_appHotId == Im3d::Id_Invalid);
  context.m_appId = 32;
  CHECK(context.makeHot(11,100.f,true));
  // Hover-only disappearance is just as important as a released drag.
  frame(false);
  CHECK(context.m_appHotId == Im3d::Id_Invalid);
  CHECK(context.makeHot(12,200.f,true));
}

TEST_CASE("35H missed handles pass plain clicks to level selection")
{
  for (bool bevels : {false,true}) {
    CHECK(LevelPickAllowed(!bevels,bevels,true,false,false,false,false));
    CHECK_FALSE(LevelPickAllowed(!bevels,bevels,true,false,false,false,true));
    CHECK_FALSE(LevelPickAllowed(!bevels,bevels,true,true,false,false,false));
    CHECK_FALSE(LevelPickAllowed(!bevels,bevels,true,false,false,true,false));
    CHECK_FALSE(LevelPickAllowed(!bevels,bevels,false,false,false,false,false));
  }
  CHECK_FALSE(LevelPickAllowed(false,true,true,false,true,false,false));
  CHECK(LevelPickAllowed(false,false,true,true,true,false,false));
}

TEST_CASE("35I before and after drops are distinct from parenting")
{
  using K = LevelKind;
  LevelKey a{K::Shape,1}, b{K::Shape,2}, other{K::Object,2};
  CHECK(OutlinerDrop(true,.15f) == RowDrop::Before);
  CHECK(OutlinerDrop(true,.5f) == RowDrop::Parent);
  CHECK(OutlinerDrop(true,.91f) == RowDrop::After);
  CHECK(OutlinerDrop(false,.05f) == RowDrop::Parent);

  Scene scene;
  carver::Layout l;
  auto solid = carver::MakeShapePreset(carver::ShapePreset::Box);
  solid.mode = carver::ShapeMode::Fill;
  solid.id = l.NewId();
  auto hole = solid;
  hole.mode = carver::ShapeMode::Carve;
  hole.id = l.NewId();
  hole.primitives.front().size = glm::vec3(.8f);
  l.shapes = {solid,hole};
  scene.organization.push_back({a,other,3,"Walls"});
  Object brush;
  brush.id = 1;
  scene.objects.push_back(brush);
  brush.id = 3;
  brush.brushType = BrushType::Standalone;
  scene.objects.push_back(brush);
  brush.id = 2;
  brush.brushType = BrushType::Subtractive;
  scene.objects.push_back(brush);

  LevelCommands edit{scene,l};
  SnapshotHistory history;
  const auto before = LevelSnapshot(scene,l);
  history.Reset(before);
  CHECK_FALSE(edit.Reorder({a,b,false}));
  CHECK_FALSE(l.orderedShapes);
  REQUIRE(carver::CaveSdf(l).Eval({0,0,0}) < 0);
  REQUIRE(edit.Reorder({b,a,false}));
  CHECK(l.orderedShapes);
  CHECK(l.standaloneBase);
  CHECK(carver::CaveSdf(l).Eval({0,0,0}) > 0);
  CHECK(carver::CaveSdf(l).Eval({80,0,0}) < 0);
  CHECK(json(scene) == before["scene"]);
  const auto after = LevelSnapshot(scene,l);
  REQUIRE(history.Commit(after));
  CHECK(history.Undo() == before);
  const auto restored = history.Redo().at("layout").get<carver::Layout>();
  REQUIRE(restored.shapes.front().id == b.id);
  CHECK(carver::CaveSdf(restored).Eval({80,0,0}) < 0);
  REQUIRE(edit.Reorder({other,{K::Object,1},false}));
  CHECK(scene.objects.front().id == 2);
  CHECK(scene.objects[1].id == 3);
  CHECK(scene.objects.back().id == 1);
  CHECK_FALSE(edit.Reorder({other,{K::Object,3},false}));
  auto rows = LevelItems{scene,l}.Rows();
  REQUIRE(rows.size() == 5);
  CHECK(rows[0].type == "Subtractive");
  CHECK(rows[1].rank == 0);
  CHECK(rows[2].type == "Additive");
  CHECK(rows[3].type == rows[0].type);
  CHECK(rows[4].type == rows[2].type);
  CHECK(rows[3].rank == 3);
  CHECK(rows[4].rank == 4);

  // An initially subtractive Legacy world must retain surrounding rock.
  l = carver::Layout{};
  l.shapes = {hole,solid};
  REQUIRE(edit.Reorder({b,a,true}));
  CHECK_FALSE(l.standaloneBase);
  CHECK(carver::CaveSdf(l).Eval({80,0,0}) > 0);
  CHECK(carver::CaveSdf(l).Eval({0,0,0}) < 0);
}

TEST_CASE("35I multi-row move keeps relative order, skips base terrain and attached floors")
{
  Scene scene;
  auto l = carver::NewWorld();
  auto box = carver::MakeShapePreset(carver::ShapePreset::Box);
  for (int i=0; i<6; ++i) {
    box.id = l.NewId();
    l.shapes.push_back(box);
  }
  l.shapes[1].terrain.kind = carver::TerrainKind::Landmass;
  l.shapes[3].floorCut = true;
  l.shapes[3].attach.kind = carver::AttachKind::Chamber;
  auto key = [](uint32_t id){return LevelKey{LevelKind::Shape,id};};
  LevelSelection moving;
  moving.Pick(key(5));
  moving.Pick(key(1),true);
  moving.Pick({LevelKind::Object,3},true);
  LevelCommands edit{scene,l};
  CHECK_FALSE(edit.Reorder({key(5),key(1),true,moving}));
  CHECK_FALSE(edit.Reorder({key(5),key(2),true,moving}));
  CHECK_FALSE(edit.Reorder({key(4),key(6),true}));
  REQUIRE(edit.Reorder({key(5),key(6),true,moving}));
  std::vector<uint32_t> ids;
  for (const auto& s : l.shapes) ids.push_back(s.id);
  const std::vector<uint32_t> expected{3,2,6,4,1,5};
  CHECK(ids == expected);
}
