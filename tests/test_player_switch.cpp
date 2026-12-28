// The player of a level: another one is loaded when the level asks for her, and a file that cannot be read changes
// nothing that was there before.
// Every case works in a folder of its own (Players). The assets of the project are only read.
#include <doctest/doctest.h>

#include <engine/App.h>
#include <engine/core/Files.h>
#include <game/ActorAsset.h>
#include <game/Person.h>

#include <SDL3/SDL_log.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

using namespace cave;

namespace {
namespace fs=std::filesystem;

// The players of one test: a folder made for it, with the usual player "First" in it, loaded as after the start of the
// editor. The folder is removed afterwards, also when the test stops early.
struct Players {
  fs::path folder;
  std::string usual;  // the file of the usual player
  std::string other;  // a name no person of the project has: the player a level of the test asks for
  std::string hers;   // the file of that player
  std::unique_ptr<App> app=std::make_unique<App>();

  Players()
  {
    // A folder that could be made new belongs to this test and to nobody else. Only such a folder is used.
    const auto stamp=std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    for (int i=0;i<16 && !made_;++i) {
      std::error_code ec;
      folder=fs::temp_directory_path()/("CarverPlayers-"+stamp+"-"+std::to_string(i));
      made_=fs::create_directory(folder,ec);
    }
    try {
      REQUIRE_MESSAGE(made_,"A folder for the players of the test cannot be made: "<<folder.string());
      usual=(folder/"player.actor.json").string();
      other="switch-"+stamp;
      hers=(folder/(other+".actor.json")).string();
      Good(usual,"First");
      app->options.usualPlayer=usual;
      app->options.playerPath=usual;
      std::string error;
      REQUIRE_MESSAGE(LoadPlayerAsset(usual,app->playerAsset,error),error);
      app->playerAssetLoaded=true;
    } catch (...) {
      Remove();
      throw;
    }
  }
  ~Players() {Remove();}
  Players(const Players&)=delete;
  Players& operator=(const Players&)=delete;

  // A player file that reads well, with this name in it.
  void Good(const std::string& file,const std::string& name) const
  {
    auto player=MakeDefaultPlayer();
    player.name=name;
    // SaveActor does not write over a file it cannot read, so the text is made beside it.
    const auto stage=file+".stage";
    std::string error;
    REQUIRE_MESSAGE(SaveActor(stage,player,&error),error);
    const auto text=ReadTextFile(stage);
    REQUIRE(text);
    REQUIRE(WriteFileAtomic(file,*text));
    std::error_code ec;
    fs::remove(stage,ec);
  }
  void Damaged(const std::string& file) const {REQUIRE(WriteFileAtomic(file,std::string("{ this is no player")));}
  std::string Text(const std::string& file) const
  {
    const auto text=ReadTextFile(file);
    REQUIRE_MESSAGE(text,"Cannot read "<<file);
    return *text;
  }
  // The level asks for the other player from now on. Where that leads is checked first: into the folder of the test.
  void Ask()
  {
    Scene asks;
    asks.playerActor=other;
    REQUIRE(LevelPlayerPath(usual,asks)==hers);
    app->scene.playerActor=other;
  }
  const std::string& Name() const {return app->playerAsset.name;}
  const std::string& SavedTo() const {return app->options.playerPath;}
  const std::string& Complaint() const {return app->playerLoadFailure;}

private:
  bool made_=false;
  void Remove() noexcept
  {
    std::error_code ec;
    if (made_) fs::remove_all(folder,ec);
    made_=false;
  }
};

// What the engine says in its log while this lives.
struct Heard {
  std::vector<std::string> lines;
  Heard()
  {
    SDL_GetLogOutputFunction(&before_,&beforeData_);
    SDL_SetLogOutputFunction(&Heard::Take,this);
  }
  ~Heard() {SDL_SetLogOutputFunction(before_,beforeData_);}
  Heard(const Heard&)=delete;
  Heard& operator=(const Heard&)=delete;
  int With(const std::string& part) const
  {
    return static_cast<int>(std::count_if(lines.begin(),lines.end(),[&](const std::string& l){return l.find(part)!=std::string::npos;}));
  }

private:
  SDL_LogOutputFunction before_=nullptr;
  void* beforeData_=nullptr;
  static void SDLCALL Take(void* self,int,SDL_LogPriority,const char* message)
  {
    static_cast<Heard*>(self)->lines.emplace_back(message?message:"");
  }
};
} // namespace

// The control: this worked before as well.
TEST_CASE("A level that asks for another player gets her, and her file is the one a save goes to")
{
  Players p;
  p.Good(p.hers,"Second");
  p.Ask();
  p.app->UseLevelPlayer();
  CHECK(p.Name()=="Second");
  CHECK(p.SavedTo()==p.hers);
  CHECK(p.Complaint().empty());
  CHECK(p.app->playerAssetLoaded);

  p.app->scene.playerActor.clear();  // the usual player again
  p.app->UseLevelPlayer();
  CHECK(p.Name()=="First");
  CHECK(p.SavedTo()==p.usual);
  CHECK(p.Complaint().empty());
}

TEST_CASE("A player file that cannot be read changes nothing, the reason stays, and she is loaded once the file is repaired")
{
  Players p;
  p.Damaged(p.hers);
  const auto first=p.Text(p.usual),damaged=p.Text(p.hers);
  p.Ask();
  {
    Heard heard;
    for (int frame=0;frame<120;++frame) p.app->UseLevelPlayer();  // the editor asks in every frame
    CHECK(heard.With(p.other)==1);  // said once: the file is not read again and again
  }
  // The player from before is whole, and her file is still where a save goes.
  CHECK(p.Name()=="First");
  CHECK(p.SavedTo()==p.usual);
  CHECK(p.app->playerAssetLoaded);
  // The reason stays where the editor shows it. While it stands the editor does not save the player.
  CHECK(p.Complaint().find(p.other)!=std::string::npos);
  CHECK_FALSE(p.app->PlayerFileProtected());  // her own file is whole
  CHECK(p.Text(p.usual)==first);
  CHECK(p.Text(p.hers)==damaged);

  // Repaired, and asked again without choosing somebody else in between.
  p.Good(p.hers,"Second");
  p.app->ReloadPlayer();
  p.app->UseLevelPlayer();
  CHECK(p.Name()=="Second");
  CHECK(p.SavedTo()==p.hers);
  CHECK(p.Complaint().empty());
  CHECK(p.Text(p.usual)==first);
}

TEST_CASE("When the level no longer asks for the player that cannot be read, the complaint ends")
{
  Players p;
  p.Damaged(p.hers);
  p.Ask();
  p.app->UseLevelPlayer();
  REQUIRE_FALSE(p.Complaint().empty());

  p.app->scene.playerActor.clear();  // as Ctrl+Z does
  p.app->UseLevelPlayer();
  CHECK(p.Complaint().empty());
  CHECK(p.Name()=="First");
  CHECK(p.SavedTo()==p.usual);
}

TEST_CASE("Choosing a player whose file cannot be read is refused, and the level keeps the player it had")
{
  Players p;
  p.Damaged(p.hers);
  const auto first=p.Text(p.usual),damaged=p.Text(p.hers);
  {
    Scene asks;
    asks.playerActor=p.other;
    REQUIRE(LevelPlayerPath(p.usual,asks)==p.hers);
  }
  std::string why;
  CHECK_FALSE(p.app->ChooseLevelPlayer(p.other,why));
  CHECK(why.find(p.other)!=std::string::npos);
  CHECK(p.app->scene.playerActor.empty());  // the level is as it was
  CHECK(p.Name()=="First");
  CHECK(p.SavedTo()==p.usual);
  CHECK(p.Complaint().empty());  // nothing is left open: the player from before is the player of the level
  CHECK(p.Text(p.usual)==first);
  CHECK(p.Text(p.hers)==damaged);

  // Repaired and chosen again.
  p.Good(p.hers,"Second");
  why.clear();
  CHECK(p.app->ChooseLevelPlayer(p.other,why));
  CHECK(why.empty());
  CHECK(p.app->scene.playerActor==p.other);
  CHECK(p.Name()=="Second");
  CHECK(p.SavedTo()==p.hers);
  CHECK(p.Text(p.usual)==first);
}

TEST_CASE("Keeping the player that stayed ends the complaint, and nothing is read or replaced for it")
{
  Players p;
  p.Damaged(p.hers);
  const auto first=p.Text(p.usual),damaged=p.Text(p.hers);
  p.Ask();
  p.app->UseLevelPlayer();
  REQUIRE(p.app->LevelPlayerFailed());
  p.app->playerAsset.name="First, changed";  // work on her that no file holds yet

  p.app->KeepLevelPlayer();
  CHECK_FALSE(p.app->LevelPlayerFailed());
  CHECK(p.Complaint().empty());
  CHECK(p.app->scene.playerActor.empty());  // the level asks for the player it has
  CHECK(p.Name()=="First, changed");
  CHECK(p.SavedTo()==p.usual);
  {
    Heard heard;
    for (int frame=0;frame<3;++frame) p.app->UseLevelPlayer();
    CHECK(heard.lines.empty());  // settled: nothing is asked for any more
  }
  CHECK(p.Name()=="First, changed");
  CHECK(p.Text(p.usual)==first);
  CHECK(p.Text(p.hers)==damaged);
}

TEST_CASE("A player whose own file can no longer be read stays as she was, protected, until the file reads again")
{
  Players p;
  p.Damaged(p.usual);
  p.app->ReloadPlayer();
  CHECK_FALSE(p.Complaint().empty());
  CHECK(p.app->PlayerFileProtected());
  CHECK(p.Name()=="First");
  CHECK(p.SavedTo()==p.usual);
  p.app->UseLevelPlayer();  // the level asks for nobody else: nothing is settled by that
  CHECK_FALSE(p.Complaint().empty());

  p.Good(p.usual,"First again");
  p.app->ReloadPlayer();
  CHECK(p.Complaint().empty());
  CHECK_FALSE(p.app->PlayerFileProtected());
  CHECK(p.Name()=="First again");
  CHECK(p.SavedTo()==p.usual);
}

TEST_CASE("When the unreadable file of the player is taken away, nothing is left to protect and she can be saved anew")
{
  Players p;
  p.Damaged(p.usual);
  p.app->ReloadPlayer();
  REQUIRE_FALSE(p.Complaint().empty());

  REQUIRE(fs::remove(p.usual));
  p.app->ReloadPlayer();
  CHECK(p.Complaint().empty());
  CHECK(p.Name()=="First");  // the player in memory stays
  CHECK(p.SavedTo()==p.usual);
  CHECK_FALSE(p.app->playerAssetLoaded);  // as a player that was made at start: the next save writes her
}

TEST_CASE("When the unreadable file of a player that was never read is taken away, her window hears of it")
{
  Players p;
  p.app->playerAssetLoaded=false;  // as the stand-in made at start while the file of the player could not be read
  p.Damaged(p.usual);
  p.app->ReloadPlayer();
  REQUIRE(p.app->PlayerFileProtected());
  const int before=p.app->actorsReloaded;

  REQUIRE(fs::remove(p.usual));
  p.app->ReloadPlayer();
  CHECK_FALSE(p.app->PlayerFileProtected());
  CHECK(p.Complaint().empty());
  CHECK(p.app->actorsReloaded>before);  // her window takes her over as a player without a file: the next save writes her
}

TEST_CASE("Keeping the usual player leaves the level asking for nobody, also after a wish for a file that is not there")
{
  Players p;
  const std::string ghost="ghost-"+p.other;  // no file and no person of that name
  {
    Scene asks;
    asks.playerActor=ghost;
    REQUIRE(LevelPlayerPath(p.usual,asks)==p.usual);  // such a wish leads to the usual player
  }
  p.app->scene.playerActor=ghost;
  p.app->UseLevelPlayer();
  REQUIRE(p.Complaint().empty());
  REQUIRE(p.SavedTo()==p.usual);

  p.Damaged(p.hers);
  p.Ask();
  p.app->UseLevelPlayer();
  REQUIRE(p.app->LevelPlayerFailed());
  p.app->KeepLevelPlayer();
  CHECK(p.app->scene.playerActor.empty());  // the usual player, not the name that has no file
  CHECK(p.Complaint().empty());
  CHECK(p.Name()=="First");
}
