# cover_ui.py : draws the top cover screen (cover.html) and the style sheet (styles.html)
import json,math,re,random
IC=json.load(open('icons.json')); IC.setdefault('grass',57835)
def I(n,s=18,c='inherit'): return f'<i style="font-size:{s}px;color:{c}">&#{IC[n]};</i>'
B='#3fa0ff'
STY={ # inner (toward the middle), lip (over the edge): metres; x out from the edge, y up from the rock's top
 'grass':dict(inner=[(-.9,.14),(-.35,.165),(-.10,.18),(0,.172)],lip=[(.07,.15),(.13,.095),(.165,.02),(.18,-.08),(.175,-.18),(.15,-.28),(.105,-.36)],col='#8dbb4a',dark='#5f8a2b'),
 'snow':dict(inner=[(-1.7,.36),(-.8,.37),(-.35,.345),(-.12,.30),(0,.26)],lip=[(.09,.205),(.155,.13),(.185,.045),(.17,-.04),(.115,-.10)],col='#eef2f7',dark='#b9c4d2'),
 'paving':dict(inner=[(-.9,.16),(0,.16)],lip=[(.085,.16),(.115,.13),(.115,-.035),(.085,-.065)],col='#c9c6c1',dark='#8f8c87'),
 'slime':dict(inner=[(-1,.10),(-.3,.13),(-.08,.15),(0,.15)],lip=[(.07,.135),(.12,.08),(.135,0),(.125,-.12),(.115,-.30),(.115,-.50),(.10,-.64),(.06,-.72)],col='#74cf62',dark='#3f8f35'),
 'sand':dict(inner=[(-1.8,.12),(-.9,.10),(-.45,.035),(-.2,0)],lip=[],col='#e2d3ab',dark='#b19d6c')}
def curve(pts):  # Catmull-Rom as cubic Beziers
    d=f'M{pts[0][0]:.1f},{pts[0][1]:.1f}'
    for i in range(len(pts)-1):
        p0=pts[max(0,i-1)];p1=pts[i];p2=pts[i+1];p3=pts[min(len(pts)-1,i+2)]
        d+=f'C{p1[0]+(p2[0]-p0[0])/6:.1f},{p1[1]+(p2[1]-p0[1])/6:.1f} {p2[0]-(p3[0]-p1[0])/6:.1f},{p2[1]-(p3[1]-p1[1])/6:.1f} {p2[0]:.1f},{p2[1]:.1f}'
    return d
def line(pts): return 'M'+'L'.join(f'{x:.1f},{y:.1f}' for x,y in pts)
def section(name,w,h,k,ox,oy,handles=False,x0=-.9,slope=.55):
    s=STY[name]; P=lambda p:(ox+p[0]*k,oy-p[1]*k)
    top=[p for p in s['inner'] if p[0]>x0]; first=s['inner'][0][1] if len(top)==len(s['inner']) else None
    if len(top)<len(s['inner']):
        a=s['inner'][len(s['inner'])-len(top)-1]; b=top[0]; t=(x0-a[0])/(b[0]-a[0]); top=[(x0,a[1]+t*(b[1]-a[1]))]+top
    else: top=[(x0,s['inner'][0][1])]+[p for p in top if p[0]>x0]
    pts=top+s['lip']; o=''
    deep=1.4; rock=[(x0,0),(0,0),(-slope*deep,-deep),(x0,-deep)]
    o+=f'<path d="{line([P(p) for p in rock])}Z" fill="#6b5236"/><path d="{line([P(p) for p in rock[1:3]])}" stroke="#8a6b48" stroke-width="2" fill="none"/>'
    c=[P(p) for p in pts]
    hard=name=='paving'
    d=line(c) if hard else curve(c)
    if s['lip']:
        e=s['lip'][-1]; under=[(max(.02,e[0]-.07),e[1]*.6),(0,0)] if e[1]>-.15 else [(e[0]-.05,e[1]+.03),(max(.02,e[0]-.09),e[1]*.55),(.03,min(-.03,e[1]*.12)),(0,0)]
        tail=line([P(p) for p in under]).replace('M','L') if hard else curve([c[-1]]+[P(p) for p in under])[len(f'M{c[-1][0]:.1f},{c[-1][1]:.1f}'):]
    else: tail=''
    a=P((x0,0)); o+=f'<path d="{d}{tail}L{a[0]:.1f},{a[1]:.1f}Z" fill="{s["col"]}"/><path d="{d}" fill="none" stroke="{B if handles else "#fff"}" stroke-width="{3 if handles else 2.2}" stroke-linejoin="round"/>'
    return o,P,pts
def edge(name,w,h,k,seed,vary,tuft,period,hang,length):
    r=random.Random(seed); each=[r.random() for _ in range(40)]; wv=[r.uniform(-1,1) for _ in range(60)]
    def y(x):
        u=x/period; i=int(u); b=math.sin(math.pi*(u-i))**.7; f=x/period*1.3; j=int(f); t=f-j; t=t*t*(3-2*t); wave=wv[j]*(1-t)+wv[j+1]*t
        return hang*(1+vary*wave)*(1-tuft+tuft*b*(.65+.7*each[i]))
    pts=[(n*length/240,y(n*length/240)) for n in range(241)]
    return [(x*k,yy*k) for x,yy in pts]
base=open('main.html',encoding='utf-8').read()
css=base[:base.index('</style>')]
def field(label,*vals,**kw):
    v=''.join(f'<span style="flex:1;background:#282c31;border-radius:5px;padding:5px 10px;{"box-shadow:inset 0 0 0 1.5px "+B if kw.get("on")==i else ""}">{x}</span>' for i,x in enumerate(vals))
    pre=kw.get('pre','')
    return f'<div class="row" style="height:36px;font-size:14.5px"><span class="dim" style="width:104px">{label}</span><span class="row" style="flex:1;gap:7px">{pre}{v}</span></div>'
def sw(a,b): return f'<span style="width:20px;height:20px;border-radius:4px;background:linear-gradient(135deg,{a},{b})"></span>'
def tree(label,icon,count='',lvl=0,open_=None,sel=False):
    ch=f'{I("chevron-down" if open_ else "chevron-right",14,"#8d949e")}' if open_ is not None else '<span style=width:14px></span>'
    return f'<div class="row" style="height:31px;padding:0 12px 0 {10+20*lvl}px;gap:8px;font-size:14.5px;border-radius:5px;{"background:#1f5fa8;" if sel else ""}">{ch}{I(icon,16,"#fff" if sel else "#a9b0ba")}<span style="flex:1">{label}</span><span class="dim" style="font-size:13px">{count}</span></div>'
def segs(items,on): return ''.join(f'<span style="flex:1;text-align:center;border-radius:5px;padding:5px 0;background:{B if i==on else "#282c31"};color:{"#fff" if i==on else "#aab1bb"}">{x}</span>' for i,x in enumerate(items))
# ---- screen
a=base.index('<div class="abs" style="left:0;top:46px'); head=base[:a]
tools=base[base.index('<div class="float" style="left:14px;top:14px;width:158px'):]; tools=tools[:tools.index('<div class="float row" style="left:50%')]
view=base[base.index('<div class="float row" style="right:14px;top:14px'):]; view=view[:view.index('<div class="float" style="left:50%')]
status=base[base.index('<div class="row abs" style="left:0;bottom:0'):]
sep='<span style="width:1px;height:22px;background:#33383f"></span>'
def g(t): return f'<span class="row" style="gap:7px;font-size:14.5px">{t}</span>'
bar=f'<div class="float row" style="left:50%;transform:translateX(-50%);top:14px;height:46px;padding:0 18px;gap:18px">{g(I("mountain",18,B)+"<b style=font-weight:600>Land</b>")}{sep}{g("<span class=dim>Height</span>5.0 m")}{g("<span class=dim>Sides</span>Cliff rock "+I("chevron-down",14,"#8d949e"))}{g("<span class=dim>Top</span>Grass lip "+I("chevron-down",14,"#8d949e"))}{sep}{g(I("spline",17)+"Edit outline")}{g(I("ellipsis",17,"#8d949e") if "ellipsis" in IC else "&middot;&middot;&middot;")}</div>'
kk=('<b style="font-weight:600">%s</b> <span class="dim">%s</span>'); hs=' <span style="color:#4b525b">&nbsp;|&nbsp;</span> '.join(kk%x for x in [('Drag a point','shape the edge'),('Click the line','add a point'),('Drag the lip in the view','hang and thickness'),('Esc','close')])
hints=f'<div class="float" style="left:50%;transform:translateX(-50%);bottom:14px;padding:9px 18px 10px;font-size:14px">{hs}</div>'
# profile window
W,H=704,330; k=520; ox,oy=470,118
o,P,pts=section('grass',W,H,k,ox,oy,True,x0=-.95)
grid=''.join(f'<line x1="{ox+i*.1*k:.1f}" y1="0" x2="{ox+i*.1*k:.1f}" y2="{H}" stroke="#fff" stroke-opacity="{.10 if i else .28}"/>' for i in range(-9,5))+''.join(f'<line x1="0" y1="{oy-i*.1*k:.1f}" x2="{W}" y2="{oy-i*.1*k:.1f}" stroke="#fff" stroke-opacity="{.10 if i else .28}"/>' for i in range(-5,3))
dots=''.join('<circle cx="%.1f" cy="%.1f" r="7" fill="#fff" stroke="%s" stroke-width="2.5"/>'%(*P(p),B) for p in [(-.35,.165),(0,.172),(.13,.095),(.18,-.08),(.15,-.28),(.105,-.36)])
def dim(x1,y1,x2,y2,t,tx,ty): return f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" stroke="#ffd27a" stroke-width="2"/><rect x="{tx-37}" y="{ty-14}" width="74" height="26" rx="5" fill="#17191d" fill-opacity=".92"/><text x="{tx}" y="{ty+4.5}" font-size="14.5" font-weight="600" fill="#fff" text-anchor="middle">{t}</text>'
tx=ox-.62*k; hx=ox+.27*k
dims=dim(tx,oy,tx,oy-.155*k,'0.16 m',tx,oy-.155*k-20)+dim(hx,oy,hx,oy+.36*k,'0.36 m',hx+52,oy+.18*k)+f'<text x="{tx+48}" y="{oy-.05*k:.0f}" font-size="13.5" fill="#1d2a10">thickness</text><text x="{hx+22}" y="{oy+.18*k+30:.0f}" font-size="13.5" fill="#aab1bb">hang</text><text x="{ox-.88*k:.0f}" y="{oy+.30*k:.0f}" font-size="14" fill="#e8d7bf">rock, as it is in the level</text><text x="{ox+.2*k:.0f}" y="{H-12}" font-size="12.5" fill="#8d949e">1 square = 10 cm</text>'
e=edge('grass',W,86,W/4.4,5,.22,.62,.55,.36,4.4)
strip=f'<svg width="{W}" height="96" viewBox="0 0 {W} 96"><rect width="{W}" height="96" fill="#4a3927"/><path d="M0,0L{W},0'+''.join(f'L{x:.1f},{16+y:.1f}' for x,y in reversed(e))+f'Z" fill="#8dbb4a"/><path d="{line([(x,16+y) for x,y in e])}" stroke="#5f8a2b" stroke-width="2.5" fill="none"/><text x="{W-10}" y="88" font-size="12.5" fill="#cbb99f" text-anchor="end">the same edge from the front, 4.4 m</text></svg>'
prof=f'''<div class="float" style="left:188px;bottom:66px;width:{W+24}px;padding:12px">
<div class="row" style="font-size:15px;margin-bottom:10px;gap:10px">{I("spline",17,B)}<b style="font-weight:600">Edge profile</b><span class="dim" style="flex:1">Grass lip</span><span class="dim row" style="gap:6px;font-size:13.5px">Used by 10 lands</span>{I("x",16,"#8d949e")}</div>
<div style="border-radius:6px;overflow:hidden;background:#31404d;height:{H}px"><svg width="{W}" height="{H}" viewBox="0 0 {W} {H}">{o}{grid}{dots}{dims}</svg></div>
<div class="row" style="font-size:14px;gap:7px;margin:11px 0 10px"><span class="dim" style="width:92px">Along edge</span>{segs(['Smooth','Wavy','Scallops','Tufts','Bricks'],3)}</div>
<div style="border-radius:6px;overflow:hidden;height:96px">{strip}</div>
<div class="row" style="font-size:14px;gap:16px;margin-top:11px"><span class="row" style="flex:1;gap:8px"><span class="dim">Size</span><span style="flex:1;background:#282c31;border-radius:5px;padding:5px 10px">0.55 m</span></span><span class="row" style="flex:1;gap:8px"><span class="dim">Variation</span><span style="flex:1;background:#282c31;border-radius:5px;padding:5px 10px">22 %</span></span><span class="row" style="flex:1;gap:8px"><span class="dim">Depth</span><span style="flex:1;background:#282c31;border-radius:5px;padding:5px 10px">62 %</span></span></div></div>'''
# in-view handle on the lip
svg=f'<svg width="2140" height="1366" viewBox="0 0 2140 1366"><path d="M405,622 L782,522 L1130,505 L1466,530 L1746,640 L1450,842 L385,812 Z" fill="none" stroke="{B}" stroke-width="3" stroke-linejoin="round"/><line x1="1200" y1="836" x2="1200" y2="912" stroke="#fff" stroke-width="7" stroke-linecap="round"/><line x1="1200" y1="836" x2="1200" y2="912" stroke="{B}" stroke-width="4" stroke-linecap="round"/><circle cx="1200" cy="836" r="8" fill="#fff" stroke="{B}" stroke-width="2.5"/><circle cx="1200" cy="912" r="8" fill="#fff" stroke="{B}" stroke-width="2.5"/><rect x="1216" y="884" width="110" height="28" rx="5" fill="#17191d" fill-opacity=".92"/><text x="1271" y="903.5" font-size="15.5" font-weight="600" fill="#fff" text-anchor="middle">hang 0.36 m</text></svg>'
def preset(n,label,on=False): return f'<div style="width:123px"><div style="height:75px;border-radius:6px;background:url(t_{n}.png) center/cover;{"box-shadow:0 0 0 2.5px "+B if on else ""}"></div><div style="font-size:13px;text-align:center;padding:5px 0 8px;color:{"#fff" if on else "#aab1bb"}">{label}</div></div>'
panel=f'''<div class="abs" style="right:0;top:46px;width:420px;height:1366px;background:#1b1d21;border-left:1px solid #101214;padding:14px 12px">
<div class="row" style="background:#282c31;border-radius:6px;height:34px;padding:0 11px;gap:9px;font-size:14px;color:#8d949e;margin-bottom:10px">{I("search",15)}Search the level</div>
{tree('Player start','footprints')}{tree('Land','mountain','25',0,True)}{tree('Main field','mountain','',1)}{tree('Floating island','mountain','Grass lip',1,None,True)}{tree('Summit','mountain','',1)}{tree('Roads','spline','7',0,False)}{tree('Caves and cuts','tent-tree' if 'tent-tree' in IC else 'mountain','3',0,False)}{tree('Blocks','box','13',0,False)}{tree('Objects','package','255',0,False)}{tree('Lights','lightbulb','2',0,False)}
<div style="height:1px;background:#2c3036;margin:18px 0 14px"></div>
<div class="row" style="gap:9px;font-size:16px;margin-bottom:8px">{I("mountain",18,B)}<b style="font-weight:600">Floating island</b></div>
{field('Sides','Cliff rock',pre=sw('#7a5b3a','#4e3a24'))}{field('Height','5.00 m')}
<div class="row" style="gap:9px;font-size:15px;margin:16px 0 10px">{I("layers-2" if "layers-2" in IC else "mountain",17,B)}<b style="font-weight:600;flex:1">Top cover</b><span class="dim" style="font-size:13px">9,124 triangles</span></div>
<div style="display:flex;flex-wrap:wrap;gap:0 12px">{preset('today','None')}{preset('grass','Grass lip',True)}{preset('snow','Snow')}{preset('paving','Paving')}{preset('slime','Slime')}{preset('sand','Sand')}</div>
{field('Material','Turf',pre=sw('#a5cd5c','#6d9a35'))}{field('Thickness','0.16 m')}{field('Hang','0.36 m',on=0)}{field('Follows')[:-13]}{segs(['Rock','Level'],0)}</span></div>{field('Bumps','0.04 m')}{field('Up to slope','45&deg;')}{field('At walls','Rise 0.42 m')}{field('At roads','Thin out')}{field('Detail','Medium')}
<div class="row" style="margin-top:12px;background:#282c31;border-radius:6px;height:36px;justify-content:center;gap:8px;font-size:14.5px;box-shadow:inset 0 0 0 1.5px {B}">{I("spline",16,B)}Edge profile</div>
<div class="row dim" style="gap:8px;margin-top:14px;font-size:14px">{I("chevron-right",14)}Relief, noise, collision, light bake</div></div>'''
status=status.replace('Mockup over a real engine render','Mockup over a real engine render of the prototype cover')
open('cover.html','w',encoding='utf-8').write(head+f'<div class="abs" style="left:0;top:46px;width:2140px;height:1366px;background:url(cover_main.png)">{svg}{tools}{bar}{view}{prof}{hints}</div>'+panel+status)
# ---- style sheet
def tile(n,title,text,sec):
    pic=''
    if sec:
        w,h=250,206; kk=165; q,_,_=section(sec,w,h,kk,178,66,False,x0=-1.3)
        if STY[sec]['lip'] and STY[sec]['lip'][-1][1]<-.6: q,_,_=section(sec,w,h,150,178,62,False,x0=-1.3)
        pic=f'<div style="position:absolute;right:16px;bottom:16px;border-radius:8px;overflow:hidden;background:#31404d;box-shadow:0 4px 16px rgba(0,0,0,.4)"><svg width="{w}" height="{h}" viewBox="0 0 {w} {h}" style="display:block">{q}</svg></div>'
    return f'<div style="position:relative;width:840px;height:560px;overflow:hidden;border-radius:10px;background:url(p_{n}.png) -318px -258px"><div style="position:absolute;left:16px;top:16px;background:rgba(23,25,29,.92);border-radius:8px;padding:9px 15px 11px"><b style="font-size:23px;font-weight:600">{title}</b><div class="dim" style="font-size:16px;margin-top:2px">{text}</div></div>{pic}</div>'
sheet=css+' body{width:2580px;height:1186px;padding:20px;background:#16181b}</style><div style="display:flex;flex-wrap:wrap;gap:26px 10px">'
sheet+=tile('today','Today','rock only, 0.5 m voxels','')+tile('grass','Grass lip','9,124 triangles','grass')+tile('snow','Snow','3,814 triangles','snow')+tile('paving','Paving','529 triangles','paving')+tile('slime','Slime','8,566 triangles','slime')+tile('sand','Sand','2,483 triangles, no lip','sand')+'</div>'
open('styles.html','w',encoding='utf-8').write(sheet)
print('ok')
