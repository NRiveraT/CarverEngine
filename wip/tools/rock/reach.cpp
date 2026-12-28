// reach.exe level.carver.json... : builds every chunk of a level on this thread and counts field reads beyond the box a chunk may read
#include <carver/CaveMesh.h>
#include <carver/Layout.h>
#include <carver/Near.h>
#include <carver/Sdf.h>
#include <cstdio>
#include <string>
using namespace cave; using namespace cave::carver;
int main(int argc,char** argv) {
  for (int a=1;a<argc;++a) {
    Layout l; std::string error;
    if (!LoadLayout(argv[a],l,&error)) {std::printf("%s: %s\n",argv[a],error.c_str()); continue;}
    CaveMesher m; m.Update(l);
    CaveSdf sdf(l);
    size_t chunks=0, over=0; unsigned long long most=0, sum=0; ChunkKey at{};
    for (const auto& [k,c]:m.Chunks()) {
      if (chunks>=400) break;
      Near::outside=0;
      BuildChunk(sdf,l.params,k,nullptr,false,true,true);
      ++chunks; over+=Near::outside>0; sum+=Near::outside;
      if (Near::outside>most) {most=Near::outside; at=k;}
    }
    std::string name=argv[a]; name=name.substr(name.find_last_of("/\\")+1);
    std::printf("%-34s %4zu chunks, %4zu read beyond the box, %llu reads, most %llu in %d %d %d\n",name.c_str(),chunks,over,sum,most,at.x,at.y,at.z);
  }
}
