// Included by App.cpp so Play and Edit measure the same frame boundaries.
namespace {
void DrawPerformanceOverlay(App& app,const FrameMeter& meter)
{
  const auto& io=ImGui::GetIO();
  const auto& r=app.viewRect;
  const float sx=std::max(io.DisplayFramebufferScale.x,.01f);
  const float sy=std::max(io.DisplayFramebufferScale.y,.01f);
  const float width=std::min(r.z/sx-16.f,ImGui::GetFontSize()*23.f);
  const float height=r.w/sy-16.f;
  if(width<150 || height<60) return;
  const bool play=app.CurrentMode()==Mode::Play;
  ImGui::SetNextWindowPos({(r.x+r.z)/sx-8,(r.y+r.w)/sy-8},ImGuiCond_Always,{1,1});
  ImGui::SetNextWindowSize({width,0});
  ImGui::SetNextWindowSizeConstraints({width,0},{width,height});
  ImGui::SetNextWindowBgAlpha(.88f);
  constexpr auto flags=ImGuiWindowFlags_NoInputs|ImGuiWindowFlags_NoDecoration|
      ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_AlwaysAutoResize|
      ImGuiWindowFlags_NoDocking|ImGuiWindowFlags_NoFocusOnAppearing;
  if(ImGui::Begin("##frameMeter",nullptr,flags)) {
    const auto& s=meter.report;
    const auto& m=s.mean;
    ImGui::TextDisabled("%s   %d x %d   F4   %d frames",play?"PLAY":"EDIT",int(r.z),int(r.w),s.count);
    if(!s.count) ImGui::TextUnformatted("Measuring...");
    else {
      const ImVec4 good{.48f,.90f,.75f,1},slow{1,.68f,.35f,1};
      ImGui::TextColored(m.frame<=FrameMeter::target?good:slow,"%.1f FPS    %.2f ms",1000.f/m.frame,m.frame);
      ImGui::SameLine();
      ImGui::TextDisabled("P95 %.1f ms",s.p95);
      const ImVec2 p=ImGui::GetCursorScreenPos();
      const float w=ImGui::GetContentRegionAvail().x, h=ImGui::GetFontSize()*3.f;
      auto* draw=ImGui::GetWindowDrawList();
      draw->AddRectFilled(p,{p.x+w,p.y+h},IM_COL32(0,0,0,110),3);
      // Fixed 0..66.7 ms scale. Long hitches stay visible in the peak number.
      for(int i=0;i<meter.count;++i) {
        const float ms=meter.Frame(i);
        const float x=p.x+w*(1.f-(meter.count-i-.5f)/FrameMeter::capacity);
        const float y=p.y+h*(1-std::min(1.f,ms/(2*FrameMeter::target)));
        draw->AddLine({x,p.y+h},{x,y},ImGui::GetColorU32(ms<=FrameMeter::target?good:slow),std::max(1.f,w/FrameMeter::capacity));
      }
      draw->AddLine({p.x,p.y+h*.5f},{p.x+w,p.y+h*.5f},IM_COL32(255,255,255,170));
      ImGui::Dummy({w,h});
      ImGui::Text("Over 33.3 ms  %d%%    Peak %.1f ms",int(100.f*s.late/s.count+.5f),s.worst);
      ImGui::Separator();
      ImGui::Text("CPU ms   Game %.2f   Tools %.2f",m.game,m.tools);
      ImGui::Text("Mesh sync %.2f    Render %.2f",m.sync,m.render);
      ImGui::Text("Acquire %.2f    Limiter %.2f",m.acquire,m.limiter);
      ImGui::TextDisabled("VSync %s",app.options.noVsync?"off":"on");
      ImGui::SameLine();
      if(app.fpsLimit) ImGui::TextDisabled("Cap %d FPS",app.fpsLimit);
      else ImGui::TextDisabled("No FPS cap");
      ImGui::Separator();
      const auto& stats=app.renderer.Stats();
      ImGui::Text("Draws %u    Shadow draws %u",stats.drawCalls,stats.shadowDrawCalls);
      ImGui::Text("Lights %u    Refined chunks %u",app.renderer.driven.stats.lamps,stats.refinedChunks);
      const auto& mem=app.gpu.memory;
      if(mem.Available() && mem.local.budget)
        ImGui::Text("Local GPU %.0f / %.0f MiB",double(mem.local.used)/MemoryBudget::MiB,double(mem.local.budget)/MemoryBudget::MiB);
      else ImGui::TextDisabled("GPU memory unavailable");
      ImGui::TextDisabled("Shift+F4   Reset measurements");
    }
  }
  ImGui::End();
}
} // namespace
