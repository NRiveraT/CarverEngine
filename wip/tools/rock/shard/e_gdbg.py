def edit(p,pairs):
    t=open(p,encoding='utf-8',newline='').read(); nl='\r\n' if '\r\n' in t else '\n'
    for a,b in pairs:
        a=a.replace('\n',nl); b=b.replace('\n',nl)
        assert t.count(a)==1,(p,t.count(a),a); t=t.replace(a,b)
    open(p,'w',encoding='utf-8',newline='').write(t)
edit('Turns.h',[
("    const auto wide=sdf_.Gradient(x.position,.5f*v_);\n","""    bool say=false;
    static const char* w=std::getenv("CL_GROUND"); if (w) { glm::vec3 q; float r; std::sscanf(w,"%f,%f,%f,%f",&q.x,&q.y,&q.z,&r); say=glm::distance(q,x.position)<r; }
    const auto wide=sdf_.Gradient(x.position,.5f*v_);
    if (say) std::printf("point %.3f %.3f %.3f cell %.2f %.2f %.2f open %.2f %.2f %.2f, value %.4f, wide %.2f %.2f %.2f\\n",x.position.x,x.position.y,x.position.z,cell_.min.x,cell_.min.y,cell_.min.z,open_.x,open_.y,open_.z,sdf_.Eval(x.position),wide.x,wide.y,wide.z);
"""),
("        if (std::abs(f)<=1e-3f*v_) { found=true; break; }\n","        if (say) std::printf(\"   t %.4f value %.4f slope %.3f\\n\",t,f,g);\n        if (std::abs(f)<=1e-3f*v_) { found=true; break; }\n"),
("        const auto g=Slope(s.p,at);\n        if (glm::dot(g,g)","        const auto g=Slope(s.p,at);\n        if (say) std::printf(\"   found %.3f %.3f %.3f, light %.2f %.2f %.2f, inside %d\\n\",s.p.x,s.p.y,s.p.z,-g.x,-g.y,-g.z,int(cell_.Contains(s.p)));\n        if (glm::dot(g,g)"),
("    s={x.position,x.normal};\n    if (Settle(","    s={x.position,x.normal};\n    if (say) { Spot q=s; const bool ok=Settle(q,.75f*v_); std::printf(\"   second try %d: %.3f %.3f %.3f light %.2f %.2f %.2f inside %d\\n\",int(ok),q.p.x,q.p.y,q.p.z,q.n.x,q.n.y,q.n.z,int(cell_.Contains(q.p))); }\n    if (Settle("),
])
