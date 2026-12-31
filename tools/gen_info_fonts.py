#!/usr/bin/env python3
"""The INFO panel's letters as coverage pictures: prog/info_fonts.h. Inter (OFL).   python3 tools/gen_info_fonts.py"""
import os
from title_letters import combine, with_letters
from PIL import Image, ImageDraw, ImageFont
H = os.path.dirname(os.path.abspath(__file__)); FONT = os.path.join(H, '../deps/docs/az-mods-2/redesign-claude-2026-12-26/fonts/InterVar.woff2')
A = [*range(32, 127)]; D = [ord(c) for c in '0123456789.']
# the cards' letters, and Greek
WIDE = A + [*range(0xa0, 0x180)] + [*range(0x384, 0x3cf)] + [*range(0x400, 0x460)] + [0x218, 0x219, 0x21a, 0x21b, 0x2013, 0x2014, 0x2018, 0x2019, 0x201c, 0x201d, 0x2026]
A = A + [0x2026]
# name, px, weight, letters, digits all of one width
S = [('T27', 27, 680, WIDE, 1), ('T23', 23, 680, WIDE, 1), ('T20', 20, 680, WIDE, 1), ('A20', 20, 560, WIDE, 1), ('A18', 18, 560, WIDE, 1), ('L16', 16, 500, WIDE, 1), ('L15', 15, 500, WIDE, 1), ('V17', 17, 615, WIDE, 1),
     ('S15', 15.5, 560, A, 1), ('F15', 15.5, 600, A, 1), ('B14', 14, 550, A, 1), ('V24', 24, 620, WIDE, 1), ('V23', 23, 620, A, 1), ('V21', 21, 620, WIDE, 1), ('D19', 19.2, 620, D, 1), ('D17', 16.8, 620, D, 1),
     ('N26', 26, 700, D, 1), ('N26L', 26, 600, D, 1), ('B19', 19, 700, A, 1), ('E26', 26, 650, A, 1), ('E18', 18, 520, A, 1)]
blob = bytearray(); tabs = []; fonts = []
for name, px, wt, cps, tab in with_letters(S, WIDE):
    f = ImageFont.truetype(FONT, px, layout_engine=ImageFont.Layout.BASIC); f.set_variation_by_axes([wt, 0]); asc = f.getmetrics()[0]
    big = ImageFont.truetype(FONT, px * 16, layout_engine=ImageFont.Layout.BASIC); big.set_variation_by_axes([wt, 0])
    dw = max(big.getlength(c) for c in '0123456789') / 16; first = len(tabs); miss = f.getmask('\uffff').getbbox(), f.getlength('\uffff')
    for cp in sorted(set(cps)):
        c = chr(cp); b = f.getbbox(c); adv = big.getlength(c) / 16; w, h = b[2] - b[0], b[3] - b[1]; dx = b[0]
        if cp > 126 and (f.getmask(c).getbbox(), f.getlength(c)) == miss and bytes(f.getmask(c)) == bytes(f.getmask("\uffff")): continue
        if tab and c.isdigit() and cp < 58: dx += (dw - adv) / 2; adv = dw
        off = len(blob)
        if w > 0 and h > 0:
            g = Image.new('L', (int(w) + 2, int(h) + 2)); ImageDraw.Draw(g).text((1 - b[0], 1 - b[1]), c, 255, font=f)
            bb = g.getbbox() or (0, 0, 1, 1); g = g.crop(bb); blob += g.tobytes(); tabs.append((cp, off, g.width, g.height, dx - 1 + bb[0], b[1] - 1 - asc + bb[1], adv))
        else: tabs.append((cp, 0, 0, 0, 0, 0, adv))
    fonts.append((name, px, first, len(tabs) - first))
fonts, tabs = combine(fonts, tabs)
with open(os.path.join(H, '../prog/info_fonts.h'), 'w') as o:
    o.write('/* made by tools/gen_info_fonts.py: Inter (SIL Open Font License 1.1) */\n#include "deck_font.h"\ntypedef ns_glyph iglyph; /* dy: from the baseline */\n')
    o.write('enum { %s, IF_N };\nstatic const struct { float px; int first, n; } IFONT[IF_N] = { %s };\n' % (', '.join('I' + f[0] for f in fonts), ', '.join('{%gf,%d,%d}' % f[1:] if '.' in '%g' % f[1] else '{%d,%d,%d}' % f[1:] for f in fonts)))
    o.write('static const iglyph IGLYPH[%d] = {\n' % len(tabs) + ''.join('{%d,%d,%d,%d,%.2ff,%.2ff,%.2ff},' % t + ('\n' if i % 8 == 7 else '') for i, t in enumerate(tabs)) + '};\n')
    o.write('static const unsigned char IBITS[%d] = {\n' % len(blob) + '\n'.join(','.join(map(str, blob[i:i + 64])) + ',' for i in range(0, len(blob), 64)) + '\n};\n')
print(len(tabs), 'glyphs', len(blob), 'bytes', [(f[0], f[3]) for f in fonts])
