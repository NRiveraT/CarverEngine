#include <doctest/doctest.h>
#include <engine/scene/TextureDetail.h>
#include <engine/Paths.h>
#include <filesystem>
#include <engine/gpu/RenderQuality.h>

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
