#!/usr/bin/env python3
"""The Browse screen's letters and icons as coverage pictures: prog/browse_fonts.h. Inter (OFL).
  python3 tools/gen_browse_fonts.py ICONS.png   (tools/browse_icons.py)"""
import os, sys
from title_letters import combine, with_letters
from PIL import Image, ImageDraw, ImageFont
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from browse_icons import ICONS, CELL, COLS
H = os.path.dirname(os.path.abspath(__file__)); FONT = os.path.join(H, '../deps/docs/az-mods-2/redesign-claude-2026-12-26/fonts/InterVar.woff2')
A = [*range(32, 127)]; D = [ord(c) for c in '0123456789:.-+%±−']
# a title may be in any language Inter has: Latin with its extensions, Vietnamese, Greek, Cyrillic
WIDE = A + [*range(0xa0, 0x250)] + [*range(0x370, 0x530)] + [*range(0x1e00, 0x1f00)] + [*range(0x2010, 0x2027)] + [0x2030, 0x2032, 0x2033, 0x2039, 0x203a, 0x20ac, 0x2122, 0x2190, 0x2191, 0x2192, 0x2193, 0x2212, 0x221e, 0x2260, 0x2605, 0x2606, 0x2764, 0x266a, 0x266b]
# name, px, weight, letters, digits all of one width
S = [('T24', 24, 620, WIDE, 0), ('T19', 19, 620, WIDE, 0), ('H15', 15, 600, A, 1), ('C14', 14, 550, A, 1), ('U14', 14, 600, A, 1), ('U14B', 14, 650, A, 1), ('P14', 14, 750, A, 1),
     ('B23', 23, 600, D, 1), ('B18', 18, 600, D, 1), ('N20', 20, 550, D, 1), ('K21', 21, 650, A, 1), ('K21B', 21, 750, A, 1), ('X12', 12, 750, A, 1), ('S12', 12, 550, A, 1), ('D13', 13, 550, A, 1), ('D13B', 13, 700, A, 1),
     ('K19', 19, 650, A, 1), ('K19B', 19, 750, A, 1), ('M31', 31, 500, D, 1), ('B26', 26, 600, D, 1), ('B17', 17, 600, D, 1), ('Q15', 15, 750, A, 1), ('L16', 16, 650, A, 1), ('N17', 17, 750, A, 1), ('N20B', 20, 750, A, 1),
     ('F16', 16, 600, A, 1), ('F17', 17, 600, A, 1), ('F22', 22, 600, D, 1), ('F44', 44, 600, D, 1), ('F24', 24, 600, D, 1), ('F19', 19, 600, A, 0), ('F21', 21, 600, A, 1), ('F18', 18, 650, A, 1), ('K20', 20, 650, A, 1),
     ('E26', 26, 650, A, 0), ('E18', 18, 520, A, 0),
     # the deck's font size button: small and large rows
     ('T21', 21, 620, WIDE, 0), ('T28', 28, 620, WIDE, 0), ('T22', 22, 620, WIDE, 0), ('N18', 18, 550, D, 1), ('N23', 23, 550, D, 1), ('B20', 20, 600, D, 1), ('B16', 16, 600, D, 1), ('B27', 27, 600, D, 1), ('B21', 21, 600, D, 1), ('K23', 23, 650, A, 1), ('K23B', 23, 750, A, 1),
     # the small windows over the list and the keyboard of SEARCH
     ('W28', 28, 560, A + [0x2019, 0x201d], 0), ('W21', 21, 650, A, 0), ('W16', 16, 560, WIDE, 0), ('W20', 20, 600, A + [0x2019, 0x201d], 0)]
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
            g = Image.new('L', (w + 2, h + 2)); ImageDraw.Draw(g).text((1 - b[0], 1 - b[1]), c, 255, font=f)
            bb = g.getbbox() or (0, 0, 1, 1) # no empty rows: a long list is a lot of letters
            g = g.crop(bb); blob += g.tobytes(); tabs.append((cp, off, g.width, g.height, dx - 1 + bb[0], b[1] - 1 - asc + bb[1], adv))
        else: tabs.append((cp, 0, 0, 0, 0, 0, adv))
    fonts.append((name, px, first, len(tabs) - first))
fonts, tabs = combine(fonts, tabs)
# Direct indices for the common Latin, Greek and Cyrillic ranges. All
# wide faces share this repertoire. A lookup still verifies the scalar.
index = {row[0]: i for i, row in enumerate(tabs[:fonts[0][3]])}
with open(os.path.join(H, '../prog/title_index.h'), 'w') as o:
    o.write('/* Inter wide face indices from tools/gen_browse_fonts.py, zero for gaps */\n')
    o.write('static const unsigned short ns_wide_index[0x530 - 0xa0] = {\n')
    for cp in range(0xa0, 0x530, 16):
        o.write('    ' + ','.join(str(index.get(i, 0)) for i in range(cp, cp + 16)) + ',\n')
    o.write('};\n')
im = Image.open(sys.argv[1]).convert('L'); ic = []
for i, (n, s, _) in enumerate(ICONS): x, y = i % COLS * CELL, i // COLS * CELL; ic.append((n, len(blob), s)); blob += im.crop((x, y, x + s, y + s)).tobytes()
with open(os.path.join(H, '../prog/browse_fonts.h'), 'w') as o:
    o.write('/* made by tools/gen_browse_fonts.py: Inter (SIL Open Font License 1.1) and the design\'s icons */\n#include "deck_font.h"\ntypedef ns_glyph bglyph; /* dy: from the baseline */\n')
    o.write('enum { %s, BF_N };\nstatic const struct { int px, first, n; } BFONT[BF_N] = { %s };\n' % (', '.join(f[0] for f in fonts), ', '.join('{%d,%d,%d}' % f[1:] for f in fonts)))
    o.write('static const struct { int off, s; } BICON[] = { %s };\nenum { %s, BI_N };\n' % (', '.join('{%d,%d}' % i[1:] for i in ic), ', '.join('BI_' + i[0] for i in ic)))
    o.write('static const bglyph BGLYPH[%d] = {\n' % len(tabs) + ''.join('{%d,%d,%d,%d,%.2ff,%.2ff,%.2ff},' % t + ('\n' if i % 8 == 7 else '') for i, t in enumerate(tabs)) + '};\n')
    o.write('static const unsigned char BBITS[%d] = {\n' % len(blob) + '\n'.join(','.join(map(str, blob[i:i + 64])) + ',' for i in range(0, len(blob), 64)) + '\n};\n')
print(len(tabs), 'glyphs', len(blob), 'bytes', [(f[0], f[3]) for f in fonts])
