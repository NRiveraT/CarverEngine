# faces.py : room.png three times with what one more click selects (faces.html), and today against clean rock (edges.html)
import sys,os
S='C:/carver-scratch/'
sys.path.insert(0,S+'mock')
import draw
W,D,H,B,T=draw.W,draw.D,draw.H,draw.B,.3
FONT='file:///C:/Dev/CarverEngine/build/Release/bin/fonts/lucide.ttf'
css=open('main.html',encoding='utf-8').read(); css=css[:css.index('</style>')].replace('../../../../../build/Release/bin/fonts/lucide.ttf',FONT)
def out(o): return f'<svg width="{o.w}" height="{o.h}" viewBox="0 0 {o.w} {o.h}">'+''.join(o.o)+'</svg>'
def ring(o,op=1,w=3):
    o.poly([(-W/2,H,B),(W/2,H,B),(W/2,H,B+D),(-W/2,H,B+D)],'#3fa0ff',.05 if op==1 else 0,w=w,op=op)
    for p,q in (((-W/2,0,B+D),(-W/2,H,B+D)),((W/2,0,B+D),(W/2,H,B+D)),((-W/2,0,B+D),(W/2,0,B+D))): o.line(p,q,w=w,op=op)
def hole(o,pts,cut,fo):   # a face with an opening in it
    d=lambda q:'M'+'L'.join('%.1f,%.1f'%o.p(*v) for v in q)+'Z'
    o.o.append(f'<path d="{d(pts)}{d(cut)}" fill="#3fa0ff" fill-opacity="{fo}" fill-rule="evenodd" stroke="#3fa0ff" stroke-width="3.5" stroke-linejoin="round"/>')
def tile(n,title,text,f,extra=''):
    o=draw.Ink(draw.cam,2140,1366); f(o)
    return f'<div style="position:relative;width:980px;height:760px;overflow:hidden;border-radius:10px"><div style="position:absolute;left:-440px;top:-590px;width:2140px;height:1366px;background:url(room.png)">{out(o)}</div><div style="position:absolute;left:16px;top:16px;background:rgba(23,25,29,.93);border-radius:8px;padding:10px 17px 12px"><b style="font-size:25px;font-weight:600">{n}&ensp;{title}</b><div class="dim" style="font-size:18px;margin-top:3px">{text}</div></div>{extra}</div>'
def a(o): ring(o); o.cursor((2.2,2.0,B+D),0,0,1.9)
def b(o):
    ring(o,.45,2); z=B+T; x0,x1=-W/2+T,W/2-T
    hole(o,[(x0,.12,z),(x1,.12,z),(x1,H,z),(x0,H,z)],[(.35,.12,z),(2.05,.12,z),(2.05,2.42,z),(.35,2.42,z)],.42)
    o.label((-1.9,2.1,z),'Back wall, inside',size=19,hot=True); o.cursor((-1.3,1.3,z),0,0,1.9)
def c(o):
    ring(o,.45,2); z=B+D
    hole(o,[(-W/2,0,z),(W/2,0,z),(W/2,H,z),(-W/2,H,z)],[(-2.2,.12,z),(-1.0,.12,z),(-1.0,2.22,z),(-2.2,2.22,z)],.34)
    o.label((1.5,2.6,z),'Front wall, outside',size=19,hot=True); o.cursor((2.4,1.8,z),0,0,1.9)
def pop(rows): return '<div style="position:absolute;right:16px;top:16px;width:270px;background:rgba(23,25,29,.95);border-radius:8px;padding:12px 14px;font-size:17px">'+''.join(f'<div class="row" style="height:36px"><span class="dim" style="width:92px">{k}</span><span style="flex:1;background:#282c31;border-radius:5px;padding:4px 10px">{v}</span></div>' for k,v in rows)+'</div>'
html=css+' body{width:3000px;height:800px;padding:20px;background:#16181b}</style><div style="display:flex;gap:10px">'
html+=tile(1,'Click','the whole room',a)+tile(2,'Click again','the face you look at: here the inside',b,pop([('Face','Inside'),('Material','Brick')]))+tile(3,'Same on the outside','inside and outside are two faces',c,pop([('Face','Outside'),('Material','Plaster')]))+'</div>'
open('faces.html','w',encoding='utf-8').write(html)
def half(img,title,text): return f'<div style="position:relative;width:1200px;height:760px;overflow:hidden;border-radius:10px;background:url({img}) 0px -120px"><div style="position:absolute;left:16px;top:16px;background:rgba(23,25,29,.93);border-radius:8px;padding:10px 17px 12px"><b style="font-size:25px;font-weight:600">{title}</b><div class="dim" style="font-size:18px;margin-top:3px">{text}</div></div></div>'
open('edges.html','w',encoding='utf-8').write(css+' body{width:2450px;height:800px;padding:20px;background:#16181b}</style><div style="display:flex;gap:10px">'+half('n_before60.png','Today','0.5 m voxels, 321,416 triangles')+half('n_sharp3.png','Prototype','edges kept, same 0.5 m voxels, 314,674 triangles')+'</div>')
print('faces ok')
