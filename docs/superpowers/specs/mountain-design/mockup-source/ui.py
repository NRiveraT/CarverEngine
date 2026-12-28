"""Pieces of the mockup pages. Look and sizes come from the approved level tool mockup (docs/superpowers/specs/carver-tools/mockup-source/draw.py)."""
import json, math, os
from cam import Cam
D = os.path.dirname(os.path.abspath(__file__)).replace('\\', '/') + '/'; IC = json.load(open(D + 'icons.json')); ACC = '#3fa0ff'; ORA = '#f0a63c'; GRN = '#57c17a'; DIM = '#8d949e'


def ic(name, size=18, color='inherit'): return f'<i style="font-size:{size}px;color:{color}">&#{IC[name]};</i>'


CSS = f'''
@font-face{{font-family:LC;src:url("file:///{D}lucide.ttf")}}
*{{box-sizing:border-box;margin:0;padding:0}}
body{{font-family:"Segoe UI",sans-serif;color:#dfe3e8;background:#16181b;-webkit-font-smoothing:antialiased;width:2560px;height:1440px;overflow:hidden}}
i{{font-family:LC;font-style:normal;line-height:1;display:inline-block;vertical-align:middle}}
svg text{{font-family:"Segoe UI"}}
.dim{{color:#8d949e}} .abs{{position:absolute}}
.float{{position:absolute;background:rgba(23,25,29,.93);border-radius:9px;box-shadow:0 6px 22px rgba(0,0,0,.28)}}
.row{{display:flex;align-items:center}}
kbd{{font:600 12px "Segoe UI";color:#aab1bb;background:#2b2f35;border-radius:4px;padding:1px 6px;min-width:20px;text-align:center}}
b{{font-weight:600}}
pre{{font:12.5px/20px Consolas,monospace;color:#c9d1d9}}
'''


class Ink:
    """SVG over a picture, points given in the person's own space or in pixels."""

    def __init__(s, cam, put): s.c, s.put, s.o = cam, put, []; s.w, s.h = cam.w, cam.h

    def p(s, q): x, y, _ = s.c.px(s.put(q)); return x, y

    def raw(s, t): s.o.append(t)

    def path(s, pts, col=ACC, w=2.5, op=1, dash='', fill='none', fo=1, close=False):
        d = 'M' + ' L'.join('%.1f %.1f' % (x, y) for x, y in pts) + (' Z' if close else '')
        s.o.append(f'<path d="{d}" fill="{fill}" fill-opacity="{fo}" stroke="{col}" stroke-width="{w}" stroke-opacity="{op}" stroke-linejoin="round" stroke-linecap="round" {f"stroke-dasharray={chr(34)}{dash}{chr(34)}" if dash else ""}/>')

    def dot(s, x, y, r=7, fill='#fff', col=ACC, w=2.5, op=1): s.o.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="{r}" fill="{fill}" stroke="{col}" stroke-width="{w}" opacity="{op}"/>')

    def tag(s, x, y, t, size=15, bg='#17191d', fo=.92, col='#fff', anchor='middle', weight=600):
        w = len(t) * size * .535 + 20; h = size + 13; x0 = {'middle': x - w / 2, 'start': x, 'end': x - w}[anchor]
        s.o.append(f'<rect x="{x0:.1f}" y="{y-h/2:.1f}" width="{w:.1f}" height="{h}" rx="5" fill="{bg}" fill-opacity="{fo}"/><text x="{x0+w/2:.1f}" y="{y+size*.35:.1f}" font-size="{size}" fill="{col}" text-anchor="middle" font-weight="{weight}">{t}</text>')

    def cursor(s, x, y, k=1.5): s.o.append(f'<g transform="translate({x:.1f},{y:.1f}) scale({k})"><path d="M0 0 L0 17 L4.4 13.2 L7.3 19.8 L10.2 18.5 L7.4 12.1 L13 11.8 Z" fill="#fff" stroke="#111" stroke-width="1.2" stroke-linejoin="round"/></g>')

    def arrow(s, a, b, w=3.5, col=ACC):
        (x, y), (u, v) = a, b; an = math.atan2(v - y, u - x); L = 13; e = (u - L * .6 * math.cos(an), v - L * .6 * math.sin(an))
        s.o.append(f'<line x1="{x:.1f}" y1="{y:.1f}" x2="{e[0]:.1f}" y2="{e[1]:.1f}" stroke="#fff" stroke-width="{w+3}" stroke-opacity=".85" stroke-linecap="round"/><line x1="{x:.1f}" y1="{y:.1f}" x2="{e[0]:.1f}" y2="{e[1]:.1f}" stroke="{col}" stroke-width="{w}" stroke-linecap="round"/>')
        q = [(u, v)] + [(u - L * 1.35 * math.cos(an + k), v - L * 1.35 * math.sin(an + k)) for k in (.48, -.48)]
        s.o.append('<polygon points="%s" fill="%s" stroke="#fff" stroke-width="1.6"/>' % (' '.join('%.1f,%.1f' % e for e in q), col))

    def svg(s): return f'<svg class="abs" style="left:0;top:0" width="{s.w}" height="{s.h}" viewBox="0 0 {s.w} {s.h}">' + ''.join(s.o) + '</svg>'


def tool(icon, name, key='', on=False, info=''):
    bg = f'background:{ACC};color:#fff;' if on else ''; k = f'<kbd style="{"background:rgba(255,255,255,.25);color:#fff" if on else ""}">{key}</kbd>' if key else ''
    return f'<div class="row" style="height:36px;padding:0 9px;border-radius:6px;gap:10px;{bg}">{ic(icon,18)}<span style="flex:1;font-size:14.5px">{name}</span>{f"<span class=dim style=font-size:13px>{info}</span>" if info else ""}{k}</div>'


def head(t): return f'<div class="dim" style="font-size:11.5px;letter-spacing:.7px;padding:11px 9px 4px">{t}</div>'


SEP = '<span style="width:1px;height:22px;background:#33383f"></span>'


def strip(items): return ''.join(f'<span class="row" style="gap:7px;font-size:14.5px;white-space:nowrap">{x}</span>' if x != '|' else SEP for x in items)


def hints(pairs): return ' <span style="color:#4b525b">&nbsp;|&nbsp;</span> '.join(f'<b>{a}</b> <span class="dim">{b}</span>' for a, b in pairs)


def out(icon, name, info='', on=False, depth=0, arrow='chevron-right', color=''):
    bg = 'background:#1f5fa8;' if on else ''
    return (f'<div class="row" style="height:31px;padding:0 12px 0 {10+depth*20}px;gap:8px;font-size:14.5px;border-radius:5px;{bg}">{ic(arrow,14,DIM) if arrow else "<span style=width:14px></span>"}'
            f'{ic(icon,16,color or ("#fff" if on else "#a9b0ba"))}<span style="flex:1;white-space:nowrap">{name}</span><span style="font-size:13px;color:{"#cfe3fb" if on else DIM};white-space:nowrap">{info}</span></div>')


def field(name, html, w=104): return f'<div class="row" style="height:36px;font-size:14.5px"><span class="dim" style="width:{w}px">{name}</span><span class="row" style="flex:1;gap:7px">{html}</span></div>'


def box(t, w='flex:1', hot=False): return f'<span style="{w};background:#282c31;border-radius:5px;padding:5px 10px;white-space:nowrap;{f"box-shadow:inset 0 0 0 1.5px {ACC};color:#fff" if hot else ""}">{t}</span>'


def topbar(level, saved): return f'''<div class="row" style="height:46px;background:#1b1d21;padding:0 16px;gap:26px;font-size:14.5px;position:relative">
 <span>File</span><span>Edit</span><span>View</span><span>Window</span><span class="row dim" style="gap:9px;margin-left:20px"><b style="color:#dfe3e8">{level}</b> {saved}</span>
 <span class="row abs" style="left:1008px;gap:9px;background:#2a7d3f;color:#fff;border-radius:6px;padding:5px 20px 6px">{ic('play',15)}Play</span>
 <span class="row abs" style="right:16px;gap:20px;color:#a9b0ba">{ic('undo-2')}{ic('redo-2')}{ic('save')}</span></div>'''


def status(left, note): return f'''<div class="row abs" style="left:0;top:1412px;width:2560px;height:28px;background:#1b1d21;border-top:1px solid #101214;padding:0 16px;font-size:13px;gap:26px" >{left}<span style="flex:1"></span><span class="dim">Assets &nbsp;Ctrl+Space</span><span class="dim">Log</span><span class="dim">Stats</span><span style="color:#e3b35c">{note}</span></div>'''


def json_html(text, hot=()):
    """The file as it stands on disk, with the changed lines marked."""
    import re, html
    r = []
    for i, l in enumerate(text.rstrip('\n').split('\n')):
        t = html.escape(l, quote=False); t = re.sub(r'"([^"]+)"(\s*:)', r'<span style="color:#7fb8f0">"\1"</span>\2', t); t = re.sub(r'(:\s*)("[^"]*")', r'\1<span style="color:#a5d6a7">\2</span>', t); t = re.sub(r'(:\s*)(-?[\d.]+|true|false)', r'\1<span style="color:#f2c37b">\2</span>', t)
        on = any(h in l for h in hot); r.append(f'<div style="padding:0 8px;{f"background:rgba(63,160,255,.20);box-shadow:inset 3px 0 0 {ACC}" if on else ""}">{t or " "}</div>')
    return '<pre>' + ''.join(r) + '</pre>'
