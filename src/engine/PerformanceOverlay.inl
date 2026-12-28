// Included by App.cpp so Play and Edit measure the same frame boundaries.
namespace {
void DrawPassOverlay(const GpuTimers& timers,const GpuPassMeter::Summary& gpu,ImVec2 anchor,
                     float width,float height,ImGuiWindowFlags flags)
{
  const float font=ImGui::GetFontSize();
  if(width<font*14 || height<font*3) return;
  ImGui::SetNextWindowPos(anchor,ImGuiCond_Always,{1,1});
  ImGui::SetNextWindowSizeConstraints({width,0},{width,height});
  ImGui::SetNextWindowBgAlpha(.9f);
  if (ImGui::Begin("##gpuPassMeter",nullptr,flags)) {
    if (!gpu.frames || !timers.Latest().count) {
      ImGui::TextWrapped("GPU   %s",timers.Status());
    } else {
      const float w=ImGui::GetContentRegionAvail().x;
      const float left=ImGui::GetCursorPosX();
      const float avg=left+w-font*4.1f, peak=left+w;
      auto number=[](float end,const char* text) {
        ImGui::SameLine(end-ImGui::CalcTextSize(text).x);
        ImGui::TextUnformatted(text);
      };
      ImGui::TextDisabled("GPU ms   %u frames",gpu.frames);
      number(avg,"Mean");
      number(peak,"Peak");
      ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{0,2});
      auto row=[&](const GpuPassMeter::Cost& cost,bool total) {
        const auto p=ImGui::GetCursorScreenPos();
        const float share=cost.mean/std::max(.001f,gpu.total.mean);
        if (!total) ImGui::GetWindowDrawList()->AddRectFilled(p,
          {p.x+w*std::min(share,1.f),p.y+font},IM_COL32(54,164,174,90),2);
        if (total) ImGui::PushStyleColor(ImGuiCol_Text,cost.mean>FrameMeter::target ?
            ImVec4(1,.68f,.35f,1) : ImVec4(.48f,.9f,.75f,1));
        ImGui::TextUnformatted(cost.label);
        char buffer[32];
        std::snprintf(buffer,sizeof(buffer),"%.2f",cost.mean);
        number(avg,buffer);
        std::snprintf(buffer,sizeof(buffer),"%.2f",cost.peak);
        number(peak,buffer);
        if (total) ImGui::PopStyleColor();
      };
      row(gpu.total,true);
      ImGui::Separator();
      const int room=std::max(0,int((height-ImGui::GetCursorPosY()-ImGui::GetStyle().WindowPadding.y)/
                                     ImGui::GetTextLineHeightWithSpacing()));
      const int rows=room<int(gpu.rows) ? std::max(0,room-1) : int(gpu.rows);
      for (int i=0;i<rows;++i) row(gpu.passes[i],false);
      if (rows<int(gpu.rows)) ImGui::TextDisabled("+ %u more passes",gpu.rows-rows);
      ImGui::PopStyleVar();
    }
  }
  ImGui::End();
}

void DrawPerformanceOverlay(App& app,const FrameMeter& meter,const GpuPassMeter::Summary& gpu)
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
  float cpuHeight=0;
  if(ImGui::Begin("##frameMeter",nullptr,flags)) {
    cpuHeight=ImGui::GetWindowHeight();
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
      if (stats.fsr) ImGui::Text("FSR 1 input   %d x %d",stats.renderSize.x,stats.renderSize.y);
      if (stats.upscaleWarning || stats.screenFogWarning) {
        ImGui::PushStyleColor(ImGuiCol_Text,slow);
        if (stats.upscaleWarning) ImGui::TextWrapped("%s",stats.upscaleWarning);
        if (stats.screenFogWarning) ImGui::TextWrapped("%s",stats.screenFogWarning);
        ImGui::PopStyleColor();
      }
      ImGui::Text("Draws %u    Shadow draws %u",stats.drawCalls,stats.shadowDrawCalls);
      const auto& lighting=app.renderer.driven.stats;
      ImGui::Text("Lights %u    Refined chunks %u%s",lighting.lamps,stats.refinedChunks,
                  stats.probeLitBatches ? "    Probe Lit" : "");
      if (stats.filteredDraws && app.renderer.driven.stats.cameraActive)
        ImGui::TextColored(slow,"%u draws filter lamp shadows again",stats.filteredDraws);
      if (lighting.overBudget) ImGui::TextColored(slow,"Too many lights. %u weaker ones are off.",lighting.overBudget);
      if (app.renderer.lightDistances.lightEnd>0 || app.renderer.lightDistances.shadowEnd>0)
        ImGui::Text("Culled %u lights   %u shadows only",lighting.distanceCulled,lighting.shadowsCulled);
      if (!app.renderer.fogDispatched) ImGui::TextDisabled("Volumetric fog off");
      else if (app.renderer.screenFogActive)
        ImGui::Text("Screen fog   %d x %d rays",stats.screenRays.x,stats.screenRays.y);
      else ImGui::Text("Froxel fog   120 x 68 x 64");
      const auto& mem=app.gpu.memory;
      if(mem.Available() && mem.local.budget)
        ImGui::Text("Local GPU %.0f / %.0f MiB",double(mem.local.used)/MemoryBudget::MiB,double(mem.local.budget)/MemoryBudget::MiB);
      else ImGui::TextDisabled("GPU memory unavailable");
      ImGui::TextDisabled("Shift+F4   Reset measurements");
    }
  }
  ImGui::End();
  // Keep the expensive passes in view on small editor layouts. No input
  // capture or scrolling is required to read either set of measurements.
  const float panel=std::min(width,ImGui::GetFontSize()*20.f);
  const float available=r.z/sx-16.f;
  const bool beside=available>=width+panel+6;
  const ImVec2 end{(r.x+r.z)/sx-8,(r.y+r.w)/sy-8};
  DrawPassOverlay(app.renderer.gpuTimers,gpu,
      {end.x-(beside?width+6:0),end.y-(beside?0:cpuHeight+6)},
      panel,beside?height:height-cpuHeight-6,flags);
}
} // namespace
