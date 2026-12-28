// A single 512 px target for visible skeletal previews. Other views use CPU drawing.
SDL_GPUTexture* Gpu::PosePreview(int frame,const ModelAsset& asset,const std::vector<glm::mat4>& palette,
                                glm::mat4 vp,glm::mat4 normal,glm::vec4 tint)
{
  if (previewFailed_ || previewFrame_==frame || uploadFailed_ || asset.revision.empty()) return nullptr;
  auto* mesh=asset.Geometry();
  if (!mesh || !mesh->skin || palette.empty()) return nullptr;
  size_t bytes=mesh->vertices.size()*sizeof(Vertex)+mesh->indices.size()*4;
  if (bytes>6*1024*1024 || !memory.FitsOptional(16*1024*1024+bytes*4)) return nullptr;
  if (!previewPipeline_) {
    previewFailed_=true;
    if (!memory.Allow(2*1024*1024)) return nullptr;
    auto* vs=LoadShader("pose_preview",SDL_GPU_SHADERSTAGE_VERTEX,{.uniformBuffers=1});
    auto* fs=LoadShader("pose_preview",SDL_GPU_SHADERSTAGE_FRAGMENT,{});
    SDL_GPUVertexBufferDescription vb{};
    vb.pitch=sizeof(Vertex);
    vb.input_rate=SDL_GPU_VERTEXINPUTRATE_VERTEX;
    SDL_GPUVertexAttribute attrs[]={{0,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,0},
                                    {1,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,12}};
    SDL_GPUColorTargetDescription color{};
    color.format=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader=vs;info.fragment_shader=fs;
    info.vertex_input_state.vertex_buffer_descriptions=&vb;
    info.vertex_input_state.num_vertex_buffers=1;
    info.vertex_input_state.vertex_attributes=attrs;
    info.vertex_input_state.num_vertex_attributes=2;
    info.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.depth_stencil_state.enable_depth_test=true;
    info.depth_stencil_state.enable_depth_write=true;
    info.depth_stencil_state.compare_op=SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
    info.target_info.color_target_descriptions=&color;
    info.target_info.num_color_targets=1;
    info.target_info.has_depth_stencil_target=true;
    info.target_info.depth_stencil_format=DepthFormat();
    if (vs && fs) previewPipeline_=SDL_CreateGPUGraphicsPipeline(device_,&info);
    if (vs) SDL_ReleaseGPUShader(device_,vs);
    if (fs) SDL_ReleaseGPUShader(device_,fs);
    if (!previewPipeline_) return nullptr;
    SDL_GPUTextureCreateInfo tex{};
    tex.type=SDL_GPU_TEXTURETYPE_2D;
    tex.width=tex.height=512;
    tex.num_levels=tex.layer_count_or_depth=1;
    tex.format=color.format;
    tex.usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
    previewColor_=SDL_CreateGPUTexture(device_,&tex);
    tex.format=DepthFormat();
    tex.usage=SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    previewDepth_=SDL_CreateGPUTexture(device_,&tex);
    if (!previewColor_ || !previewDepth_) return nullptr;
    previewFailed_=false;
  }
  if (previewRevision_!=asset.revision) {
    DestroyMesh(previewMesh_);
    previewMesh_=PlaceSkin(LoadSkin(mesh->skin->source,mesh->skin->influences),mesh->indices);
    if (!previewMesh_.indexCount) {previewFailed_=true;return nullptr;}
    previewBoxes_=JointBoxes(*mesh->skin);
    previewRevision_=asset.revision;
  }
  if (!Bend(previewMesh_,*mesh->skin,previewBoxes_,palette) || !BendAll()) return nullptr;
  auto* cmd=SDL_AcquireGPUCommandBuffer(device_);
  if (!cmd) return nullptr;
  SDL_GPUColorTargetInfo color{};
  color.texture=previewColor_;
  color.load_op=SDL_GPU_LOADOP_CLEAR;
  color.store_op=SDL_GPU_STOREOP_STORE;
  SDL_GPUDepthStencilTargetInfo depth{};
  depth.texture=previewDepth_;
  depth.clear_depth=1;
  depth.load_op=SDL_GPU_LOADOP_CLEAR;
  depth.store_op=SDL_GPU_STOREOP_DONT_CARE;
  auto* pass=SDL_BeginGPURenderPass(cmd,&color,1,&depth);
  if (!pass) {SDL_CancelGPUCommandBuffer(cmd);return nullptr;}
  SDL_BindGPUGraphicsPipeline(pass,previewPipeline_);
  SDL_GPUBufferBinding vb{previewMesh_.vertexBuffer,0},ib{previewMesh_.indexBuffer,0};
  SDL_BindGPUVertexBuffers(pass,0,&vb,1);
  SDL_BindGPUIndexBuffer(pass,&ib,SDL_GPU_INDEXELEMENTSIZE_32BIT);
  struct Params {glm::mat4 vp,normal;glm::vec4 tint;} params{vp,normal,tint};
  SDL_PushGPUVertexUniformData(cmd,0,&params,sizeof(params));
  SDL_DrawGPUIndexedPrimitives(pass,previewMesh_.indexCount,1,previewMesh_.pageFirst,0,0);
  SDL_EndGPURenderPass(pass);
  if (!SDL_SubmitGPUCommandBuffer(cmd)) {uploadFailed_=true;return nullptr;}
  previewFrame_=frame;
  return previewColor_;
}
