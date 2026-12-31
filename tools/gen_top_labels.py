#!/usr/bin/env python3
"""The top strip's fixed words as coverage pictures, set as the design sets them (Chrome, Inter): prog/top_labels.h.   python3 tools/gen_top_labels.py"""
import base64, os, subprocess, tempfile
from PIL import Image
H = os.path.dirname(os.path.abspath(__file__)); FONT = os.path.join(H, '../deps/docs/az-mods-2/redesign-claude-2026-12-26/fonts/InterVar.woff2')
CH = '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome'
# name, text, width of its place, height, px, weight, room in front (the lamp and its gap, the dot, the drawing), letter spacing in em
S = [('2', '2 Deck', 80, 36, 15.5, 600, 0), ('24', '2/4 Deck', 92, 36, 15.5, 600, 0), ('4', '4 Deck', 80, 36, 15.5, 600, 0), ('2ON', '2 Deck', 80, 36, 15.5, 680, 0), ('24ON', '2/4 Deck', 92, 36, 15.5, 680, 0), ('4ON', '4 Deck', 80, 36, 15.5, 680, 0),
     ('SMART', 'Smart Cue', 121, 36, 15.5, 600, 17), ('AHOT', 'Auto Hot Cue', 138, 36, 15.5, 600, 17), ('ACUE', 'Auto Cue', 106, 36, 15.5, 600, 17), ('CONT', 'Continue', 109, 36, 15.5, 600, 17), ('REC', 'REC', 82, 36, 16, 700, 19),
     ('USB1', 'USB 1', 92, 46, 16, 650, 35), ('USB2', 'USB 2', 92, 46, 16, 650, 35), ('COLUMNS', 'Column Edit', 110, 46, 15.5, 600, 0), ('RESET', 'Reset', 110, 46, 15.5, 600, 0), ('PREVIEW', 'Preview', 110, 46, 16, 600, 17),
     ('A14', 'A', 36, 46, 14, 600, 0), ('A17', 'A', 38, 46, 17, 600, 0), ('A21', 'A', 36, 46, 21, 600, 0), ('A14ON', 'A', 36, 46, 14, 680, 0), ('A17ON', 'A', 38, 46, 17, 680, 0), ('A21ON', 'A', 36, 46, 21, 680, 0)]
css = '@font-face{font-family:"Inter V";src:url(data:font/woff2;base64,%s) format("woff2");font-weight:100 900}body{margin:0;-webkit-font-smoothing:antialiased;background:#000;color:#fff;font-family:"Inter V";font-variant-numeric:tabular-nums;white-space:nowrap}div{position:absolute;left:0;display:flex;align-items:center;justify-content:center}i{flex:none;height:3px;align-self:flex-start;background:#f00}' % base64.b64encode(open(FONT, 'rb').read()).decode()
rows = ''.join('<div style="top:%dpx;width:%dpx;height:%dpx;font-size:%gpx;font-weight:%d;letter-spacing:%s"><i style="width:%dpx"></i>%s</div>' % (i * 60, w, h, px, wt, '0' if n == 'REC' else '-.005em', b, t) for i, (n, t, w, h, px, wt, b) in enumerate(S))
with tempfile.TemporaryDirectory() as d:
    open(d + '/l.html', 'w').write('<!DOCTYPE html><meta charset="utf-8"><style>%s</style>%s<script>document.fonts.load("600 15px \\"Inter V\\"")</script>' % (css, rows))
    subprocess.run([CH, '--headless=new', '--hide-scrollbars', '--disable-gpu', '--user-data-dir=' + d + '/p', '--force-device-scale-factor=1', '--window-size=200,%d' % (len(S) * 60 + 200), '--virtual-time-budget=3000', '--screenshot=' + d + '/l.png', 'file://' + d + '/l.html'], check=True, capture_output=True)
    im = Image.open(d + '/l.png').convert('RGB')
blob = bytearray(); tab = []
for i, (n, t, w, h, px, wt, b) in enumerate(S):
    g = im.crop((0, i * 60, w, i * 60 + h)); top = g.crop((0, 0, w, 1)).getchannel('R').tobytes(); at = next((x + 1 - v / 255 for x, v in enumerate(top) if v), 0) # where the room in front begins, to a fraction
    g = g.getchannel('G'); x0, y0, x1, y1 = g.getbbox(); g = g.crop((x0, y0, x1, y1)); tab.append((x0, y0, g.width, g.height, len(blob), at)); blob += g.tobytes()
with open(os.path.join(H, '../prog/top_labels.h'), 'w') as o:
    o.write('/* made by tools/gen_top_labels.py: Inter (SIL Open Font License 1.1). x, y in the word\'s place */\nenum { %s, TL_N };\n' % ', '.join('TL_' + s[0] for s in S))
    o.write('static const struct { unsigned char x, y, w, h; unsigned short off; float at; /* where the room in front of it begins */ } TLABEL[TL_N] = { %s };\n' % ', '.join('{%d,%d,%d,%d,%d,%.2ff}' % t for t in tab))
    o.write('static const unsigned char TLBITS[%d] = {\n' % len(blob) + '\n'.join(','.join(map(str, blob[i:i + 64])) + ',' for i in range(0, len(blob), 64)) + '\n};\n')
print(len(S), 'words', len(blob), 'bytes', tab[:4])
