"""Two mockups over real engine renders. python pages.py <solved .land file> -> crest.html, erode.html (then snap.sh)"""
import sys, os, math
sys.dont_write_bytecode = True; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ui import *; from cam import *; from land import *
L = Land(sys.argv[1]); SC = scene(D + 'alpine_layers.txt'); BLUE = '#35c3e8'; ID = lambda q: q
crests = [p for k, _, p, _ in SC if k == 'crest']; river = [p for k, _, p, _ in SC if k == 'river'][0]; road = [p for k, _, p, _ in SC if k == 'road'][0]

FELL = 21.2   # the player falls while the engine takes the picture, measured from the fixed flat in both pictures

def drape(s, eye, pts, col, w, up=.7, hidden=.30, fill=None, tall=None):
    """a line that lies on the land: solid where the camera sees it, dashed and pale behind a mountain"""
    q = [(x, max(L.y(x, z), tall[i] if tall else -99) + up, z) for i, (x, z) in enumerate(pts)]; v = [L.seen(eye, p) for p in q]; i = 0
    if fill: s.path([s.p(p) for p in q], col, 0, 0, '', fill[0], fill[1], True)
    while i < len(q) - 1:
        j = i + 1
        while j < len(q) - 1 and v[j] == v[i]: j += 1
        a = [s.p(p) for p in q[i:j+1]]
        if v[i]: s.path(a, '#0c1420', w + 3, .45); s.path(a, col, w)
        elif hidden: s.path(a, col, max(1.6, w * .55), hidden, '3 9')
        i = j

def slider(name, v, txt):
    return (f'<div class="row" style="height:33px;font-size:14.5px"><span class="dim" style="width:104px">{name}</span><span style="flex:1;height:5px;border-radius:3px;background:#30353b;position:relative"><span style="position:absolute;left:0;top:0;height:5px;border-radius:3px;width:{v*100:.0f}%;background:{ACC}"></span><span style="position:absolute;left:calc({v*100:.0f}% - 7px);top:-5px;width:15px;height:15px;border-radius:8px;background:#fff"></span></span><span style="width:66px;text-align:right">{txt}</span></div>')
def title(icon, t, info=''): return f'<div class="row" style="gap:9px;font-size:15.5px;margin-bottom:7px">{ic(icon,18,ACC)}<b>{t}</b><span style="flex:1"></span><span class="dim" style="font-size:13px">{info}</span></div>'
RULE = '<div style="height:1px;background:#33383f;margin:14px 0"></div>'
def tools(on): return (tool('arrow-left', 'Level', 'Esc') + head('DRAW') + tool('mountain', 'Crest', '1', on == 1) + tool('waves-horizontal', 'River', '2', on == 2) + head('BRUSH') + tool('cloud-rain', 'Erode', '3', on == 3) + tool('mound-shovel', 'Deposit', '4') + tool('lock', 'Protect', '5')
    + head('WHOLE LAND') + tool('sliders-horizontal', 'Erosion', '6') + tool('layers-2', 'Rock', '7'))
def filebox(lines, hot):
    r = ''
    for l in lines:
        w = l.split(' ', 1); on = hot and l.startswith(hot)
        r += f'<div style="padding:0 8px;overflow:hidden;white-space:pre;text-overflow:ellipsis;{f"background:rgba(63,160,255,.20);box-shadow:inset 3px 0 0 {ACC}" if on else ""}"><span style="color:#7fb8f0">{w[0]}</span> <span style="color:#f2c37b">{w[1] if len(w) > 1 else ""}</span></div>'
    return f'<div style="background:#14161a;border-radius:6px;padding:9px 0;font:12.5px/20px Consolas,monospace">{r}</div>'
def page(name, pic, svg, on, value, hint, panel, left, extra=''):
    view = strip([ic('box', 16) + 'Perspective', ic('sun', 16) + 'Lit', ic('eye', 16) + 'Show', ic('magnet', 16) + '1 m'])
    html = f'''<!doctype html><meta charset=utf-8><style>{CSS.replace('file:///' + D, '')}</style>{topbar('AlpinePass', 'saved 20:41')}
<div class="abs" style="left:0;top:46px;width:2140px;height:1366px;overflow:hidden"><img class="abs" src="{pic}" style="left:0;top:0;width:2140px;height:1366px">{svg}
<div class="float" style="left:14px;top:14px;width:158px;padding:7px">{tools(on)}</div>
<div class="float row" style="left:50%;top:14px;height:46px;transform:translateX(-50%);padding:0 18px;gap:18px">{strip(value)}</div>
<div class="float row" style="right:14px;top:14px;height:46px;padding:0 16px;gap:18px">{view}</div>{extra}
<div class="float" style="left:50%;transform:translateX(-50%);bottom:14px;padding:9px 18px 10px;font-size:14px;white-space:nowrap">{hints(hint)}</div></div>
<div class="abs" style="right:0;top:46px;width:420px;height:1366px;background:#1b1d21;border-left:1px solid #101214;padding:14px 12px"><div class="row" style="background:#282c31;border-radius:6px;height:34px;padding:0 11px;gap:9px;font-size:14px;color:{DIM};margin-bottom:10px">{ic('search',15)}Search the level</div>{panel}</div>
{status(left, 'Mockup over a real engine render. The land and the file are real, the tools do not exist yet.')}'''
    open(D + name, 'w', encoding='utf8').write(html); print(name, len(html))
txt = [l.strip() for l in open(D + 'alpine_layers.txt') if not l.startswith('#')]

# --- 1. drawing a crest and a river ----------------------------------------------------------------------------------------------
eye = (-8, 205 - FELL, 262); s = Ink(Cam(*eye, 0, -32, 2140, 1366, 50), ID); top = lambda p: max(L.y(p[0], p[1]), p[2] if len(p) > 2 else -99); at = lambda p, up=1: s.p((p[0], top(p) + up, p[1]))
tall = lambda c: [c[i][2] + (c[i+1][2] - c[i][2]) * q / 10 for i in range(len(c) - 1) for q in range(10)] + [c[-1][2]]
active = 3
for i, c in enumerate(crests):
    if i != active: drape(s, eye, curve(c), '#ffffff', 2.4 if i > 1 else 3.4, hidden=.22 if i > 1 else .35, tall=tall(c))
drape(s, eye, curve(river), BLUE, 5, up=.5, hidden=.5)
drape(s, eye, curve(crests[active]), ACC, 5.5, tall=tall(crests[active]))
for i, c in enumerate(crests):
    for p in c:
        if i != active and i in (0, 2, 4) and L.seen(eye, (p[0], top(p) + 1.5, p[1])): s.dot(*at(p), 6, '#fff', '#5b6570', 2)
for p in river:
    if L.seen(eye, (p[0], L.y(p[0], p[1]) + 2, p[1])): s.dot(*at(p), 6.5, '#fff', BLUE, 2.5)
for p in crests[active]: s.dot(*at(p), 9, '#fff', ACC, 3)
x, y = at(crests[0][4]); s.tag(x - 62, y + 46, 'Peak 134 m', 16, anchor='end'); x, y = at(crests[0][6]); s.tag(x + 4, y - 30, '120 m', 15, weight=400); x, y = at(crests[0][2]); s.tag(x - 14, y - 30, '96 m', 15, weight=400); x, y = at(crests[0][8]); s.tag(x + 26, y - 26, '62 m', 15, weight=400)
x, y = at(crests[active][1]); s.tag(x + 26, y, '82 m', 15, anchor='start', weight=400)
x, y = at(crests[active][2]); s.tag(x + 30, y - 6, 'New spur, 50 m high here', 16, ACC, 1, '#fff', 'start'); s.tag(x + 30, y + 26, 'water parts along this line', 14.5, anchor='start', weight=400, col='#cfe3fb'); s.cursor(x + 3, y + 3)
x, y = at(river[2]); s.tag(x + 40, y + 40, 'River, 6 m above the plain', 15, '#0f3a48', .95, '#bfeefb')
x, y = at((29, 56)); s.tag(x, y - 34, 'Flat, stays as built', 14.5, weight=400)
tree = (out('footprints', 'Player start', arrow='') + out('mountain', 'Alpine massif', '512 m', True, arrow='chevron-down') + out('mountain', 'Main crest', '10 points', depth=1, arrow='') + out('mountain', 'South crest', '11 points', depth=1, arrow='') + out('mountain', 'Spurs', '8', depth=1) + out('waves-horizontal', 'River', '7 points', depth=1, arrow='', color=BLUE)
    + out('lock', 'Fixed: flat and road', '2', depth=1) + out('package', 'Objects', '1'))
panel = tree + RULE + title('mountain', 'New spur', '3 points') + field('Height', box('120') + box('82') + box('50 m', hot=True)) + field('Starts at', box('Main crest, 120 m')) + RULE + title('sparkles', 'Start from') + '<div class="row" style="gap:7px;font-size:13.5px;flex-wrap:wrap">' + ''.join(f'<span style="background:{"#1f5fa8" if k == 0 else "#282c31"};border-radius:5px;padding:6px 11px">{t}</span>' for k, t in enumerate(('Alpine', 'Old hills', 'Canyon', 'Lay out a range'))) + '</div><div class="dim" style="font-size:13px;line-height:19px;margin-top:9px">Gives you lines and values. All of them stay editable.</div>'
panel += RULE + title('file-text', 'alpine.land.txt', f'<span style="color:{GRN}">same file, live</span>') + filebox(txt[4:], 'crest 318 176 120  332') + '<div class="dim" style="font-size:13px;line-height:19px;margin-top:9px">One line for each thing you drew. Change a number in any editor and the land follows.</div>'
page('crest.html', 'crest_view.png', s.svg(), 1, [ic('mountain', 18, ACC) + '<b>Crest</b>', '|', '<span class="dim">Height here</span>50 m', '<span class="dim">Wander</span>1.5', '|', ic('shuffle', 17) + 'Lay out a range', ic('ellipsis', 17, DIM)],
     (('Click', 'next point'), ('Drag up or down', 'height'), ('Type a number', 'exact height'), ('Enter', 'finish'), ('Esc', 'one step back')), panel, '<span class="dim">Shape ready, fine detail ready</span>')

# --- 2. the brush, the fixed flat and the fixed road ---------------------------------------------------------------------------
eye = (100, 78 - FELL, 100); s = Ink(Cam(*eye, 60, -29, 2140, 1366, 50), ID); c = s.c
def pick(px, py):
    a, b = (px - 1070) / c.k, (683 - py) / c.k; return L.hit(eye, tuple(c.f[i] + c.r[i] * a + c.u[i] * b for i in range(3)))
X, Y, Z = pick(1270, 330); R = 17; ring = lambda r, n=72: [(X + r * math.cos(t * math.tau / n), Z + r * math.sin(t * math.tau / n)) for t in range(n + 1)]; print('brush at', X, Y, Z)
flat = (29, 56, 12.5, 13); fring = [(flat[0] + flat[3] * math.cos(t * math.tau / 64), flat[1] + flat[3] * math.sin(t * math.tau / 64)) for t in range(64)]
s.raw(f'<defs><pattern id="h" width="16" height="16" patternUnits="userSpaceOnUse" patternTransform="rotate(45)"><rect width="16" height="16" fill="{GRN}" fill-opacity=".10"/><rect width="4" height="16" fill="{GRN}" fill-opacity=".38"/></pattern></defs>')
r = curve(road, 14); side = [[], []]
for i in range(len(r)):
    a, b = r[max(0, i-1)], r[min(len(r)-1, i+1)]; u, v = b[0]-a[0], b[1]-a[1]; k = math.hypot(u, v) or 1
    for q, g in ((0, 2.9), (1, -2.9)): side[q].append((r[i][0] - v / k * g, r[i][1] + u / k * g))
inflat = lambda p: math.hypot(p[0] - flat[0], p[1] - flat[1]) < flat[3]; infront = lambda p: c.px((p[0], L.y(*p), p[1]))[2] > 12
keep = [i for i in range(len(r)) if infront(r[i]) and not inflat(r[i])]; lane = [side[0][i] for i in keep] + [side[1][i] for i in reversed(keep)]
s.path([s.p((x, L.y(x, z) + .3, z)) for x, z in lane], GRN, 3, .95, '', 'url(#h)', 1, True); s.path([s.p((x, L.y(x, z) + .3, z)) for x, z in fring], GRN, 3.5, 1, '', 'url(#h)', 1, True)
# where water from the brush runs: straight down the real land, step by step, until it meets something fixed
for k in range(26):
    t = k * 2.39996; q = R * .92 * math.sqrt((k + .5) / 26); x, z = X + q * math.cos(t), Z + q * math.sin(t); way = [(x, z)]
    for _ in range(110):
        e = 1.5; gx, gz = L.y(x + e, z) - L.y(x - e, z), L.y(x, z + e) - L.y(x, z - e); g = math.hypot(gx, gz)
        if g < .12: break
        x -= gx / g * .8; z -= gz / g * .8
        if math.hypot(x - flat[0], z - flat[1]) < flat[3] + 1.5: break
        if math.hypot(x - X, z - Z) > R * 1.47: break
        way.append((x, z))
    pts = [(x, L.y(x, z) + .5, z) for x, z in way]; pts = [p for p in pts if L.seen(eye, p)]
    if len(pts) > 6: a = [s.p(p) for p in pts]; s.path(a, '#0c1420', 4, .25); s.path(a, '#a9e6f8', 2.1, .85)
drape(s, eye, ring(R), ACC, 4.5, fill=(ACC, .13)); drape(s, eye, ring(R * 1.5), '#ffffff', 1.8, hidden=.25)
x, y = s.p((X, Y, Z)); s.cursor(x, y)
s.tag(x + 60, y - 14, 'Erode, 34 m wide', 16, ACC, 1, '#fff', 'start'); s.tag(x + 60, y + 18, 'light lines: where the water runs', 14.5, anchor='start', weight=400, col='#cfe3fb')
e = min((s.p((a, L.y(a, b), b)) for a, b in ring(R * 1.5) if L.seen(eye, (a, L.y(a, b) + .5, b))), key=lambda p: p[0]); s.tag(e[0] - 14, e[1], 'nothing changes outside', 14.5, anchor='end', weight=400)
x, y = s.p((flat[0], 12.5, flat[1])); s.tag(x, y, 'Flat, fixed at 12.5 m', 15.5, '#17351f', .95, '#d6f5df')
p = r[int(len(r) * .60)]; x, y = s.p((p[0], L.y(*p), p[1])); s.tag(x + 46, y, 'Road, fixed', 15.5, '#17351f', .95, '#d6f5df', 'start')
tree = (out('mountain', 'Alpine massif', '512 m', True, arrow='chevron-down') + out('mountain', 'Crests and spurs', '10', depth=1) + out('waves-horizontal', 'River', '7 points', depth=1, arrow='', color=BLUE) + out('cloud-rain', 'Erode strokes', '1', depth=1, arrow='') + out('lock', 'Flat', 'fixed', depth=1, arrow='', color=GRN) + out('lock', 'Road', 'fixed', depth=1, arrow='', color=GRN))
ok = lambda t: f'<div class="row" style="gap:9px;height:29px;font-size:14px"><span style="color:{GRN}">{ic("check",15)}</span>{t}</div>'
panel = tree + RULE + title('sliders-horizontal', 'Erosion', 'whole land') + slider('Rain', .30, '0.6') + slider('Crumble', .5, '1.0') + slider('Settle', .5, '1.0') + slider('Patchy', .72, '1.8') + slider('Layers', .35, '0.7') + f'<div class="row dim" style="gap:8px;margin-top:9px;font-size:14px">{ic("chevron-right",14)}Layer thickness, tilt, wander, seed</div>'
panel += RULE + title('lock', 'What stays fixed') + field('Built things', box('Always')) + field('Painted', box('Nothing yet')) + RULE + title('check', 'Check') + ok('Flat and road: 0 of 5,679 points moved') + ok('No river runs uphill, no pits') + f'<div class="row" style="gap:9px;height:29px;font-size:14px;color:{ORA}">{ic("alert-triangle",15)}11 % of the loose rock is steeper than 38&deg;</div>'
page('erode.html', 'erode_view.png', s.svg(), 3, [ic('cloud-rain', 18, ACC) + '<b>Erode</b>', '|', '<span class="dim">Size</span>34 m', '<span class="dim">Strength</span>40 %', '|', ic('lock', 17, GRN) + 'Keep what is built', ic('ellipsis', 17, DIM)],
     (('Drag', 'rain falls here'), ('Shift+drag', 'put it back'), ('Wheel', 'size'), ('Alt+wheel', 'strength'), ('Esc', 'one step back')), panel, f'<span class="dim">Level ready</span><span style="color:{ORA}">1 thing to look at: loose rock too steep</span>')
