p='shard.cpp'; t=open(p,encoding='utf-8',newline='').read()
a='  show("before",raw); show("simplified",done);\n'; assert t.count(a)==1
t=t.replace(a,a+'''  if (const char* top=std::getenv("TOP")) for (int which=0;which<2;++which) {
    std::vector<std::array<float,12>> list;
    for (const auto& [key,c]:mesher.Chunks()) { const auto& m=which ? c.mesh : c.raw; for (size_t k=0;k+2<m.indices.size();k+=3) {
      const auto &x=m.vertices[m.indices[k]],&y=m.vertices[m.indices[k+1]],&z=m.vertices[m.indices[k+2]]; const auto n=glm::cross(y.position-x.position,z.position-x.position); const float len=glm::length(n); if (len<1e-9f || glm::dot(n,x.normal+y.normal+z.normal)>=0) continue;
      const auto mid=(x.position+y.position+z.position)/3.f; const auto g=-sdf.Gradient(mid,.01f); const float gl=std::max(glm::length(g),1e-9f); const auto light=glm::normalize(x.normal+y.normal+z.normal);
      list.push_back({len*.5f,mid.x,mid.y,mid.z,glm::dot(n,light)/len,glm::dot(g,n)/(gl*len),glm::dot(g,light)/gl,sdf.Eval(mid),n.x/len,n.y/len,n.z/len,0}); } }
    std::sort(list.begin(),list.end(),[](const auto& a,const auto& b){return a[0]>b[0];});
    std::printf("%s: largest turned triangles\\n",which ? "simplified" : "before");
    for (int i=0;i<std::min<int>(atoi(top),int(list.size()));++i) { const auto& q=list[i]; std::printf("  %.4f m2 at %.3f,%.3f,%.3f  light %.2f, truth against triangle %.2f, truth against light %.2f, off %.3f, faces %.2f %.2f %.2f\\n",q[0],q[1],q[2],q[3],q[4],q[5],q[6],q[7],q[8],q[9],q[10]); }
  }
''')
open(p,'w',encoding='utf-8',newline='').write(t)
