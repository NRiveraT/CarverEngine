def edit(p,pairs):
    t=open(p,encoding='utf-8',newline='').read(); nl='\r\n' if '\r\n' in t else '\n'
    for a,b in pairs:
        a=a.replace('\n',nl); b=b.replace('\n',nl)
        assert t.count(a)==1,(p,t.count(a),a); t=t.replace(a,b)
    open(p,'w',encoding='utf-8',newline='').write(t)
edit('Turns.h',[
("  template <class Pieces>\n  static TurnStats Run(const CaveSdf& sdf, MeshData& mesh, std::vector<unsigned char>& locks, float v,\n                       const std::vector<unsigned char>& drawn, const std::vector<float>& cell, const Pieces& pieces)\n  {\n",
 """  // The grid cell a point stands for, and the side of it that is open.
  struct Cell { glm::vec3 low; float side; glm::vec3 open; };

  template <class Pieces>
  static void Place(const CaveSdf& sdf, MeshData& mesh, std::vector<unsigned char>& locks, float v,
                    const std::vector<unsigned char>& drawn, const std::vector<Cell>& cells, const Pieces& pieces)
  {
"""),
("""        static const float slack=Env("CL_CELL",-1);
        if (slack>=0) {
          const auto lo=glm::floor(x.position/cell[i])*cell[i];
          turns.cell_=Aabb{lo,lo+glm::vec3(cell[i])}.Inflated(slack*cell[i]);
        }
""","""        static const float slack=Env("CL_CELL",0);
        turns.cell_=Aabb{cells[i].low,cells[i].low+glm::vec3(cells[i].side)}.Inflated(slack*cells[i].side);
        turns.open_=cells[i].open;
"""),
("""        if (Stage()>1) turns.Aside(x);
      }
    });
""","""        if (Stage()>1) turns.Aside(x);
      }
    });
  }

  template <class Pieces>
  static TurnStats Run(const CaveSdf& sdf, MeshData& mesh, std::vector<unsigned char>& locks, float v,
                       const std::vector<unsigned char>& drawn, const Pieces& pieces)
  {
"""),
("        if (glm::dot(g,g)>1e-4f && cell_.Contains(s.p)) { x.position=s.p; x.normal=-glm::normalize(g); return; }",
 "        if (glm::dot(g,g)>1e-4f && Mine(s.p,-g)) { x.position=s.p; x.normal=-glm::normalize(g); return; }"),
("    if (Settle(s,.75f*v_) && cell_.Contains(s.p)) { x.position=s.p; x.normal=s.n; }",
 """    if (Settle(s,.75f*v_) && Mine(s.p,s.n)) { x.position=s.p; x.normal=s.n; return; }
    ++stats_.lost;
    if (glm::dot(x.normal,open_)<=0) x.normal=open_;"""),
("      if (!Settle(s,2*reach) || !cell_.Contains(s.p)) return;","      if (!Settle(s,2*reach) || !Mine(s.p,s.n)) return;"),
("  Aabb cell_{glm::vec3(-1e9f),glm::vec3(1e9f)}; // of the grid point that moves\n",
 "  Aabb cell_{glm::vec3(-1e9f),glm::vec3(1e9f)}; // of the grid point that moves\n  glm::vec3 open_{0};\n"),
("  // Grid points move onto the surface along",
 """  // A grid point stands for the surface in its own cell, seen from the open side. Then the triangles around it keep their
  // order (Ju and Udeshi 2006), and the two sides of a thin plate cannot change places.
  bool Mine(const glm::vec3& p, const glm::vec3& n) const { return cell_.Contains(p) && glm::dot(n,open_)>0; }

  // Grid points move onto the surface along"""),
])
edit('CaveMesh.cpp',[
("  std::vector<float> cellSide;\n","  std::vector<Turns::Cell> cells;\n"),
("    cellSide.push_back(step);\n","""    if (turn) {
      glm::vec3 open(0);
      for (const auto& e:kEdge) if ((cd[e[0]]<0)!=(cd[e[1]]<0)) {
        const auto d=glm::vec3(kCorner[e[1]][0]-kCorner[e[0]][0],kCorner[e[1]][1]-kCorner[e[0]][1],kCorner[e[1]][2]-kCorner[e[0]][2]);
        open+=cd[e[1]]<0 ? d : -d;
      }
      cells.push_back({cellMin,step,glm::dot(open,open)>0 ? glm::normalize(open) : mesh.vertices.back().normal});
    }
"""),
("  const bool exterior = sdf.Terrain() != nullptr;\n  auto emitFace","""  // The points move first: a quad is cut along the diagonal that suits where they end up.
  std::vector<unsigned char> drawn;
  if (turn) {
    if (nearOnly && !std::getenv("CL_NOBLOCKS")) sdf.Divide(near, 4.f*v, std::max(4.f*v, params.materialTransition));
    turn=Turns::Any(sdf,mesh,drawn);
    if (turn) Turns::Place(sdf,mesh,sculptLocks,v,drawn,cells,pieces);
  }
  const bool exterior = sdf.Terrain() != nullptr;
  auto emitFace"""),
("      if (glm::cross(b-a,c-a)==glm::vec3(0)) return;\n","      if (turn ? a==b || b==c || c==a : glm::cross(b-a,c-a)==glm::vec3(0)) return;\n"),
("""  std::vector<unsigned char> drawn;
  // Everything from here on reads beside the surface.
  if (nearOnly && !std::getenv("CL_NOBLOCKS")) sdf.Divide(near, 4.f*v, std::max(4.f*v, params.materialTransition));
  turn = turn && Turns::Any(sdf,mesh,drawn);
""","""  // Everything from here on reads beside the surface.
  if (!turn && nearOnly && !std::getenv("CL_NOBLOCKS")) sdf.Divide(near, 4.f*v, std::max(4.f*v, params.materialTransition));
"""),
("Turns::Run(sdf,mesh,sculptLocks,v,drawn,cellSide,pieces)","Turns::Run(sdf,mesh,sculptLocks,v,drawn,pieces)"),
])
