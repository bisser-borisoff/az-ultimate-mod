#!/usr/bin/env python3
"""The letters of the decks' cards (drawn by the processor), as coverage pictures: prog/card_fonts.h. Inter (OFL).
  python3 tools/gen_card_fonts.py ICONS.png   (tools/card_icons.html at scale 1)"""
import sys, os
from title_letters import combine, with_letters
from PIL import Image, ImageDraw, ImageFont
H = os.path.dirname(os.path.abspath(__file__)); FONT = os.path.join(H, '../deps/docs/az-mods-2/redesign-claude-2026-12-26/fonts/InterVar.woff2')
A = [*range(32, 127)]; WIDE = A + [*range(0xa0, 0x180)] + [*range(0x400, 0x460)] + [0x218, 0x219, 0x21a, 0x21b, 0x2013, 0x2014, 0x2018, 0x2019, 0x201c, 0x201d, 0x2026]
D = [ord(c) for c in '0123456789:.-+%']
S = [('C13', 13, 600, A), ('C13B', 13, 750, A), ('C14', 14, 550, WIDE), ('C14B', 14, 700, A), ('C15', 15, 600, WIDE), ('C16B', 16, 750, A), ('C19', 19, 600, D),
     ('C24', 24, 650, WIDE), ('C25', 25, 500, D), ('C26', 26, 600, D), ('C30B', 30, 750, D), ('C33', 33, 600, [ord(c) for c in '0123456789ABCDEFGm#b-']), ('C39', 39, 600, D), ('C50', 50, 500, D),
     ('C19W', 19, 650, WIDE), ('C44', 44, 600, D)] # the 4 DECK cards', added at the end: all above keeps its place
blob = bytearray(); tabs = []; fonts = []
for name, px, wt, cps in with_letters(S, WIDE):
    f = ImageFont.truetype(FONT, px, layout_engine=ImageFont.Layout.BASIC); f.set_variation_by_axes([wt, 0]); asc = f.getmetrics()[0]
    big = ImageFont.truetype(FONT, px * 16, layout_engine=ImageFont.Layout.BASIC); big.set_variation_by_axes([wt, 0]) # its steps, not rounded to whole pixels
    dw = max(big.getlength(c) for c in '0123456789') / 16; first = len(tabs); miss = f.getmask('\uffff').getbbox(), f.getlength('\uffff')
    for cp in sorted(set(cps)):
        c = chr(cp); b = f.getbbox(c); adv = big.getlength(c) / 16; w, h = b[2] - b[0], b[3] - b[1]; dx = b[0]
        if cp > 126 and (f.getmask(c).getbbox(), f.getlength(c)) == miss and bytes(f.getmask(c)) == bytes(f.getmask("\uffff")): continue
        if c.isdigit() and cp < 58: dx += (dw - adv) / 2; adv = dw
        off = len(blob)
        if w > 0 and h > 0:
            g = Image.new('L', (w + 2, h + 2)); ImageDraw.Draw(g).text((1 - b[0], 1 - b[1]), c, 255, font=f); blob += g.tobytes(); tabs.append((cp, off, w + 2, h + 2, dx - 1, b[1] - 1 - asc, adv))
        else: tabs.append((cp, 0, 0, 0, 0, 0, adv))
    fonts.append((name, px, first, len(tabs) - first))
fonts, tabs = combine(fonts, tabs)
im = Image.open(sys.argv[1]).convert('L'); ic = []
for n, x, w, h in (('LOOP', 0, 18, 13), ('NOTE', 30, 11, 14)): ic.append((n, len(blob), w, h)); blob += im.crop((x, 0, x + w, h)).tobytes()
with open(os.path.join(H, '../prog/card_fonts.h'), 'w') as o:
    o.write('/* made by tools/gen_card_fonts.py: Inter (SIL Open Font License 1.1) and design D\'s icons */\n#include "deck_font.h"\ntypedef ns_glyph cglyph; /* dy: from the baseline */\n')
    o.write('enum { %s, C_N };\nstatic const struct { int px, first, n; } CFONT[C_N] = { %s };\n' % (', '.join(f[0] for f in fonts), ', '.join('{%d,%d,%d}' % f[1:] for f in fonts)))
    o.write('static const struct { int off, w, h; } CICON[] = { %s };\nenum { %s };\n' % (', '.join('{%d,%d,%d}' % i[1:] for i in ic), ', '.join('CI_' + i[0] for i in ic)))
    o.write('static const cglyph CGLYPH[%d] = {\n' % len(tabs) + ''.join('{%d,%d,%d,%d,%.2ff,%.2ff,%.2ff},' % t + ('\n' if i % 8 == 7 else '') for i, t in enumerate(tabs)) + '};\n')
    o.write('static const unsigned char CBITS[%d] = {\n' % len(blob) + '\n'.join(','.join(map(str, blob[i:i + 64])) + ',' for i in range(0, len(blob), 64)) + '\n};\n')
print(len(tabs), 'glyphs', len(blob), 'bytes', [(f[0], f[3]) for f in fonts])
