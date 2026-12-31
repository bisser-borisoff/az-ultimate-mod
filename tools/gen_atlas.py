#!/usr/bin/env python3
"""Glyphs and icons of the new screen, as one 8-bit coverage picture: prog/atlas.bin and prog/atlas.h.
Inter (OFL) at the sizes the design D uses; the icons are design D's own SVGs, drawn by Chrome.
  python3 tools/gen_atlas.py ICONS.png   (ICONS.png: tools/icons.html at scale 1)"""
import sys, os
from PIL import Image, ImageDraw, ImageFont
H = os.path.dirname(os.path.abspath(__file__))
FONT = os.path.join(H, '../deps/docs/az-mods-2/redesign-claude-2026-12-26/fonts/InterVar.woff2')
#        name     px  weight characters (None: ASCII)
SETS = [('T13', 13, 650, None), ('T14', 14, 560, None), ('T15', 15, 650, None), ('T16', 16, 650, None), ('CUE', 15, 800, 'ABCDEFGH'),
        ('T18', 18, 700, None), ('T20', 20, 680, None), ('T21', 21, 700, None), ('T24', 24, 700, '0123456789/%-.,XPAD msLOPn'), ('T27', 27, 700, '0123456789/LOP-.'),
        ('T35', 35, 700, '0123456789-')]
ICONS = [('LOOP17', 0, 0, 23, 17), ('CHEV', 30, 0, 11, 18), ('LINK', 50, 0, 26, 16), ('LINKC', 80, 0, 26, 16), ('TRI', 110, 0, 7, 10), ('UP', 130, 0, 24, 17), ('UPO', 160, 0, 24, 17)]
# added later: placed after the icons, so that all above keeps its place in the picture
LATER = [('T25', 25, 650, '0123456789ABm#b')]
W = 1024
im = Image.new('L', (W, 1024)); x = y = 1; rowh = 0; out = []; icons = []
def place(g):
    global x, y, rowh
    if x + g.width + 1 > W: x, y, rowh = 1, y + rowh + 1, 0
    im.paste(g, (x, y)); r = (x, y); x += g.width + 1; rowh = max(rowh, g.height); return r
def fonts(sets):
  for name, px, wt, chars in sets:
      f = ImageFont.truetype(FONT, px, layout_engine=ImageFont.Layout.BASIC); f.set_variation_by_axes([wt, 0])
      asc, _ = f.getmetrics(); chars = chars or ''.join(chr(c) for c in range(32, 127)); dw = max(f.getlength(c) for c in '0123456789') if '0' in chars else 0
      gl = {}
      for c in dict.fromkeys(chars):
          b = f.getbbox(c); adv = f.getlength(c); w, h = max(b[2] - b[0], 0), max(b[3] - b[1], 0); dx = b[0]
          if c.isdigit(): dx += (dw - adv) / 2; adv = dw              # tabular figures
          if w and h:
              g = Image.new('L', (w + 2, h + 2)); ImageDraw.Draw(g).text((1 - b[0], 1 - b[1]), c, 255, font=f); p = place(g)
              gl[c] = (p[0], p[1], w + 2, h + 2, dx - 1, b[1] - 1 - asc, adv)
          else: gl[c] = (0, 0, 0, 0, 0, 0, adv)
      cap = -f.getbbox('H')[1] + asc if 'H' in chars else -f.getbbox(chars[0])[1] + asc
      out.append((name, px, cap, gl))
fonts(SETS)
sheet = Image.open(sys.argv[1]).convert('L')
for n, sx, sy, w, h in ICONS: p = place(sheet.crop((sx, sy, sx + w, sy + h))); icons.append((n, *p, w, h))
fonts(LATER)
# the BEAT FX tab's value: a size whose capitals are whole pixels high (15), so the letters need no bending to the pixels: their own widths, each digit its own
# step (not the widest one's), drawn 16 times as large and averaged
FINE = [('V21', 20.625, 600, '0123456789/.-')]
def natural(sets):
  for name, px, wt, chars in sets:
      f = ImageFont.truetype(FONT, px * 16, layout_engine=ImageFont.Layout.BASIC); f.set_variation_by_axes([wt, 0]); asc = f.getmetrics()[0]; gl = {}
      for c in chars:
          b = f.getbbox(c); x0, x1, y0, y1 = b[0] // 16, -(-b[2] // 16), (b[1] - asc) // 16, -(-(b[3] - asc) // 16)
          g = Image.new('L', ((x1 - x0) * 16, (y1 - y0) * 16)); ImageDraw.Draw(g).text((-x0 * 16, -y0 * 16 - asc), c, 255, font=f)
          g = g.resize((x1 - x0, y1 - y0), Image.BOX); p = place(g); gl[c] = (p[0], p[1], x1 - x0, y1 - y0, x0, y0, f.getlength(c) / 16)
      out.append((name, round(px), round(px * .7273), gl))
natural(FINE)
v = Image.new('L', (8 * 16, 14 * 16)); d = ImageDraw.Draw(v); q = [(6 * 16, 1.6 * 16), (1.6 * 16, 7 * 16), (6 * 16, 12.4 * 16)]; d.line(q, 255, 30) # the tab's and the handle's arrow, thin
for a, b in q: d.ellipse((a - 15, b - 15, a + 15, b + 15), 255)
icons.append(('CHEV2', *place(v.resize((8, 14), Image.BOX)), 8, 14))
Hh = 1
while Hh < y + rowh + 1: Hh *= 2
im = im.crop((0, 0, W, Hh)); open(os.path.join(H, '../prog/atlas.bin'), 'wb').write(im.tobytes()); im.save(os.path.join(H, '../out/atlas.png'))
b = im.tobytes(); open(os.path.join(H, '../prog/atlas_bits.h'), 'w').write('/* made by tools/gen_atlas.py from atlas.bin */\nstatic const unsigned char ATLAS_BITS[%d] = {\n' % len(b) + '\n'.join(','.join(map(str, b[i:i + 64])) + ',' for i in range(0, len(b), 64)) + '\n};\n')
with open(os.path.join(H, '../prog/atlas.h'), 'w') as o:
    o.write('/* made by tools/gen_atlas.py: Inter (SIL Open Font License 1.1) and design D\'s icons */\n#ifndef NS_ATLAS_H\n#define NS_ATLAS_H\n#define ATLAS_W %d\n#define ATLAS_H %d\n' % (W, Hh))
    o.write('typedef struct { short x, y, w, h; float dx, dy, adv; } glyph; /* dy: from the baseline */\ntypedef struct { int px, cap; glyph g[95]; } font;\nenum { %s, F_N };\n' % ', '.join('F_' + s[0] for s in out))
    o.write('static const font FONTS[F_N] = {\n')
    for name, px, cap, gl in out:
        o.write('{ %d, %d, {\n' % (px, cap) + ''.join('{%d,%d,%d,%d,%.2ff,%.2ff,%.2ff},' % gl.get(chr(c), (0, 0, 0, 0, 0, 0, 0)) + ('\n' if c % 6 == 0 else '') for c in range(32, 127)) + '} },\n')
    o.write('};\nenum { %s };\nstatic const short ICON[][4] = { %s };\n#endif\n' % (', '.join('I_' + i[0] for i in icons), ', '.join('{%d,%d,%d,%d}' % i[1:] for i in icons)))
print('atlas', W, Hh, 'used', y + rowh)
