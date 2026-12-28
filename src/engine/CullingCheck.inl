// Included by App.cpp. --check-culling shows that the depth test of the GPU culling leaves
// out only what nobody can see.
namespace {
struct PictureDifference {
  bool read=false;
  unsigned pixels=0,most=0;
};
PictureDifference ComparePictures(const std::string& a,const std::string& b)
{
  PictureDifference out;
  SDL_Surface* first=SDL_LoadBMP(a.c_str());
  SDL_Surface* second=SDL_LoadBMP(b.c_str());
  if (first && second && first->w==second->w && first->h==second->h && first->format==second->format) {
    out.read=true;
    const int size=SDL_BYTESPERPIXEL(first->format);
    for (int y=0;y<first->h;++y) {
      const auto* p=static_cast<const uint8_t*>(first->pixels)+y*first->pitch;
      const auto* q=static_cast<const uint8_t*>(second->pixels)+y*second->pitch;
      for (int x=0;x<first->w;++x,p+=size,q+=size) {
        unsigned most=0;
        for (int k=0;k<size;++k) most=std::max(most,unsigned(std::abs(p[k]-q[k])));
        out.pixels+=most>0;
        out.most=std::max(out.most,most);
      }
    }
  }
  SDL_DestroySurface(first);
  SDL_DestroySurface(second);
  return out;
}
}

// Freezes the view and looks from another place: what the frozen camera could not see must
// stay out. Then draws one frame twice without the depth test, which shows that frames can be
// equal, and with it, which must change nothing. Two-phase depth starts from what the frame
// before saw, so it gets one from the other place first. The last frame is the ordinary one.
bool App::CheckCulling(const std::function<void(const Camera&)>& draw)
{
  const std::string& path=options.screenshotPath;
  const std::string all=path+".all.bmp",again=path+".again.bmp",frozen=path+".frozen.bmp",late=path+".late.bmp";
  auto& mode=renderer.driven.options;
  const auto normal=mode;
  const auto shoot=[&](const std::string& file,bool hiz,const Camera& from) {
    mode.hiz=hiz;
    renderer.RequestCapture(file);
    draw(from);
    return renderer.driven.stats;
  };
  renderer.quality.antialias=0; // its history would mix the frames
  renderer.stillAt=SDL_GetTicks();
  mode.clusterView=mode.freezeClusters=true;
  const auto held=shoot(frozen,true,camera);
  Camera away=camera;
  away.position+=6.f*camera.Right()-3.f*camera.Forward()+4.f*camera.Up();
  away.yawDeg+=35;
  const auto moved=shoot(frozen,true,away);
  mode=normal;
  shoot(all,false,camera);
  shoot(again,false,camera);
  mode.twoPhase=true;
  shoot(late,true,away);
  const auto phased=shoot(late,true,camera);
  mode=normal;
  const auto tested=shoot(path,true,camera);
  renderer.stillAt.reset();
  if (renderer.SubmissionFailed()) return false;

  const auto noise=ComparePictures(all,again),lost=ComparePictures(all,path),lostLate=ComparePictures(all,late);
  SDL_Log("Culling check: %u of %u objects and %u of %u clusters in view are hidden and left out",
          tested.inView.objects-tested.kept.objects,tested.inView.objects,
          tested.inView.clusters-tested.kept.clusters,tested.inView.clusters);
  SDL_Log("Culling check: leaving them out changes %u pixels, by at most %u. Two equal frames differ in %u",
          lost.pixels,lost.most,noise.pixels);
  SDL_Log("Culling check: two-phase depth after a frame from another place draws %u clusters and changes %u pixels",
          phased.kept.clusters,lostLate.pixels);
  SDL_Log("Culling check: the frozen view draws %u clusters, and %u seen from another place",held.kept.clusters,moved.kept.clusters);
  const char* problem=nullptr;
  if (!tested.counted || !tested.hiz) problem="The GPU did not test depth.";
  else if (!phased.twoPhase) problem="Two-phase depth did not run.";
  else if (!noise.read || !lost.read || !lostLate.read) problem="The pictures could not be read.";
  else if (noise.pixels) problem="Two equal frames differ, so this view proves nothing.";
  else if (lost.pixels) problem="Something visible is missing.";
  else if (lostLate.pixels) problem="Something visible is missing in two-phase depth.";
  else if (tested.kept.objects>=tested.inView.objects) problem="No hidden object was left out. Choose a view with something behind a wall.";
  else if (!moved.hiz || held.kept.clusters!=tested.kept.clusters || moved.kept.clusters!=held.kept.clusters)
    problem="The frozen view does not keep what its camera saw.";
  SDL_Log("Culling check %s%s",problem ? "failed. " : "passed",problem ? problem : "");
  if (problem) return false;
  std::error_code ignored;
  std::filesystem::remove(all,ignored);
  std::filesystem::remove(again,ignored);
  std::filesystem::remove(late,ignored);
  return true;
}
