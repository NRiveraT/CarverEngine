def edit(p,pairs):
    t=open(p,encoding='utf-8',newline='').read(); nl='\r\n' if '\r\n' in t else '\n'
    for a,b in pairs:
        a=a.replace('\n',nl); b=b.replace('\n',nl)
        assert t.count(a)==1,(p,t.count(a),a); t=t.replace(a,b)
    open(p,'w',encoding='utf-8',newline='').write(t)
edit('AdaptiveTerrain.h',[
("|| Edited(cell) || Small(cell);","|| Edited(cell) || Small(cell) || Hidden(cell);"),
("  void AddSmall(const CaveSdf& sdf,ChunkKey key,float v)\n","""  // Cells that hide something from their corners. Same layout as `quarter`.
  std::bitset<qSide*qSide*qSide> hidden{};
  bool hasHidden=false;
  uint64_t hiddenReads=0, hiddenCells=0;
  bool Hidden(glm::ivec3 cell) const {return hasHidden && hidden[QIndex(cell)];}

  // The safety test for octree cells of Ju, Losasso, Schaefer and Warren 2002 (after Gerstner and Pajarola 2000): the middle
  // of an edge, a face or the cell may not lie on the other side than all corners of that edge, face or cell. A cell that
  // fails is split. The decision depends on the field at one place alone, so neighbouring chunks agree on it.
  void AddHidden(const CaveSdf& sdf,const std::vector<float>& coarse,ChunkKey key,float v)
  {
    constexpr int samples=kChunkCells+2, cells=kChunkCells+1;
    constexpr int half=2*(samples+2)-1; // half steps from sample -1 to sample `samples`
    static thread_local std::vector<signed char> known;
    known.assign(size_t(half)*half*half,0);
    const glm::ivec3 base=glm::ivec3(key.x,key.y,key.z)*kChunkCells-glm::ivec3(1);
    const auto at=[&](glm::ivec3 p) {return ((p.z+2)*half+p.y+2)*half+p.x+2;};
    const auto inside=[&](glm::ivec3 s) {return s.x>=0 && s.y>=0 && s.z>=0 && s.x<samples && s.y<samples && s.z<samples;};
    const auto corner=[&](glm::ivec3 s) {
      if (inside(s)) return coarse[(s.z*samples+s.y)*samples+s.x];
      ++hiddenReads;
      return sdf.Eval(glm::vec3(base+s)*v);
    };
    const auto open=[&](glm::ivec3 p) {
      auto& k=known[at(p)];
      if (!k) { ++hiddenReads; k=sdf.Eval(glm::vec3(base*2+p)*(v*.5f))<0 ? 1 : 2; }
      return k==1;
    };
    const auto hides=[&](glm::ivec3 c) {
      bool o[8];
      float least=1e9f;
      int count=0;
      for (int i=0;i<8;++i) {
        const float d=corner(c+glm::ivec3(i&1,i>>1&1,i>>2));
        o[i]=d<0;
        count+=o[i];
        least=std::min(least,std::abs(d));
      }
      if (least>v) return false;
      const auto p=c*2;
      for (int a=0;a<3;++a) { // edges, then faces across this axis
        const int b=1<<(a+1)%3, d=1<<(a+2)%3, e=1<<a;
        for (int k=0;k<4;++k) {
          const int i=(k&1 ? b : 0)|(k&2 ? d : 0);
          if (o[i]!=o[i|e]) continue;
          glm::ivec3 q=p+2*glm::ivec3(i&1,i>>1&1,i>>2);
          q[a]+=1;
          if (open(q)!=o[i]) return true;
        }
        for (int side=0;side<2;++side) {
          const int i=side ? e : 0;
          if (o[i]!=o[i|b] || o[i]!=o[i|d] || o[i]!=o[i|b|d]) continue;
          glm::ivec3 q=p+glm::ivec3(1);
          q[a]=p[a]+2*side;
          if (open(q)!=o[i]) return true;
        }
      }
      return (count==0 || count==8) && open(p+glm::ivec3(1))!=o[0];
    };
    const auto mark=[&](glm::ivec3 c) {
      if (!hides(c) || !sdf.Drawn(glm::vec3(base*2+c*2+glm::ivec3(1))*(v*.5f))) return false;
      hidden.set(QIndex(c));
      ++hiddenCells;
      return true;
    };
    for (int z=0;z<cells;++z) for (int y=0;y<cells;++y) for (int x=0;x<cells;++x) if (mark({x,y,z})) hasHidden=active=true;
    if (!hasHidden) return;
    // A split cell at the rim asks its neighbours outside, too.
    for (int z=-1;z<=cells;++z) for (int y=-1;y<=cells;++y) for (int x=-1;x<=cells;++x) {
      const glm::ivec3 c(x,y,z);
      if (x>=0 && y>=0 && z>=0 && x<cells && y<cells && z<cells) continue;
      bool beside=false;
      for (int k=-1;k<2;++k) for (int j=-1;j<2;++j) for (int i=-1;i<2;++i) {
        const auto n=c+glm::ivec3(i,j,k);
        if (n.x>=0 && n.y>=0 && n.z>=0 && n.x<cells && n.y<cells && n.z<cells) beside|=Hidden(n);
      }
      if (beside) mark(c);
    }
  }

  void AddSmall(const CaveSdf& sdf,ChunkKey key,float v)
"""),
])
edit('CaveMesh.cpp',[
("  const terrain_detail::BrickMask detail(","  terrain_detail::BrickMask detail("),
("  const float surfaceStep=detail.quarterActive ? .25f*v : detail.active ? .5f*v : v;\n",""),
("  bool anyOpen = false, anyRock = false;\n","""  static const bool topo=std::getenv("CL_TOPO")!=nullptr;
  if (topo && allowRefinement && TurnMesher()) {
    const auto h0=Clock::now();
    detail.AddHidden(sdf,d,key,v);
    if (std::getenv("CL_TURNS")) std::printf("hidden %d %d %d: %llu cells, %llu reads, base %llu reads, %.1f ms of %.1f\\n",key.x,key.y,key.z,(unsigned long long)detail.hiddenCells,(unsigned long long)detail.hiddenReads,(unsigned long long)evaluated,Ms(h0,Clock::now()),Ms(t0,h0));
  }
  const float surfaceStep=detail.quarterActive ? .25f*v : detail.active ? .5f*v : v;
  bool anyOpen = false, anyRock = false;
"""),
])
