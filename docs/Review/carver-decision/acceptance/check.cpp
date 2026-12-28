// Separate executable for a disposable project. Do not add this to Carver's tests glob.
// Each command runs in its own process. Exit codes are 0 for pass, 1 for regression,
// and 2 for invalid setup or failure of a control that should have worked.
#include <carver/LevelFiles.h>
#include <carver/LandStore.h>
#include <carver/Mountain.h>
#include <carver/RegionCook.h>
#include <carver/Sdf.h>
#include <carver/Shapes.h>
#include <carver/SharedCuts.h>
#include <engine/App.h>
#include <engine/Paths.h>
#include <engine/scene/MoveLibrary.h>
#include <land/LandFile.h>
#include <land/LandSolver.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

namespace {
namespace fs = std::filesystem;
using namespace cave;
using namespace cave::carver;
using std::string;

void fixture(bool ok, const string& message) {
    if (!ok) throw std::runtime_error(message);
}

string readBytes(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    fixture(in.good(), "Cannot read "+path.string());
    return string(std::istreambuf_iterator<char>(in), {});
}

void writeBytes(const fs::path& path, const string& data) {
    std::ofstream out(path, std::ios::binary);
    out << data;
    out.close();
    fixture(out.good(), "Cannot write fixture "+path.string());
}

const char* ridge = "size 64\npoints 256\nedge 4\nrain .5\ncrest 20 30 9  40 30 12\n";

bool testMoves(const fs::path& root) {
    const auto folder=root/"assets"/"moves";
    fixture(fs::equivalent(MoveFolder(),folder),"Wrong MoveFolder before test");
    const auto existing=folder/"test_change.move.json";
    const auto catalog=folder/"library.json";
    const string original=readBytes(existing), before=readBytes(catalog);
    doctest::Context ctx;
    ctx.addFilter("test-case","A move file that changes on disk*");
    ctx.setOption("no-colors",true);
    int code=ctx.run();
    fixture(code==0,"Existing doctest failed before asset integrity check");
    bool present=fs::is_regular_file(existing);
    bool same=present && readBytes(existing)==original;
    bool sameLibrary=fs::is_regular_file(catalog) && readBytes(catalog)==before;
    std::cout<<"seedPresent="<<present<<" seedUnchanged="<<same<<" libraryUnchanged="<<sameLibrary<<"\n";
    return same && sameLibrary;
}

void checkUnknownType(const fs::path& root) {
    // A valid object followed by a project type the executable cannot know about.
    const auto path=(root/"assets"/"unavailable.actor.json").string();
    const auto standard=MakeObjectActor("Door");
    string error;
    fixture(SaveActor(path,standard,&error),"Cannot stage known actor");
    ActorAsset loaded;
    fixture(LoadActor(path,loaded,&error),"Known actor could not load");
    auto raw=cave::json::parse(readBytes(path));
    raw.at("components").push_back({{"type","FixtureUnavailableComponent"},
        {"componentId",9204271},{"name","DoorMotor"},{"opening_speed",2.5}});
    const string bytes=raw.dump(2);
    writeBytes(path,bytes);
    const auto decoded=raw.get<ActorAsset>();
    const bool allowed=LoadActor(path,loaded,&error);
    const bool diagnostic=!error.empty();
    error.clear();
    const bool overwritten=SaveActor(path,standard,&error);
    const bool unchanged=readBytes(path)==bytes;
    std::cout<<"rawDecoderSkipped="<<(decoded.components.size()<raw.at("components").size())
             <<" loadRefused="<<!allowed<<" overwriteRefused="<<!overwritten
             <<" unchanged="<<unchanged<<"\n";
    fixture(!allowed && diagnostic && !overwritten && !error.empty() && unchanged,
            "Unknown type handling changed. Verify original-file safety before proceeding");
}

bool testPlayer(const fs::path& root) {
    auto app=std::make_unique<App>();
    auto a=(root/"assets"/"player.actor.json").string();
    auto b=(root/"assets"/"reviewfake.actor.json").string();
    app->options.usualPlayer=a;
    app->options.playerPath=a;
    app->playerAsset=MakeDefaultPlayer();
    app->playerAsset.name="First";
    app->playerAssetLoaded=true;
    string error;
    fixture(SaveActor(a,app->playerAsset,&error),"Could not create A");
    const string bytes=readBytes(a);
    writeBytes(b,"malformed B");
    app->scene.playerActor="reviewfake";
    app->UseLevelPlayer();
    bool errorVisible=!app->playerLoadFailure.empty();
    bool stillTargetsA=app->options.playerPath==a;
    auto next=MakeDefaultPlayer();
    next.name="Second";
    fixture(SaveActor(b+".stage",next,&error),"Could not stage repaired B");
    writeBytes(b,readBytes(b+".stage"));
    app->ReloadPlayer();
    app->UseLevelPlayer();
    const bool repaired=app->playerAsset.name=="Second" && app->options.playerPath==b &&
                        app->playerLoadFailure.empty();
    const bool untouched=readBytes(a)==bytes;
    std::cout<<"errorVisible="<<errorVisible<<" pathStillA="<<stillTargetsA
             <<" retryLoadsB="<<repaired<<" aUnchanged="<<untouched<<"\n";
    // The native error guard is a necessary condition. Verify Save/Save All in the UI too.
    return errorVisible && repaired && untouched;
}

bool testRecovery(const fs::path& root) {
    const land::Preset preset{"Hill","",ridge};
    Layout layout;
    Scene scene;
    DressLevel(scene,layout,preset);
    auto shape=MakeMountain(preset,{10,3,-5});
    shape.id=layout.NewId();
    layout.shapes.push_back(shape);
    const string stem=(root/"levels"/"Recovery").string();
    LevelFiles f{stem+".scene.json",stem+".carver.json"};
    LandStore::Name(layout,f.scene);
    auto& rel=layout.shapes.front().terrain.relief;
    string error;
    for(int seed : {17,64}) {
        scene.playerStart.x=float(seed);
        rel.plan=string(ridge)+"seed "+std::to_string(seed)+"\n";
        fixture(f.Save(scene,layout,error),"Failed to create level pair");
        fixture(LandStore::SaveText(rel,error),"Failed to write plan");
    }
    Scene restored;
    Layout terrain;
    fixture(f.Load(restored,terrain,error) && restored.playerStart.x==64 &&
            !terrain.shapes.empty() && terrain.shapes[0].terrain.relief.plan==rel.plan,
            "Current generation did not load");
    writeBytes(f.scene,"broken");
    fixture(f.Load(restored,terrain,error) && !terrain.shapes.empty(),"No readable backup");
    const auto& plan=terrain.shapes[0].terrain.relief.plan;
    std::cout<<"sceneX="<<restored.playerStart.x<<" plan17="<<(plan==string(ridge)+"seed 17\n")
             <<" plan64="<<(plan==string(ridge)+"seed 64\n")<<"\n";
    return restored.playerStart.x==17 && plan==string(ridge)+"seed 17\n";
}

bool testDoor(const fs::path& root) {
    Layout layout=NewWorld();
    layout.params.noiseAmp=0;
    Scene scene;
    auto slab=MakeShapePreset(ShapePreset::Box);
    slab.id=layout.NewId(); slab.mode=ShapeMode::Fill;
    slab.pos={-10,0,0}; slab.primitives.front().size={6,6,6};
    layout.shapes.push_back(slab);
    Object cut;
    cut.id=scene.NewId(); cut.brushType=BrushType::Subtractive;
    cut.transform.position={-2,0,0}; cut.transform.scale={40,2,2};
    scene.objects.push_back(cut);
    SettleOrder(scene,layout); ShareCuts(scene,layout);
    const string file=(root/"old-door.regions").string();
    string error;
    auto from=RegionCook::Revision(layout,{});
    float first=CaveSdf(layout).Eval({-10,0,0});
    fixture(RegionCook::Cook(file,layout,{},error,&scene),"Door fixture did not cook");
    RegionCook control;
    fixture(control.Open(file,from,error),"Fresh package did not reopen");
    scene.objects[0].transform.position.z=4;
    ShareCuts(scene,layout);
    auto to=RegionCook::Revision(layout,{});
    float second=CaveSdf(layout).Eval({-10,0,0});
    fixture(first<0 && second>0,"Door move did not change surface");
    RegionCook old;
    bool reused=old.Open(file,to,error);
    std::cout<<"before="<<first<<" after="<<second<<" revisionChanged="<<(from!=to)
             <<" staleAccepted="<<reused<<"\n";
    return from!=to && !reused;
}

// Validate the actual payloads, independently of what's in the editor's map cache.
float meshTop(const RegionCook& package) {
    float top=-std::numeric_limits<float>::infinity();
    string error;
    for(size_t i=0;i<package.Entries().size();++i) {
        ChunkMesh chunk;
        if(!package.Read(i,chunk,error)) throw std::runtime_error("Cannot read region: "+error);
        for(const auto& v:chunk.mesh.vertices) top=std::max(top,v.position.y);
    }
    fixture(std::isfinite(top),"No readable region vertices");
    return top;
}

bool sameSurface(const RegionCook& a,const RegionCook& b) {
    if (a.Spacing()!=b.Spacing() || a.Entries().size()!=b.Entries().size()) return false;
    // The cooker sorts these by key. Exclude file offsets and other storage metadata.
    for(size_t i=0;i<a.Entries().size();++i) {
        const auto& x=a.Entries()[i];
        const auto& y=b.Entries()[i];
        if (x.key!=y.key || x.hash!=y.hash || x.collisionHash!=y.collisionHash) return false;
    }
    return true;
}

bool testMountain(const fs::path& root) {
    const land::Preset preset{"Hill","",ridge};
    Layout layout;
    Scene scene;
    DressLevel(scene,layout,preset);
    auto hill=MakeMountain(preset,{0,0,0});
    hill.id=layout.NewId(); layout.shapes.push_back(hill);
    auto& rel=layout.shapes.front().terrain.relief;
    rel.land="levels/Headless.land";
    fixture(!LandStore::Finished(rel),"Unexpected solved cache");
    string error;
    const string file=(root/"unresolved.regions").string();
    const bool accepted=RegionCook::Cook(file,layout,{},error,&scene);
    const bool declined=!accepted && !error.empty() && !fs::exists(file);
    const auto observed=LandStore::Finished(rel);
    auto plan=land::LandPlan::Read(preset.text);
    auto solved=land::Solve(plan);
    fixture(bool(solved),"Reference solve failed");
    const auto key=land::Key(plan);
    auto exact=std::make_shared<LandMap>(land::LandFile(solved->land,key),key);
    fixture(exact->highest>1,"Reference plan is flat");
    bool matches=observed && observed->file.key==key && observed->file.height==exact->file.height;
    LandStore::Finish(rel,exact);
    const string baseline=(root/"solved.regions").string();
    fixture(RegionCook::Cook(baseline,layout,{},error,&scene),"Solved control cook failed");
    auto revision=RegionCook::Revision(layout,{});
    RegionCook good,old;
    fixture(good.Open(baseline,revision,error),"Solved control could not reopen");
    const float goodTop=meshTop(good);
    const bool reopened=accepted && old.Open(file,revision,error);
    const bool same=reopened && sameSurface(good,old);
    std::cout<<"published="<<accepted<<" exactCachedAtPublication="<<matches<<" expectedPeak="
             <<exact->highest<<" acceptedAfterSolve="<<reopened<<" refusedCleanly="<<declined
             <<" solvedMeshY="<<goodTop;
    if(reopened) std::cout<<" firstMeshY="<<meshTop(old)<<" samePayloads="<<same;
    std::cout<<"\n";
    return declined || same;
}

bool testBegin() {
    auto app=std::make_unique<App>();
    app->options.offscreen=true;
    fixture(app->physics.Init(),"Physics initialization failed");
    app->EnterEdit();
    app->playerAsset=MakeDefaultPlayer();
    app->playerAsset.input.bindings.clear();
    auto& asset=app->actorAssets.emplace_back(MakeObjectActor("Welcome"));
    auto& placed=app->scene.actors.emplace_back();
    placed.id=1; placed.asset=asset.name; placed.transform.position={30,0,30};
    app->scene.playerStart={0,10,0};
    auto& graph=asset.logic.behaviors.emplace_back();
    graph.nodes.emplace_back().op=Operation::BeginPlay;
    auto& warp=graph.nodes.emplace_back();
    warp.op=Operation::TeleportPlayer; warp.first.pose.position={8,9,0};
    graph.wires={{0,1,2}};
    bool valid=CheckBehavior(graph,asset).empty();
    float xs[2][2]{};
    for(int t=0;t!=2;++t) {
        graph.nodes.front().op=t?Operation::Tick:Operation::BeginPlay;
        app->camera.position={0,10+app->Dims().eyeHeight,0};
        app->EnterPlay();
        for(int i=0;i!=2;++i) {
            app->UpdatePlay(1.f/60);
            xs[t][i]=app->physics.CharacterFeet().x;
        }
        app->EnterEdit();
    }
    app->physics.Shutdown();
    std::cout<<"graphAccepted="<<valid<<" beginX="<<xs[0][0]<<","<<xs[0][1]
             <<" tickX="<<xs[1][0]<<","<<xs[1][1]<<"\n";
    fixture(std::abs(xs[1][0]-8)<.01f,"Control Tick did not move the player");
    return valid && std::abs(xs[0][0]-8)<.01f && std::abs(xs[0][1]-8)<.01f;
}
}

int main(int argc,char** argv) {
    try {
        fixture(argc==4,"Use run.py with a disposable project");
        const auto root=fs::canonical(argv[1]);
        fixture(root.filename().string().starts_with("carver-acceptance-") &&
                fs::equivalent(fs::current_path(),root) && fs::equivalent(ProjectRoot(),root) &&
                readBytes(root/".acceptance-fixture")==argv[2],"Refusing to run outside the fixture");
        const string cmd=argv[3];
        if(cmd=="guard") { checkUnknownType(root); return 0; }
        if(cmd=="moves")return testMoves(root)?0:1;
        if(cmd=="player")return testPlayer(root)?0:1;
        if(cmd=="recovery")return testRecovery(root)?0:1;
        if(cmd=="door")return testDoor(root)?0:1;
        if(cmd=="mountain")return testMountain(root)?0:1;
        if(cmd=="begin")return testBegin()?0:1;
        if(cmd=="root") {
            const auto dir=root/"build"/"Preview";
            fs::create_directories(dir/"levels");
            fs::create_directories(dir/"bin_16");
            writeBytes(dir/"CMakeLists.txt","project(CarverEngine)\n");
            const auto fromExe=FindProjectRoot(dir/"bin_16");
            std::cout<<"previewMarkerWins="<<(fromExe==dir)<<"\n";
            return 0;
        }
        throw std::runtime_error("Unknown check");
    } catch(const std::exception& e) {
        std::cerr<<"Invalid fixture or control: "<<e.what()<<"\n";
        return 2;
    }
}
