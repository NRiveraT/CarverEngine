p='Terrain.cpp'; t=open(p,encoding='utf-8',newline='').read(); nl='\r\n' if '\r\n' in t else '\n'
def r(a,b):
    global t
    a=a.replace('\n',nl); b=b.replace('\n',nl); assert t.count(a)==1,(t.count(a),a); t=t.replace(a,b)
r("  float closest = 1e9f, verticalGap = 1.f, rock = -1.f;\n","  float rock = -1.f;\n")
r("""      // Pick the deck containing this elevation before comparing lateral
      // distances. Overlapping turns of a spiral must not cut each other.
      const float gap = std::max({-below, below - depth, 0.f});
      if (gap > verticalGap || (gap == verticalGap && distance > closest)) continue;
""","""      if (std::max(-below, below - depth) > 1.f) continue;
""")
r("""      rock = std::min({below, depth - below, radius - distance});
      verticalGap = gap;
      closest = distance;
""","""      // The union of all spans. Overlapping turns of a spiral must not cut each other, and right above a deck the value has
      // to start at zero, also where the side of the next turn is near.
      rock = std::max(rock, std::min({below, depth - below, radius - distance}));
""")
open(p,'w',encoding='utf-8',newline='').write(t)
import glob
for b in glob.glob('build_*.bat'):
    s=open(b,encoding='utf-8').read()
    if 'Terrain.cpp' in s: continue
    for c in (' CaveMesh.cpp ',' march.cpp ',' pick.cpp '):
        if c in s: s=s.replace(c,c+'Terrain.cpp '); break
    open(b,'w',newline='\r\n').write(s)
