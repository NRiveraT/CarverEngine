# Mockup pages over real engine renders. python draw.py -> main.html, steps.html
import sys, os
sys.path.insert(0, os.path.dirname(__file__))
import make, json
from geo import S, Cam

M = S + 'mock/'
IC = json.load(open(M + 'icons.json'))
cam = [float(v) for v in open(M + 'cam.txt').read().split(',')]
cam_in = [float(v) for v in open(M + 'cam_in.txt').read().split(',')]
W, D, H, B = make.W, make.D, make.H, make.BACK
ACC = '#3fa0ff'


def ic(name, size=18, color='inherit'):
    return f'<i style="font-size:{size}px;color:{color}">&#{IC[name]};</i>'


class Ink:
    """SVG drawn in room space through the camera of the picture below it."""

    def __init__(s, c, w, h):
        s.c = Cam(*c, w, h); s.w, s.h = w, h; s.o = []

    def p(s, x, y, z):
        q = s.c.px(make.at(x, y, z))
        return q[0], q[1]

    def line(s, a, b, col=ACC, w=2.5, op=1, dash=''):
        (x, y), (u, v) = s.p(*a), s.p(*b)
        s.o.append(f'<line x1="{x:.1f}" y1="{y:.1f}" x2="{u:.1f}" y2="{v:.1f}" stroke="{col}" stroke-width="{w}" stroke-opacity="{op}" stroke-linecap="round" {f"stroke-dasharray={chr(34)}{dash}{chr(34)}" if dash else ""}/>')

    def poly(s, pts, fill='none', fo=1, col=ACC, w=2.5, op=1):
        d = ' '.join('%.1f,%.1f' % s.p(*q) for q in pts)
        s.o.append(f'<polygon points="{d}" fill="{fill}" fill-opacity="{fo}" stroke="{col}" stroke-width="{w}" stroke-opacity="{op}" stroke-linejoin="round"/>')

    def dot(s, a, r=6):
        x, y = s.p(*a)
        s.o.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="{r}" fill="#fff" stroke="{ACC}" stroke-width="2.5"/>')

    def tag(s, x, y, t, size=16, hot=False):
        w = len(t) * size * .53 + 18; h = size + 12
        s.o.append(f'<rect x="{x-w/2:.1f}" y="{y-h/2:.1f}" width="{w:.1f}" height="{h}" rx="5" fill="{ACC if hot else "#17191d"}" fill-opacity="{1 if hot else .9}"/>'
                   f'<text x="{x:.1f}" y="{y+size*.35:.1f}" font-size="{size}" fill="#fff" text-anchor="middle" font-weight="600">{t}</text>')

    def label(s, a, t, dx=0, dy=0, size=16, hot=False):
        x, y = s.p(*a); s.tag(x + dx, y + dy, t, size, hot)

    def arrow(s, a, b, w=4):
        import math
        (x, y), (u, v) = s.p(*a), s.p(*b)
        an = math.atan2(v - y, u - x); L = 15
        s.o.append(f'<line x1="{x:.1f}" y1="{y:.1f}" x2="{u-L*.6*math.cos(an):.1f}" y2="{v-L*.6*math.sin(an):.1f}" stroke="#fff" stroke-width="{w+3}" stroke-opacity=".85" stroke-linecap="round"/>')
        s.o.append(f'<line x1="{x:.1f}" y1="{y:.1f}" x2="{u-L*.6*math.cos(an):.1f}" y2="{v-L*.6*math.sin(an):.1f}" stroke="{ACC}" stroke-width="{w}" stroke-linecap="round"/>')
        q = [(u, v)] + [(u - L * 1.35 * math.cos(an + k), v - L * 1.35 * math.sin(an + k)) for k in (.48, -.48)]
        s.o.append('<polygon points="%s" fill="%s" stroke="#fff" stroke-width="1.6"/>' % (' '.join('%.1f,%.1f' % e for e in q), ACC))

    def cursor(s, a, dx=0, dy=0, k=1.5):
        x, y = s.p(*a)
        s.o.append(f'<g transform="translate({x+dx:.1f},{y+dy:.1f}) scale({k})"><path d="M0 0 L0 17 L4.4 13.2 L7.3 19.8 L10.2 18.5 L7.4 12.1 L13 11.8 Z" fill="#fff" stroke="#111" stroke-width="1.2" stroke-linejoin="round"/></g>')

    def svg(s):
        return f'<svg width="{s.w}" height="{s.h}" viewBox="0 0 {s.w} {s.h}">' + ''.join(s.o) + '</svg>'


l, r, f, k = -W / 2, W / 2, D + B, B   # left, right, front, back in room space

CSS = f'''
@font-face{{font-family:LC;src:url("file:///{S}new/fonts/lucide.ttf")}}
*{{box-sizing:border-box;margin:0;padding:0}}
body{{font-family:"Segoe UI",sans-serif;color:#dfe3e8;background:#16181b;-webkit-font-smoothing:antialiased}}
i{{font-family:LC;font-style:normal;line-height:1;display:inline-block;vertical-align:middle}}
svg text{{font-family:"Segoe UI"}}
.dim{{color:#8d949e}} .abs{{position:absolute}}
.float{{position:absolute;background:rgba(23,25,29,.93);border-radius:9px;box-shadow:0 6px 22px rgba(0,0,0,.28)}}
.row{{display:flex;align-items:center}}
kbd{{font:600 12px "Segoe UI";color:#aab1bb;background:#2b2f35;border-radius:4px;padding:1px 6px;min-width:20px;text-align:center}}
'''


def tool(icon, name, key='', on=False):
    bg = f'background:{ACC};color:#fff;' if on else ''
    k = (f'<kbd style="{"background:rgba(255,255,255,.25);color:#fff" if on else ""}">{key}</kbd>' if key else '')
    return f'<div class="row" style="height:36px;padding:0 9px;border-radius:6px;gap:10px;{bg}">{ic(icon,18)}<span style="flex:1;font-size:14.5px">{name}</span>{k}</div>'


def head(t):
    return f'<div class="dim" style="font-size:11.5px;letter-spacing:.7px;padding:11px 9px 4px">{t}</div>'


def main_page():
    vw, vh, top, right = 2140, 1366, 46, 420
    n = Ink(cam, vw, vh)
    # visible edges only
    n.poly([(l, H, f), (r, H, f), (r, H, k), (l, H, k)], fill=ACC, fo=.05, w=3)
    for a, b in (((l, 0, f), (l, H, f)), ((r, 0, f), (r, H, f)), ((l, 0, f), (r, 0, f))):
        n.line(a, b, w=3)
    for a in ((0, H, f), (0, H, k), (l, H, (f + k) / 2), (r, H, (f + k) / 2)):
        n.dot(a, 7)
    n.arrow((2.6, H, f), (2.6, H + 1.35, f), 5)
    n.label((l, H / 2, f), '3.4 m', dx=-44)
    n.label((.4, 0, f), '9.0 m', dy=30)
    n.label((r, H, (f + k) / 2), '6.0 m', dx=52)
    tools = (tool('mouse-pointer-2', 'Select', 'Esc', True) + head('BUILD') + tool('brick-wall', 'Room', '1') + tool('train-front-tunnel', 'Tunnel', '2')
             + tool('box', 'Block', '3') + tool('door-open', 'Opening', '4') + tool('trending-up', 'Stairs', '5')
             + head('LAND') + tool('mountain', 'Land', '6') + tool('spline', 'Road', '7') + tool('shovel', 'Sculpt', '8') + tool('paintbrush', 'Paint', '9') + tool('trees', 'Scatter', '0')
             + head('PLACE') + tool('lightbulb', 'Light') + tool('package', 'Object'))
    sep = '<span style="width:1px;height:22px;background:#33383f"></span>'

    def strip(items):
        return ''.join(f'<span class="row" style="gap:7px;font-size:14.5px">{x}</span>' if x != '|' else sep for x in items)
    options = strip([ic('brick-wall', 18, ACC) + '<b style="font-weight:600">Room</b>', '|', '<span class="dim">Size</span>9.0 &times; 6.0 &times; 3.4 m', '<span class="dim">Walls</span>0.30 m',
                     '<span class="dim">Made of</span>Plaster ' + ic('chevron-down', 14, '#8d949e'), '|', ic('door-open', 17) + 'Add opening', ic('pentagon', 17) + 'Edit corners', ic('ellipsis', 17, '#8d949e')])
    hint = ' <span style="color:#4b525b">&nbsp;|&nbsp;</span> '.join(f'<b style="font-weight:600">{a}</b> <span class="dim">{b}</span>' for a, b in
                                                                      (('Drag a dot', 'resize'), ('Drag the room', 'move'), ('Double-click', 'edit corners'), ('Alt+drag', 'copy'), ('Del', 'remove')))
    view = strip([ic('box', 16) + 'Perspective', ic('sun', 16) + 'Lit', ic('eye', 16) + 'Show', ic('magnet', 16) + '0.25 m'])

    def out(icon, name, info='', on=False, depth=0, arrow='chevron-right'):
        bg = 'background:#1f5fa8;' if on else ''
        return (f'<div class="row" style="height:31px;padding:0 12px 0 {10+depth*20}px;gap:8px;font-size:14.5px;border-radius:5px;{bg}">{ic(arrow,14,"#8d949e") if arrow else "<span style=width:14px></span>"}'
                f'{ic(icon,16,"#fff" if on else "#a9b0ba")}<span style="flex:1">{name}</span><span class="dim" style="font-size:13px">{info}</span></div>')
    outliner = (out('footprints', 'Player start', arrow='') + out('brick-wall', 'Room', '', True, arrow='chevron-down') + out('door-open', 'Door', '1.2 &times; 2.1 m', depth=1, arrow='') + out('train-front-tunnel', 'Tunnel', 'to Cave', depth=1, arrow='')
                + out('mountain', 'Land', '25') + out('spline', 'Roads', '7') + out('train-front-tunnel', 'Caves and cuts', '3') + out('box', 'Blocks', '13') + out('package', 'Objects', '255') + out('lightbulb', 'Lights', '2'))

    def field(name, html):
        return f'<div class="row" style="height:36px;font-size:14.5px"><span class="dim" style="width:104px">{name}</span><span class="row" style="flex:1;gap:7px">{html}</span></div>'

    def box(t, w='flex:1'):
        return f'<span style="{w};background:#282c31;border-radius:5px;padding:5px 10px">{t}</span>'
    sw = '<span style="width:20px;height:20px;border-radius:4px;background:{}"></span>'
    details = (field('Size', box('9.00') + box('6.00') + box('3.40')) + field('Walls', box('0.30 m')) + field('Made of', sw.format('linear-gradient(135deg,#f1eee6,#cfcabd)') + box('Plaster'))
               + field('Floor', sw.format('linear-gradient(135deg,#d5dadd,#a4adb3)') + box('Stone')) + field('Position', box('22.60') + box('&minus;0.55') + box('23.64')) + field('Turn', box('11.0&deg;')))
    html = f'''<!doctype html><meta charset=utf-8><style>{CSS} body{{width:2560px;height:1440px;overflow:hidden}}</style>
<div class="row" style="height:{top}px;background:#1b1d21;padding:0 16px;gap:26px;font-size:14.5px;position:relative">
 <span>File</span><span>Edit</span><span>View</span><span>Window</span>
 <span class="row dim" style="gap:9px;margin-left:20px"><b style="color:#dfe3e8;font-weight:600">BobOmbBattlefield</b> saved 12:04</span>
 <span class="row abs" style="left:1008px;gap:9px;background:#2a7d3f;color:#fff;border-radius:6px;padding:5px 20px 6px">{ic('play',15)}Play</span>
 <span class="row abs" style="right:16px;gap:20px;color:#a9b0ba">{ic('undo-2')}{ic('redo-2')}{ic('save')}</span></div>
<div class="abs" style="left:0;top:{top}px;width:{vw}px;height:{vh}px;background:url(main.png)">{n.svg()}
 <div class="float" style="left:14px;top:14px;width:158px;padding:7px">{tools}</div>
 <div class="float row" style="left:50%;transform:translateX(-50%);top:14px;height:46px;padding:0 18px;gap:18px">{options}</div>
 <div class="float row" style="right:14px;top:14px;height:46px;padding:0 16px;gap:18px">{view}</div>
 <div class="float" style="left:50%;transform:translateX(-50%);bottom:14px;padding:9px 18px 10px;font-size:14px">{hint}</div></div>
<div class="abs" style="right:0;top:{top}px;width:{right}px;height:{vh}px;background:#1b1d21;border-left:1px solid #101214;padding:14px 12px">
 <div class="row" style="background:#282c31;border-radius:6px;height:34px;padding:0 11px;gap:9px;font-size:14px;color:#8d949e;margin-bottom:10px">{ic('search',15)}Search the level</div>{outliner}
 <div style="height:1px;background:#2c3036;margin:18px 0 14px"></div>
 <div class="row" style="gap:9px;font-size:16px;margin-bottom:8px">{ic('brick-wall',18,ACC)}<b style="font-weight:600">Room</b></div>{details}
 <div class="row dim" style="gap:8px;margin-top:12px;font-size:14px">{ic('chevron-right',14)}Collision, shadows, light bake</div></div>
<div class="row abs" style="left:0;bottom:0;width:2560px;height:28px;background:#1b1d21;padding:0 16px;font-size:13px;color:#8d949e;gap:26px;border-top:1px solid #101214"><span>Level ready</span><span style="color:#e2b45a">1 check: player start</span><span style="margin-left:auto">Assets &nbsp;Ctrl+Space</span><span>Log</span><span>Stats</span><span style="color:#5d646e">Mockup over a real engine render</span></div>'''
    open(M + 'main.html', 'w', encoding='utf8').write(html)


def steps_page():
    w, h = 1180, 755
    a = Ink(cam, w, h)
    for i in range(-7, 8):
        a.line((i, .02, k), (i, .02, f + 2), '#ffffff', 1, .30)
    for j in range(0, 10):
        z = min(k + j, f + 2)
        a.line((-7, .02, z), (7, .02, z), '#ffffff', 1, .30)
    a.poly([(l, .02, f), (r, .02, f), (r, .02, k), (l, .02, k)], fill=ACC, fo=.28, w=3)
    a.label((0, 0, f), '9.0 m', dy=22); a.label((l, 0, (f + k) / 2), '6.0 m', dx=-42); a.cursor((r, 0, f))
    b = Ink(cam, w, h)
    b.poly([(l, H, f), (r, H, f), (r, H, k), (l, H, k)], fill=ACC, fo=.10, w=3)
    for p, q in (((l, 0, f), (l, H, f)), ((r, 0, f), (r, H, f)), ((l, 0, f), (r, 0, f))):
        b.line(p, q, w=3)
    b.arrow((r, H, f), (r, H + 1.5, f), 5); b.label((l, H / 2, f), '3.4 m', dx=-40); b.cursor((r, H, f), 16, -18)
    c = Ink(cam, w, h)
    x0, x1, y1 = -2.2, -1.0, 2.22
    c.poly([(l, 0, f), (r, 0, f), (r, H, f), (l, H, f)], fill=ACC, fo=.07, w=1.5, op=.7)
    c.poly([(x0, .02, f), (x1, .02, f), (x1, y1, f), (x0, y1, f)], fill=ACC, fo=.16, w=3)
    c.label(((x0 + x1) / 2, y1, f), '1.2 &times; 2.1 m'.replace('&times;', '×'), dy=-22)
    c.line((l, .9, f), (x0, .9, f), '#ffffff', 1.6, .9, '5 5'); c.label(((l + x0) / 2, .9, f), '2.3 m', dy=-1, size=14); c.cursor((x1 - .25, 1.0, f))
    d = Ink(cam_in, w, h)
    z = B + .3; t0, t1, u0, u1 = .35, 2.05, .13, 2.42
    d.poly([(t0, u0, z), (t1, u0, z), (t1, u1, z), (t0, u1, z)], fill=ACC, fo=.10, w=3)
    q = -2.6
    for x, y in ((t0, u0), (t1, u0), (t1, u1), (t0, u1)):
        d.line((x, y, z), (x, y, q), ACC, 2, .85, '7 6')
    d.poly([(t0, u0, q), (t1, u0, q), (t1, u1, q), (t0, u1, q)], w=2, op=.85)
    d.label(((t0 + t1) / 2, u1, z), 'Tunnel 7.0 m', dy=-26, hot=True); d.cursor((1.2, 1.2, z))
    cards = [('s0', a, '1', 'Press 1, drag on the ground', 'Grid and sizes show only where you draw. Type a number to set one exactly.', 'Room', ['Built', 'Rock']),
             ('s1', b, '2', 'Move up, click', 'Walls and floor come with it. Every corner stays editable.', 'Room', ['Built', 'Rock']),
             ('s2', c, '3', 'Press 4, click a wall', 'The door sits on the floor and in the wall. No cutter to line up.', 'Opening', ['Door', 'Window', 'Arch']),
             ('s3', d, '4', 'Drag an opening into the rock', 'One cut goes through brick and rock. Keep dragging and it is a tunnel.', 'Opening', ['Door', 'Window', 'Arch'])]
    icons = {'Room': 'brick-wall', 'Opening': 'door-open'}
    out = ''
    for img, ink, num, title, sub, name, opts in cards:
        chips = ''.join(f'<span style="padding:3px 11px;border-radius:5px;{"background:"+ACC+";color:#fff" if i==0 else "color:#a9b0ba"}">{o}</span>' for i, o in enumerate(opts))
        out += f'''<div><div style="position:relative;width:{w}px;height:{h}px;background:url({img}.png);border-radius:10px;overflow:hidden">{ink.svg()}
<div class="float row" style="left:50%;transform:translateX(-50%);top:14px;height:42px;padding:0 14px;gap:14px;font-size:14.5px">{ic(icons[name],18,ACC)}<b style="font-weight:600">{name}</b><span style="width:1px;height:20px;background:#33383f"></span><span class="row" style="gap:4px">{chips}</span></div></div>
<div class="row" style="gap:16px;padding:14px 4px 0"><span style="font-size:23px;font-weight:600">{title}</span></div><div class="dim" style="font-size:17px;padding:3px 4px 0;color:#a3aab4">{sub}</div></div>'''
    html = f'''<!doctype html><meta charset=utf-8><style>{CSS} body{{width:2460px;height:1790px;padding:36px;overflow:hidden}}</style>
<div class="row" style="align-items:baseline;gap:20px;margin-bottom:24px"><span style="font-size:33px;font-weight:600">Room, door and tunnel in 6 actions, all in the view</span><span style="font-size:18px;color:#8d949e;margin-left:auto">Mockup over real engine renders</span></div>
<div style="display:grid;grid-template-columns:{w}px {w}px;gap:28px 28px">{out}</div>'''
    open(M + 'steps.html', 'w', encoding='utf8').write(html)


main_page(); steps_page()
