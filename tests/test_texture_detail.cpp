#include <doctest/doctest.h>
#include <engine/scene/TextureDetail.h>
#include <engine/Paths.h>
#include <filesystem>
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
  DetailPool pool;
  pool.targetSide=1024;
  pool.Limit(6);
  TextureDemand demand;
  demand.Add(0,false,10);
  demand.Add(1,true,9);
  demand.Add(3,false,8);
  CHECK(pool.Next(demand,&pages).second==4);
  pool.pages[4]=0;
  CHECK(pool.Next(demand,&pages).second==0);
  pool.pages[0]=3;
  CHECK(pool.Next(demand,&pages).second==5);
  pool.Limit(4);
  CHECK(pool.Next(demand,&pages).first==-1);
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
