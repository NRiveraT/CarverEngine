#include <doctest/doctest.h>
#include <engine/scene/TextureDetail.h>
#include <engine/Paths.h>
#include <SDL3/SDL_surface.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <engine/gpu/RenderQuality.h>
#include <engine/gpu/TextureSet.h>

using namespace cave;

TEST_CASE("Full terrain detail preserves both sets of relief maps and the material budget") {
  MaterialLibrary library;
  auto& floor=library.entries.emplace_back();
  floor.name=library.rock="Floor";
  floor.baseMap="floor.jpg";
  floor.normalMap="floorNormal.jpg";
  floor.ormMap="floorHeight.png";
  floor.ormHeight=true;
  floor.reliefCm=3;
  TexturePages pages;
  pages.names={"s:floor.jpg","l:floorNormal.jpg","l:floorHeight.png",
               "s:cliff.jpg","l:cliffNormal.jpg","l:cliffHeight.png"};
  CHECK(TextureDetail::FineEligible(library,pages,RenderQuality{}.detailPages));
  CHECK_FALSE(TextureDetail::FineEligible(library,pages,RenderQuality::Balanced().detailPages));
  CHECK_FALSE(TextureDetail::FineEligible(library,pages,RenderQuality::Laptop().detailPages));
  CHECK(TextureDetail::fineSlots==pages.names.size());
  CHECK(TextureDetail::finePoolBytes<=TextureDetail::bytes*TextureDetail::slots);
  CHECK(TextureDetail::finePoolBytes+previewMipBytes*pages.names.size()+
        TextureDetail::bytes<=materialPayload);
  DetailPool pool(pages);
  pool.targetSide=1024;
  CHECK(pool.capacity==6);
  CHECK(pool.Bytes(6)==TextureDetail::finePoolBytes);
  // Two colour maps and four data maps: slots 0 and 3 hold colour.
  TextureDemand demand;
  demand.Add(0,false,10);
  demand.Add(1,true,9);
  demand.Add(3,false,8);
  CHECK(pool.Next(demand).second==0);
  pool.pages[0]=0;
  CHECK(pool.Next(demand).second==1);
  pool.pages[1]=3;
  CHECK(pool.Next(demand).second==3);
  pool.Limit(3);
  CHECK(pool.Next(demand).first==-1);
  uint8_t blocks[32]{},rgb[16]{};
  for(int i=0;i<32;++i) blocks[i]=uint8_t(i);
  TextureDetail::CopyRGB(rgb,blocks,sizeof(blocks));
  for(int i=0;i<16;++i) CHECK(rgb[i]==blocks[16*(i/8)+8+i%8]);
  floor.reliefCm=0;
  CHECK_FALSE(TextureDetail::FineEligible(library,pages,22));
  floor.reliefCm=3;
  pages.names.push_back("s:prop.jpg");
  CHECK_FALSE(TextureDetail::FineEligible(library,pages,22));
  pages.names.pop_back();
  pages.names.back()="l:builtin/geology/strata";
  CHECK_FALSE(TextureDetail::FineEligible(library,pages,22));
  pages.names.back()="l:imported/1.png";
  CHECK_FALSE(TextureDetail::FineEligible(library,pages,22));
}

TEST_CASE("The GPU decodes colour pages from sRGB and leaves data pages alone") {
  const auto decodes=[](SDL_GPUTextureFormat f) {
    return f>=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB && f<=SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM_SRGB;
  };
  for (const auto* name:{"s:map.png","l:map.png"}) {
    const auto& kind=pageFormats[IsColorPage(name)];
    for (auto format:{kind.preview,kind.separate,kind.shared}) CHECK(decodes(format)==(name[0]=='s'));
  }
}

TEST_CASE("Colour and data share the detail slots in the ratio of the maps") {
  bool full=true,fair=true,dense=true;
  for (int maps=1;maps<=int(TexturePages::limit);++maps) for (int colors=0;colors<=maps;++colors) {
    TexturePages pages;
    for (int i=0;i<maps;++i) pages.names.push_back(PageName(std::to_string(i),i<colors));
    const DetailPool pool(pages);
    full&=pool.capacity==std::min(maps,int(TextureDetail::slots));
    int used[2]{};
    for (int slot=0;slot<pool.capacity;++slot) {
      auto& count=used[pool.Color(slot)];
      dense&=pool.Layer(slot)==count;
      ++count;
      fair&=used[1]==pool.ColorSlots(slot+1) && used[1]<=colors && used[0]<=maps-colors &&
            std::abs(float(used[1])-(slot+1)*float(colors)/maps)<1;
    }
  }
  CHECK(full);  // no slot without use while maps wait for one
  CHECK(fair);
  CHECK(dense); // the layers of an array count up from 0
}

TEST_CASE("BC3 bands upload each byte once and publish complete chains only") {
  for (auto width:{TextureDetail::side,TextureDetail::fineSide}) {
    DetailPool pool;
    pool.pages[0]=9;
    pool.upload.id=3;
    pool.upload.slot=0;
    unsigned cursor=0;
    const unsigned parts=width==1024 ? 5u : 1u;
    for (unsigned part=0;part<parts;++part) {
      REQUIRE(pool.upload.part==part);
      const auto band=TextureDetail::UploadBand(width,part);
      CHECK(band.offset==cursor);
      CHECK(band.size<=349520);
      CHECK(band.final==(part+1==parts));
      if (band.final) {
        CHECK((width>>band.mip)==512);
        CHECK(band.size==TextureDetail::bytes);
      } else {
        CHECK(band.mip==0);
        CHECK(band.y%4==0);
        CHECK(band.y*width==cursor);
        CHECK(band.size==width*width/4);
      }
      cursor+=band.size;
      pool.FinishBand(band.final);
      CHECK(pool.Slot(9)==-1);
      CHECK(pool.Slot(3)==(band.final ? 0 : -1));
    }
    CHECK(pool.upload.id==-1);
    CHECK(cursor==TextureDetail::Bytes(width));
    CHECK(TextureDetail::UploadBand(width,parts).size==0);
  }
  CHECK(TextureDetail::Bytes(2048)==0);
}

TEST_CASE("The 1K BC3 encoder preserves detail in its independent alpha channel") {
  // A checkout without the level assets still exercises the same channel
  // with a standard normal map, where alpha stores the X component.
  const bool locker=std::filesystem::exists(ProjectRoot()/"assets/textures/locker/cliff_side_ormh_1k.png");
  const auto key=locker ? "l:locker/cliff_side_ormh_1k.png" : "l:slate_normal.png";
  const auto chain=TextureDetail::ReadSized(key,!locker,1024);
  REQUIRE(chain.blocks.size()==TextureDetail::fineBytes);
  unsigned varied=0;
  for (unsigned offset=0;offset<1024*1024;offset+=16)
    varied+=chain.blocks[offset]!=chain.blocks[offset+1];
  CHECK(varied>0);
}

TEST_CASE("Separate detail textures stay within their memory and survive material edits") {
  CHECK(TextureDetail::ChainBytes(512)==TextureDetail::bytes);
  CHECK(TextureDetail::ChainBytes(1024)==TextureDetail::fineBytes);
  const size_t MiB=1024*1024;
  CHECK(TextureSet::SideFor(4,256*MiB)==2048);
  CHECK(TextureSet::SideFor(69,256*MiB)==1024);
  CHECK(TextureSet::SideFor(96,16*MiB)==512);

  const auto fake=[](int i) {return reinterpret_cast<SDL_GPUTexture*>(uintptr_t(16*(i+1)));};
  TexturePages pages;
  pages.names={"s:a","l:b","s:c"};
  pages.hashes={1,2,3};
  TextureDemand demand;
  demand.score[0]=5; // colour a
  demand.score[3]=9; // normal b
  demand.score[4]=2; // colour c
  TextureSet set;
  CHECK(set.Wanted(demand,pages,10,100)==3);
  set.maps[3]={fake(3),10,set.TakeSlot(),false};
  set.bytes=10;
  set.reads.push_back({"s:a",1,false,10,{}});
  CHECK(set.Wanted(demand,pages,10,100)==4); // a is on its way
  CHECK(set.Wanted(demand,pages,10,25)==-1); // and there is no room for a third
  set.reads.clear();
  set.maps[4]={fake(4),10,set.TakeSlot(),false};
  set.bytes=20;
  CHECK(set.Slot(3)==0);
  CHECK(set.Slot(4)==1);
  CHECK(set.Slot(0)==-1);
  CHECK(set.Wanted(demand,pages,10,20)==0);
  CHECK(set.Victim(demand,5)==4);
  CHECK(set.Victim(demand,2.1f)==-1); // too close to be worth a swap

  // C went, b moved, and a has new contents.
  TexturePages edited;
  edited.names={"l:b","s:a"};
  edited.hashes={2,7};
  std::vector<SDL_GPUTexture*> gone;
  const auto version=set.version;
  set.Remap(&pages,&edited,[&](SDL_GPUTexture* t) {gone.push_back(t);});
  CHECK(gone==std::vector{fake(4)});
  CHECK(set.Slot(1)==0);
  CHECK(set.Slot(3)==-1);
  CHECK(set.bytes==10);
  CHECK(set.version!=version);
  // Slot 0 is in use, so going round the table skips it.
  set.next=TextureSet::slots-1;
  CHECK(set.TakeSlot()==TextureSet::slots-1);
  CHECK(set.TakeSlot()==1);
}

namespace {
// A square picture in the texture folder for the length of one test. Its name is one
// that model import could have given it, so the caches in assets/mips apply to it.
struct Picture {
  std::string map="imported/"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+".png";
  std::vector<std::filesystem::path> files{ProjectRoot()/"assets"/"textures"/map};
  template<class Texel> Picture(int side,Texel texel) {
    std::vector<uint8_t> pixels;
    for(int i=0;i<side*side;++i) {
      const glm::ivec4 c=texel(i%side,i/side);
      for(int k=0;k<4;++k) pixels.push_back(uint8_t(c[k]));
    }
    std::filesystem::create_directories(files[0].parent_path());
    auto* surface=SDL_CreateSurfaceFrom(side,side,SDL_PIXELFORMAT_RGBA32,pixels.data(),4*side);
    const bool saved=surface && SDL_SavePNG(surface,files[0].string().c_str());
    SDL_DestroySurface(surface);
    REQUIRE(saved);
  }
  ~Picture() {
    std::error_code ec;
    for(const auto& file:files) std::filesystem::remove(file,ec);
  }
  void Cache(const std::string& suffix,const std::vector<uint8_t>& bytes) {
    files.push_back(ProjectRoot()/"assets"/"mips"/(map.substr(9)+suffix));
    std::filesystem::create_directories(files.back().parent_path());
    std::ofstream(files.back(),std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),bytes.size());
  }
};
// Linear colour as sRGB levels from 0 to 255.
glm::vec3 Level(glm::vec3 v) {
  for(int k=0;k<3;++k) v[k]=255*(v[k]<=.0031308f ? 12.92f*v[k] : 1.055f*std::pow(v[k],1/2.4f)-.055f);
  return v;
}
// One texel of a BC3 chain, from 0 to 255. The palette is mixed from the stored bytes and
// an sRGB format turns the result into light, so the bytes of a colour map are sRGB levels.
glm::vec3 Texel(const TextureDetail& chain,int x,int y,int mip=0) {
  const uint8_t* block=chain.blocks.data()+8;
  for(int i=0;i<mip;++i) block+=(chain.width>>i)*(chain.width>>i);
  block+=16*(y/4*(chain.width>>mip)/4+x/4);
  auto end=[&](int i) {
    const int v=block[2*i]|block[2*i+1]<<8,r=v>>11,g=(v>>5)&63,b=v&31;
    return glm::vec3((r<<3)|(r>>2),(g<<2)|(g>>4),(b<<3)|(b>>2));
  };
  const auto a=end(0),b=end(1);
  const glm::vec3 palette[]={a,b,(2.f*a+b)/3.f,(a+2.f*b)/3.f};
  return palette[(block[4+y%4]>>(2*(x%4)))&3];
}
float Largest(glm::vec3 v) {return std::max({std::abs(v.x),std::abs(v.y),std::abs(v.z)});}
}

TEST_CASE("Dark colours keep their level in the page and in the compressed detail") {
  // A column for each level from 0 to 60, with a row each for grey, red, green and blue.
  constexpr int side=TextureDetail::side;
  const auto source=[](int x,int y) {
    const int v=std::min(64*x/side,60),row=4*y/side;
    return glm::ivec4(row<2 ? v : 0,row%2==0 ? v : 0,row%3==0 ? v : 0,255);
  };
  const Picture picture(side,source);
  MaterialLibrary library;
  library.entries.emplace_back().baseMap=picture.map;
  const auto pages=library.Pages();
  REQUIRE(pages->names.size()==1);
  const auto chain=TextureDetail::Read(pages->names[0],false);
  REQUIRE(chain.width==side);
  float page=0,detail=0,hue=0;
  for(int y=side/8;y<side;y+=side/4) for(int x=side/128;x<61*side/64;x+=side/64) {
    const glm::vec3 level=glm::vec3(source(x,y));
    const auto small=Level(pages->Sample(0,(glm::vec2(x,y)+.5f)/float(side))),large=Texel(chain,x,y);
    page=std::max(page,Largest(small-level));
    detail=std::max(detail,Largest(large-level));
    if(y<side/4) for(auto c:{small,large})
      hue=std::max(hue,std::max({c.r,c.g,c.b})-std::min({c.r,c.g,c.b}));
  }
  CAPTURE(hue);
  CHECK(page<.1f);
  CHECK(detail<2);
  CHECK(hue<2);
}

TEST_CASE("A dark gradient keeps its steps") {
  // A night sky that goes from black to a blue of 60.
  constexpr int side=TextureDetail::side;
  const auto source=[](int x,int) {return glm::ivec4(20*x/side,36*x/side,61*x/side,255);};
  const Picture picture(side,source);
  MaterialLibrary library;
  library.entries.emplace_back().baseMap=picture.map;
  const auto pages=library.Pages();
  REQUIRE(pages->names.size()==1);
  const auto chain=TextureDetail::Read(pages->names[0],false);
  REQUIRE(chain.width==side);
  float error=0,step=0;
  std::vector<int> levels;
  for(int x=0;x<side;++x) {
    const auto large=Texel(chain,x,side/2);
    error=std::max(error,Largest(large-glm::vec3(source(x,0))));
    if(x) step=std::max(step,Largest(large-Texel(chain,x-1,side/2)));
  }
  for(int x=0;x<int(TexturePages::side);++x)
    levels.push_back(int(std::round(Level(pages->Sample(0,{(x+.5f)/TexturePages::side,.5f})).b)));
  levels.erase(std::unique(levels.begin(),levels.end()),levels.end());
  CHECK(error<3);
  CHECK(step<4);
  CHECK(levels.size()==61);
}

TEST_CASE("A page keeps the bytes of a picture of its own size") {
  // The same picture as colour and as data. Only sampling treats them differently.
  constexpr int side=TexturePages::side;
  const auto source=[](int x,int y) {return glm::ivec4(2*x,2*x+1,2*y,255-2*y);};
  const Picture picture(side,source);
  MaterialLibrary library;
  auto& surface=library.entries.emplace_back();
  surface.baseMap=surface.ormMap=picture.map;
  const auto pages=library.Pages();
  REQUIRE(pages->pixels.size()==2*side*side*4);
  bool same=true;
  for(int page=0;page<2;++page) for(int y=0;y<side;++y) for(int x=0;x<side;++x) for(int k=0;k<4;++k)
    same&=pages->pixels[4*((page*side+y)*side+x)+k]==source(x,y)[k];
  CHECK(same);
  const auto uv=[](int x,int y) {return (glm::vec2(x,y)+.5f)/float(side);};
  CHECK(Largest(Level(pages->Sample(0,uv(9,64)))-glm::vec3(18,19,128))<.01f);
  CHECK(Largest(255.f*pages->Sample(1,uv(9,64))-glm::vec3(18,19,128))<.01f);
}

TEST_CASE("One picture is averaged as light in a colour map and as numbers in a data map") {
  // Columns of 10 and 120. Half of their light is level 87, the mean of the numbers is 65.
  constexpr int side=TextureDetail::side;
  const Picture picture(side,[](int x,int) {return glm::ivec4(x%2 ? 120 : 10);});
  MaterialLibrary library;
  auto& surface=library.entries.emplace_back();
  surface.baseMap=surface.ormMap=picture.map;
  const auto pages=library.Pages();
  REQUIRE(pages->names==std::vector<std::string>{"s:"+picture.map,"l:"+picture.map});
  const auto stored=[&](int page) {
    const auto* p=pages->pixels.data()+page*pages->pixels.size()/2;
    return glm::ivec4(p[0],p[1],p[2],p[3]);
  };
  CHECK(stored(0)==glm::ivec4(87,87,87,65));
  CHECK(stored(1)==glm::ivec4(65));
  CHECK(Level(pages->Sample(0,{.5f,.5f})).g==doctest::Approx(87).epsilon(.001));
  CHECK(pages->Sample(1,{.5f,.5f}).g==doctest::Approx(65/255.f));
  const auto color=TextureDetail::Read("s:"+picture.map,false),data=TextureDetail::Read("l:"+picture.map,false);
  REQUIRE(color.width==side);
  REQUIRE(data.width==side);
  for(int mip=1;mip<int(TextureDetail::levels);++mip) {
    CHECK(Largest(Texel(color,1,1,mip)-87.f)<2);
    CHECK(Largest(Texel(data,1,1,mip)-65.f)<2);
  }
  bool alpha=true;
  for(size_t i=0;i<TextureDetail::bytes;i+=16) alpha&=!std::memcmp(&color.blocks[i],&data.blocks[i],8);
  CHECK(alpha);
}

TEST_CASE("Close dark colours share the hash of baked lighting but not the stored bytes") {
  // 20 and 21 are the same linear byte. The renderer must still see the edit.
  const auto load=[](int level) {
    const Picture picture(TexturePages::side,[=](int,int) {return glm::ivec4(level,level,level,255);});
    MaterialLibrary library;
    library.entries.emplace_back().baseMap=picture.map;
    return library.Pages();
  };
  const auto before=load(20),after=load(21);
  REQUIRE(before->names.size()==1);
  REQUIRE(after->names.size()==1);
  CHECK(before->hashes==after->hashes);
  CHECK(before->Content(0)!=after->Content(0));
}

TEST_CASE("Caches with linear colour bytes are left alone, those of data maps still count") {
  Picture picture(TexturePages::side,[](int,int) {return glm::ivec4(40);});
  const std::vector<uint8_t> page(TexturePages::side*TexturePages::side*4,200),chain(TextureDetail::bytes,200);
  for(auto kind:{".color",".linear"}) {
    picture.Cache(std::string(kind)+".v2.thumb",page);
    picture.Cache(std::string(kind)+".v1.bc3",chain);
  }
  MaterialLibrary library;
  auto& surface=library.entries.emplace_back();
  surface.baseMap=surface.ormMap=picture.map;
  const auto pages=library.Pages();
  REQUIRE(pages->names.size()==2);
  CHECK(Level(pages->Sample(0,{.5f,.5f})).g==doctest::Approx(40).epsilon(.001));
  CHECK(pages->Sample(1,{.5f,.5f}).g==doctest::Approx(200/255.f));
  CHECK((TextureDetail::Read("s:"+picture.map,false).blocks!=chain));
  CHECK((TextureDetail::Read("l:"+picture.map,false).blocks==chain));
}

TEST_CASE("Current caches are read, and a colour page brings the hash of its picture along") {
  Picture picture(TexturePages::side,[](int x,int y) {return glm::ivec4(x,y,40,255);});
  const auto load=[&] {
    MaterialLibrary library;
    library.entries.emplace_back().baseMap=picture.map;
    return library.Pages();
  };
  const auto made=load();
  REQUIRE(made->hashes.size()==1);
  const auto* hash=reinterpret_cast<const uint8_t*>(made->hashes.data());
  std::vector<uint8_t> page(hash,hash+sizeof(uint64_t));
  page.resize(page.size()+made->pixels.size(),200);
  const std::vector<uint8_t> chain(TextureDetail::bytes,200);
  picture.Cache(".color.v3.thumb",page);
  picture.Cache(".color.v2.bc3",chain);
  const auto cached=load();
  REQUIRE(cached->names.size()==1);
  CHECK(cached->pixels[0]==200);
  CHECK(cached->hashes==made->hashes);
  CHECK((TextureDetail::Read("s:"+picture.map,false).blocks==chain));
}

TEST_CASE("Baked lighting still finds the page hashes it was made with") {
  MaterialLibrary library;
  auto& slate=library.entries.emplace_back();
  slate.baseMap="slate_base.png";
  slate.normalMap="slate_normal.png";
  slate.ormMap="slate_orm.png";
  library.entries.emplace_back().geology=Geology::Granite;
  CHECK(library.Pages()->hashes==std::vector<uint64_t>{
    2239533989790342824u,13705865879338790046u,8762286884644359633u,
    1497303143638434175u,11976879603592576566u,7138388070841749881u});
}
