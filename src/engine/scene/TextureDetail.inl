// BC3 block encoder. Normal X uses the independent 8-level alpha palette,
// Y uses green. Reconstruct positive Z in the shader.
namespace {
void CompressBlock(const uint8_t* data,int width,bool normal,uint8_t* dst) {
  int lo=255,hi=0;
  glm::ivec3 colors[16];
  int alpha[16];
  for(int i=0;i<16;i++) {
    auto p=data+4*((i/4)*width+i%4);
    colors[i]=normal ? glm::ivec3(0,p[1],0) : glm::ivec3(p[0],p[1],p[2]);
    alpha[i]=normal?p[0]:p[3];
    lo=std::min(lo,alpha[i]);hi=std::max(hi,alpha[i]);
  }
  uint64_t bits=hi|(lo<<8);
  for(int i=0;i<16 && hi!=lo;i++) {
    int t=((hi-alpha[i])*7+(hi-lo)/2)/(hi-lo);
    bits|=uint64_t(t==0?0:t==7?1:t+1)<<(16+3*i);
  }
  std::memcpy(dst,&bits,8);
  auto dot=[](glm::ivec3 a,glm::ivec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;};
  auto farthest=[&](glm::ivec3 v){
    int dist=-1;
    glm::ivec3 result{};
    for(auto p:colors) if(int d=dot(p-v,p-v);d>dist){dist=d;result=p;}
    return result;
  };
  auto pack=[](glm::ivec3 p)->uint16_t {
    return uint16_t(((p.r*31+127)/255<<11)|((p.g*63+127)/255<<5)|((p.b*31+127)/255));
  };
  auto unpack=[](uint16_t v){return glm::ivec3((v>>11)*255/31,((v>>5)&63)*255/63,(v&31)*255/31);};
  auto a=farthest(colors[0]);
  uint16_t ends[]={pack(a),pack(farthest(a))};
  if(ends[0]<ends[1]) std::swap(ends[0],ends[1]);
  std::memcpy(dst+8,ends,4);
  a=unpack(ends[0]);
  auto b=unpack(ends[1]);
  glm::ivec3 palette[]={a,b,(2*a+b)/3,(a+2*b)/3};
  uint32_t selectors=0;
  for(int i=0;i<16;i++) {
    int best=200000;
    uint32_t choice=0;
    for(unsigned j=0;j<4;j++) {
      auto delta=palette[j]-colors[i];
      if(int d=dot(delta,delta);d<best) {best=d;choice=j;}
    }
    selectors|=choice<<(2*i);
  }
  std::memcpy(dst+12,&selectors,4);
}

TextureDetail EncodeDetail(std::vector<uint8_t> pixels,bool normal,unsigned width) {
  TextureDetail result;
  result.width=width;
  result.blocks.resize(TextureDetail::ChainBytes(width));
  size_t cursor=0;
  for(unsigned w=width;w>=4;w/=2) {
    for(unsigned y=0;y<w;y+=4) for(unsigned x=0;x<w;x+=4) {
      CompressBlock(pixels.data()+4*(y*w+x),w,normal,result.blocks.data()+cursor);
      cursor+=16;
    }
    for(unsigned y=0;y<w/2;y++) for(unsigned x=0;x<w/2;x++) {
      auto* p=pixels.data()+8*(y*w+x);
      auto* q=pixels.data()+4*(y*w/2+x);
      for(int k=0;k<4;k++) q[k]=uint8_t((p[k]+p[k+4]+p[k+4*w]+p[k+4*w+4]+2)/4);
      if (normal) {
        glm::vec3 n=glm::vec3(q[0],q[1],q[2])-127.5f;
        if (glm::dot(n,n)>1.f) {
          n=glm::normalize(n)*127.5f+127.5f;
          for(int k=0;k<3;k++) q[k]=uint8_t(glm::clamp(n[k]+.5f,0.f,255.f));
        }
      }
    }
  }
  return result;
}

std::filesystem::path DetailPath(const std::string& key,bool normal) {
  if (key.size()>52 || key.size()<8 || key.substr(2,9)!="imported/" ||
      key.find_first_not_of("0123456789",11)!=key.size()-4 ||
      !(key.ends_with(".png") || key.ends_with(".jpg"))) return {};
  return ProjectRoot()/"assets"/"mips"/(key.substr(11)+(normal?".normal":key[0]=='s'?".color":".linear")+".v1.bc3");
}
}
bool TextureDetail::FineEligible(const MaterialLibrary& materials,const TexturePages& pages,int requested) {
  if (requested!=int(slots) || pages.names.empty() || pages.names.size()>fineSlots ||
      pages.overflow || !pages.errors.empty()) return false;
  // Generated geology and imported mip caches are 512-only. Do not promote
  // an entire mixed set or sacrifice the regular pool's eviction capacity.
  size_t colors=0;
  for (const auto& key:pages.names) {
    if (key.size()<=2 || key.compare(2,8,"builtin/")==0 || key.compare(2,9,"imported/")==0) return false;
    if (key.starts_with("s:")) ++colors;
  }
  if (colors>fineSlots-linearSlots || pages.names.size()-colors>linearSlots) return false;
  return materials.TerrainCoat(materials.rock,pages).params.emission.w<0 ||
         materials.ResolveCliff(pages).surface.params.emission.w<0;
}

TextureDetail TextureDetail::Read(const std::string& key,bool normal) {
  return ReadSized(key,normal,side);
}
TextureDetail TextureDetail::ReadSized(const std::string& key,bool normal,unsigned width) {
  if (!Bytes(width) || key.size()<=2) return {};
  try {
    // Version 1 import caches always contain a 512 chain.
    if (auto path=DetailPath(key,normal); width==side && !path.empty()) {
      std::ifstream file(path,std::ios::binary|std::ios::ate);
      if (file && file.tellg()==std::streamoff(bytes)) {
        TextureDetail result;
        result.width=side;
        result.blocks.resize(bytes);
        if (file.seekg(0).read(reinterpret_cast<char*>(result.blocks.data()),bytes)) return result;
      }
    }
    TexturePages single;
    if (!LoadPage(single,key,int(width)) || single.pixels.size()!=size_t(width)*width*4) return {};
    return EncodeDetail(std::move(single.pixels),normal,width);
  } catch (const std::exception&) {return {};}
}

TextureDetail TextureDetail::ReadNative(const std::string& key,bool normal,unsigned limit) {
  if (key.size()<=2) return {};
  unsigned width=side;
  // Generated pages have no picture. They keep the regular size.
  if (key.compare(2,8,"builtin/")!=0) {
    int w=0,h=0,channels=0;
    std::ifstream file(ProjectRoot()/"assets"/"textures"/std::filesystem::path(key.substr(2)),std::ios::binary);
    const std::vector<char> data{std::istreambuf_iterator<char>(file),{}};
    if (!stbi_info_from_memory(reinterpret_cast<const stbi_uc*>(data.data()),int(data.size()),&w,&h,&channels)) return {};
    width=64;
    while (width*2<=unsigned(std::max(w,h))) width*=2;
  }
  width=std::min(width,limit);
  if (width==side) return ReadSized(key,normal,side);
  try {
    TexturePages single;
    if (!LoadPage(single,key,int(width)) || single.pixels.size()!=size_t(width)*width*4) return {};
    return EncodeDetail(std::move(single.pixels),normal,width);
  } catch (const std::exception&) {return {};}
}
