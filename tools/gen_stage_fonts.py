#!/usr/bin/env python3
"""The letters of the BEAT FX panel and of GRID ADJUST as coverage pictures: prog/stage_fonts.h. Inter (OFL).   python3 tools/gen_stage_fonts.py"""
import os
from PIL import Image, ImageDraw, ImageFont
H = os.path.dirname(os.path.abspath(__file__)); FONT = os.path.join(H, '../deps/docs/az-mods-2/redesign-claude-2026-12-26/fonts/InterVar.woff2')
A = [*range(32, 127)]; D = [ord(c) for c in ' 0123456789/-.%']
# name, px, weight, letters, digits all of one width: as in the pictures (tests/win/fonts.py, tools/gen_browse_fonts.py)
S = [('Z24', 24, 620, A, 0), ('Z19', 19, 620, D, 0), ('Z38', 38, 660, D, 0), ('Z13', 13, 550, A, 1), ('Z13B', 13, 700, A, 1), ('Z16', 16, 600, A, 1), ('Z18', 18, 650, A, 1), ('Z16B', 16, 650, A, 1), ('Z15', 15, 620, A, 0),
     ('Z21', 21, 650, A, 0), ('Z20', 20, 600, A, 0)]
blob = bytearray(); tabs = []; fonts = []
for name, px, wt, cps, tab in S:
    f = ImageFont.truetype(FONT, px, layout_engine=ImageFont.Layout.BASIC); f.set_variation_by_axes([wt, 0]); asc = f.getmetrics()[0]
    big = ImageFont.truetype(FONT, px * 16, layout_engine=ImageFont.Layout.BASIC); big.set_variation_by_axes([wt, 0])
    dw = max(big.getlength(c) for c in '0123456789') / 16; first = len(tabs)
    for cp in sorted(set(cps)):
        c = chr(cp); b = f.getbbox(c); adv = big.getlength(c) / 16; w, h = b[2] - b[0], b[3] - b[1]; dx = b[0]
        if tab and c.isdigit(): dx += (dw - adv) / 2; adv = dw
        off = len(blob)
        if w > 0 and h > 0:
            g = Image.new('L', (w + 2, h + 2)); ImageDraw.Draw(g).text((1 - b[0], 1 - b[1]), c, 255, font=f)
            bb = g.getbbox() or (0, 0, 1, 1); g = g.crop(bb); blob += g.tobytes(); tabs.append((cp, off, g.width, g.height, dx - 1 + bb[0], b[1] - 1 - asc + bb[1], adv))
        else: tabs.append((cp, 0, 0, 0, 0, 0, adv))
    fonts.append((name, px, first, len(tabs) - first))
with open(os.path.join(H, '../prog/stage_fonts.h'), 'w') as o:
    o.write('/* made by tools/gen_stage_fonts.py: Inter (SIL Open Font License 1.1) */\ntypedef struct { unsigned short cp; int off; unsigned char w, h; float dx, dy, adv; } zglyph; /* dy: from the baseline */\n')
    o.write('enum { %s, ZF_N };\nstatic const struct { int px, first, n; } ZFONT[ZF_N] = { %s };\n' % (', '.join(f[0] for f in fonts), ', '.join('{%d,%d,%d}' % f[1:] for f in fonts)))
    o.write('static const zglyph ZGLYPH[%d] = {\n' % len(tabs) + ''.join('{%d,%d,%d,%d,%.2ff,%.2ff,%.2ff},' % t + ('\n' if i % 8 == 7 else '') for i, t in enumerate(tabs)) + '};\n')
    o.write('static const unsigned char ZBITS[%d] = {\n' % len(blob) + '\n'.join(','.join(map(str, blob[i:i + 64])) + ',' for i in range(0, len(blob), 64)) + '\n};\n')
print(len(tabs), 'glyphs', len(blob), 'bytes')
