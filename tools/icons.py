#!/usr/bin/env python3
"""Move inline data: SVG icons of UI/index.html into UI/icons/*.svg (run after copying a new prototype)."""
import re, pathlib, urllib.parse, hashlib
ui = pathlib.Path(__file__).resolve().parent.parent / 'UI'
(ui / 'icons').mkdir(exist_ok=True)
def out(m):
    svg = urllib.parse.unquote(m.group(1))
    name = 'ic_' + hashlib.sha1(svg.encode()).hexdigest()[:8] + '.svg'
    (ui / 'icons' / name).write_text(svg, encoding='utf-8')
    return f'url("icons/{name}")'
p = ui / 'index.html'
s, n = re.subn(r'url\("data:image/svg\+xml,([^"]*)"\)', out, p.read_text(encoding='utf-8'))
p.write_text(s, encoding='utf-8')
print(n, 'icons moved')

# icons.js: the same drawings as inline SVG text, used by bridge.js inside the plugin
import json
(ui / 'icons.js').write_text('window.WDICONS=' + json.dumps({f.name: f.read_text(encoding='utf-8') for f in sorted((ui / 'icons').glob('*.svg'))}) + ';\n', encoding='utf-8')
