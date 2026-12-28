// BC3 block encoder. Normal X uses the independent 8-level alpha palette,
// Y uses green. Reconstruct positive Z in the shader.
namespace {
int Dot(glm::ivec3 a,glm::ivec3 b) {return a.x*b.x+a.y*b.y+a.z*b.z;}
// Two texels at opposite ends of the block, as RGB565 with the larger first.
std::array<uint16_t,2> FarthestEnds(const glm::ivec3 (&colors)[16]) {
  auto farthest=[&](glm::ivec3 v){
    int dist=-1;
    glm::ivec3 result{};
    for(auto p:colors) if(int d=Dot(p-v,p-v);d>dist){dist=d;result=p;}
    return result;
  };
  auto pack=[](glm::ivec3 p)->uint16_t {
    return uint16_t(((p.r*31+127)/255<<11)|((p.g*63+127)/255<<5)|((p.b*31+127)/255));
  };
  const auto a=farthest(colors[0]);
  const auto x=pack(a),y=pack(farthest(a));
  return {std::max(x,y),std::min(x,y)};
}

// Colour maps. The ends have only 32 levels of red and blue and 64 of green, so ends copied
// from the texels turn dark greys green or purple. The four colours of a block may lie closer.
struct ColorBlock {
  glm::ivec3 texels[16],sum{0};
  int square=0;
  struct Fit {
    uint16_t ends[2];
    uint32_t selectors=0;
    // Thirds of the first end in each texel: their sums, which give the error and better ends.
    int thirds=0,squares=0,error=0;
    glm::ivec3 mixed{0};
  };
  Fit Try(uint16_t x,uint16_t y) const {
    Fit f{{std::max(x,y),std::min(x,y)}};
    auto unpack=[](int v) {
      const int r=v>>11,g=(v>>5)&63,b=v&31;
      return glm::ivec3((r<<3)|(r>>2),(g<<2)|(g>>4),(b<<3)|(b>>2));
    };
    const auto a=unpack(f.ends[0]),b=unpack(f.ends[1]),axis=a-b;
    const int length=Dot(axis,axis),start=6*Dot(b,axis)-length;
    static constexpr uint32_t selector[]={1,3,2,0};
    for(int i=0;i<16;++i) {
      const int along=6*Dot(texels[i],axis)-start;
      const int w=(along>=2*length)+(along>=4*length)+(along>=6*length);
      f.selectors|=selector[w]<<(2*i);
      f.thirds+=w;
      f.squares+=w*w;
      f.mixed+=w*texels[i];
    }
    const int ab=3*f.thirds-f.squares,bb=144-6*f.thirds+f.squares;
    f.error=f.squares*Dot(a,a)+2*ab*Dot(a,b)+bb*Dot(b,b)-6*(Dot(a,f.mixed)+Dot(b,3*sum-f.mixed))+9*square;
    return f;
  }
  // For one colour, the pair of levels whose 2:1 mix comes closest. Chips round the mix of
  // distant ends differently, so close ends win a tie.
  Fit Flat() const {
    static const auto pairs=[] {
      std::array<std::array<glm::u8vec2,256>,2> t{};
      for(int bits=5;bits<7;++bits) for(int v=0;v<256;++v) {
        auto level=[&](int i) {return (i<<(8-bits))|(i>>(2*bits-8));};
        int best=std::numeric_limits<int>::max();
        for(int a=0;a<1<<bits;++a) for(int b=0;b<1<<bits;++b) {
          const int d=100*std::abs(2*level(a)+level(b)-3*v)+3*std::abs(level(a)-level(b));
          if(d<best) {best=d;t[bits-5][v]={a,b};}
        }
      }
      return t;
    }();
    const auto mean=(sum+8)/16;
    const auto r=pairs[0][mean.r],g=pairs[1][mean.g],b=pairs[0][mean.b];
    return Try(uint16_t(r.x<<11|g.x<<5|b.x),uint16_t(r.y<<11|g.y<<5|b.y));
  }
  // The ends that suit the chosen selectors best, by least squares.
  bool Improve(Fit& best) const {
    const int aa=best.squares,ab=3*best.thirds-aa,bb=144-6*best.thirds+aa,det=aa*bb-ab*ab;
    if(!det) return false;
    const glm::vec3 levels(31,63,31),scale=levels*(3.f/(255.f*float(det)));
    const glm::vec3 ac(best.mixed),bc(3*sum-best.mixed);
    auto pack=[&](glm::vec3 v) {
      const auto q=glm::ivec3(glm::clamp(v*scale,glm::vec3(0),levels)+.5f);
      return uint16_t(q.r<<11|q.g<<5|q.b);
    };
    const auto next=Try(pack(ac*float(bb)-bc*float(ab)),pack(bc*float(aa)-ac*float(ab)));
    if(next.error>=best.error) return false;
    best=next;
    return true;
  }
};

void CompressBlock(const uint8_t* data,int width,bool normal,bool color,uint8_t* dst) {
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
  const auto ends=FarthestEnds(colors);
  if(color) {
    ColorBlock block;
    for(int i=0;i<16;++i) {
      block.texels[i]=colors[i];
      block.sum+=colors[i];
      block.square+=Dot(colors[i],colors[i]);
    }
    auto best=block.Try(ends[0],ends[1]);
    // Only worth a try where one colour for all texels would be closer.
    if(9*(16*block.square-Dot(block.sum,block.sum))<16*best.error)
      if(auto flat=block.Flat();flat.error<best.error) best=flat;
    while(best.error && block.Improve(best)) {}
    std::memcpy(dst+8,best.ends,4);
    std::memcpy(dst+12,&best.selectors,4);
    return;
  }
  std::memcpy(dst+8,ends.data(),4);
  auto unpack=[](uint16_t v){return glm::ivec3((v>>11)*255/31,((v>>5)&63)*255/63,(v&31)*255/31);};
  auto a=unpack(ends[0]);
  auto b=unpack(ends[1]);
  glm::ivec3 palette[]={a,b,(2*a+b)/3,(a+2*b)/3};
  uint32_t selectors=0;
  for(int i=0;i<16;i++) {
    int best=200000;
    uint32_t choice=0;
    for(unsigned j=0;j<4;j++) {
      auto delta=palette[j]-colors[i];
      if(int d=Dot(delta,delta);d<best) {best=d;choice=j;}
    }
    selectors|=choice<<(2*i);
  }
  std::memcpy(dst+12,&selectors,4);
}

TextureDetail EncodeDetail(std::vector<uint8_t> pixels,const std::string& key,bool normal,unsigned width) {
  const bool color=IsColorPage(key);
  const auto& srgb=Srgb();
  TextureDetail result;
  result.width=width;
  result.blocks.resize(TextureDetail::ChainBytes(width));
  size_t cursor=0;
  for(unsigned w=width;w>=4;w/=2) {
    for(unsigned y=0;y<w;y+=4) for(unsigned x=0;x<w;x+=4) {
      CompressBlock(pixels.data()+4*(y*w+x),w,normal,color,result.blocks.data()+cursor);
      cursor+=16;
    }
    for(unsigned y=0;y<w/2;y++) for(unsigned x=0;x<w/2;x++) {
      auto* p=pixels.data()+8*(y*w+x);
      auto* q=pixels.data()+4*(y*w/2+x);
      for(int k=0;k<4;k++) q[k]=color && k<3 ?
        srgb.Byte((srgb.light[p[k]]+srgb.light[p[k+4]]+srgb.light[p[k+4*w]]+srgb.light[p[k+4*w+4]])/4) :
        uint8_t((p[k]+p[k+4]+p[k+4*w]+p[k+4*w+4]+2)/4);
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
  return ProjectRoot()/"assets"/"mips"/(key.substr(11)+(IsColorPage(key)?".color.v2":normal?".normal.v1":".linear.v1")+".bc3");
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
    if (IsColorPage(key)) ++colors;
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
    // Import caches always contain a 512 chain.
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
    return EncodeDetail(std::move(single.pixels),key,normal,width);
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
    if (!stbi_info_from_memory(reinterpret_cast<const stbi_uc*>(data.data()),int(data.size()),&w,&h,&channels) || w>2048 || h>2048) return {};
    width=64;
    while (width*2<=unsigned(std::max(w,h))) width*=2;
  }
  width=std::min(width,limit);
  if (width==side) return ReadSized(key,normal,side);
  try {
    TexturePages single;
    if (!LoadPage(single,key,int(width)) || single.pixels.size()!=size_t(width)*width*4) return {};
    return EncodeDetail(std::move(single.pixels),key,normal,width);
  } catch (const std::exception&) {return {};}
}
