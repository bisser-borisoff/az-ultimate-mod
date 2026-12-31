#!/usr/bin/env python3
"""The Browse screen's icons as white on black, one a cell of 72 x 72: python3 tools/browse_icons.py OUT.png PROFILE_DIR (Chrome renders).
The drawings are the approved design's own (docs/az-mods-2/browse-design/work/browse.js, A2.js)."""
import os, subprocess, sys
from PIL import Image
S = lambda b, w=1.8: ('<svg width="%d" height="%d" viewBox="0 0 24 24" fill="none" stroke="#fff" stroke-width="' + str(w) + '" stroke-linecap="round" stroke-linejoin="round" color="#fff">' + b + '</svg>')
FO = '<svg width="%d" height="%d" viewBox="0 0 24 24" fill="#fff"><path d="'
PL = '<path d="M9 6h11M9 12h11M9 18h11"/><path d="M4 4.500v3l2.200-1.500zM4 10.500v3l2.200-1.500zM4 16.500v3l2.200-1.500z" fill="currentColor" stroke-width="1"/>'
AR = '<circle cx="12" cy="8" r="4.500"/><path d="M3.500 20.500c1-4 4.500-5.500 8.500-5.500s7.500 1.500 8.500 5.500"/>'
AL = '<circle cx="12" cy="12" r="9"/><circle cx="12" cy="12" r="2.600"/><path d="M12 6.300A5.700 5.700 0 0 1 17.700 12"/>'
KE = '<rect x="2.500" y="4.500" width="19" height="15" rx="3.500"/><path d="M7 8v8M7 12.800c0-2.800 4.200-2.800 4.200.5S7 16.500 7 14M14.600 8.500l-.8 7.200M17.800 8.500l-.8 7.200M13.200 10.800h5.300M12.800 13.500h5.300" stroke-width="1.500"/>'
TR = '<ellipse cx="8" cy="17.500" rx="3.600" ry="2.900" fill="currentColor"/><path d="M11.600 17.500V3.500c.6 3.600 6 4.200 5 9.500"/>'
YE = '<rect x="3.500" y="5" width="17" height="15.500" rx="3"/><path d="M3.500 10h17M8 2.800v4M16 2.800v4"/><path d="M8 14h.01M12 14h.01M16 14h.01M8 17.200h.01M12 17.200h.01" stroke-width="2.400"/>'
HI = '<path d="M3.500 6.500v4.500h4.500"/><path d="M3.800 11A8.600 8.600 0 1 1 4 14.500"/><path d="M12 7.500V12l3.200 2.200"/>'
CO = '<rect x="3.500" y="3.500" width="6.500" height="17" rx="2"/><path d="M10 8.500l4.200-3.600a1.800 1.800 0 0 1 2.600.300l1.700 2a1.800 1.800 0 0 1-.300 2.600L10 16.500"/><path d="M15 13.500h3.700a1.800 1.800 0 0 1 1.800 1.800v3.400a1.800 1.800 0 0 1-1.800 1.800H6.500"/>'
TAG = '<path d="M3.500 5.500v6l9 9a1.800 1.800 0 0 0 2.500 0l5.500-5.500a1.800 1.800 0 0 0 0-2.500l-9-9h-6a2 2 0 0 0-2 2z"/><circle cx="8" cy="8" r="1.300" fill="currentColor"/>'
ST = 'M12 2.800l2.900 6 6.500.8-4.800 4.500 1.300 6.500L12 17.400l-5.900 3.200 1.300-6.500L2.600 9.600l6.500-.8z'
SE = '<circle cx="10.500" cy="10.500" r="6.500"/><path d="M15.500 15.500l5 5"/>'
BP = '<path d="M9 3.500h6l4 17H5z"/><path d="M11 16l6-9"/><path d="M6.500 16h11"/>'
ICONS = [ # name, size, drawing
 ('LIST25', 25, S(PL)), ('ARTIST25', 25, S(AR)), ('ALBUM25', 25, S(AL)), ('TRACK25', 25, S(TR)), ('KEY25', 25, S(KE)), ('HISTORY25', 25, S(HI)),
 ('MATCH25', 25, S('<circle cx="9" cy="14" r="6"/><circle cx="15" cy="10" r="6"/>')), ('FOLDER25', 25, S('<path d="M3 7.500a2 2 0 0 1 2-2h4.200l2.300 2.500H19a2 2 0 0 1 2 2V17a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"/>')),
 ('COLOR25', 25, S(CO)), ('DATE25', 25, S(YE)), ('BPM25', 25, S(BP)), ('SEARCH25', 25, S(SE)), ('TAG25', 25, S(TAG)),
 ('STAR25', 25, S('<path d="' + ST + '"/>', 1.7)),
 ('BANK25', 25, S('<path d="M10 5.500h10.500M10 11h10.500M14 16.500h6.500"/><path d="M4.500 4v3l2.200-1.500zM4.500 9.500v3l2.200-1.500z" fill="currentColor" stroke-width="1"/><circle cx="7" cy="17.500" r="4.200"/><path d="M5.600 19l2.800-2.800M6.300 16h2.200v2.200"/>', 1.7)),
 ('BIN27', 27, S('<path d="M4 6.500h16M9 6.500V4h6v2.500M6 6.500l1 14h10l1-14M10 10.500v6.500M14 10.500v6.500"/>')),
 ('LIST24', 24, S(PL)), ('ARTIST24', 24, S(AR)), ('ALBUM24', 24, S(AL)), ('KEY24', 24, S(KE)), ('HISTORY24', 24, S(HI)), ('DATE24', 24, S(YE)), ('NOTE24', 24, S(TR)),
 ('FOLDER24', 24, FO + 'M3 7.200a2 2 0 0 1 2-2h4.200l2.300 2.400H19a2 2 0 0 1 2 2V17a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"/></svg>'),
 ('OPEN24', 24, FO + 'M2.500 7a2 2 0 0 1 2-2h4.300l2.200 2.300h6.500a2 2 0 0 1 2 2V10H8.200a2.500 2.500 0 0 0-2.400 1.800L3.600 19a2 2 0 0 1-1.100-1.800zM8.300 11.500H22l-2.200 7a1.500 1.500 0 0 1-1.400 1H5.500l1.900-7.300a1 1 0 0 1 .9-.7z"/></svg>'),
 ('UPDOWN22', 22, S('<path d="M7.500 9.500L12 5l4.500 4.500M7.500 14.500L12 19l4.500-4.500"/>', 2.4)),
 ('PHONES30', 30, S('<path d="M4 15v-3a8 8 0 0 1 16 0v3"/><rect x="3" y="14" width="4.500" height="7" rx="2" fill="currentColor"/><rect x="16.500" y="14" width="4.500" height="7" rx="2" fill="currentColor"/>', 2.2)),
 ('TAG64', 64, S(TAG, 1.5)), ('STAR34', 34, S('<path d="' + ST + '"/>', 1.7)), ('STARF34', 34, S('<path d="' + ST + '" fill="currentColor"/>', 1.7)),
 ('CHECK24', 24, S('<path d="M4.500 12.800l5 5L20 6.500"/>', 3)), ('CLOCK24', 24, S('<circle cx="12" cy="12" r="8.800"/><path d="M12 7v5.300l3.400 2"/>')), ('BPM24', 24, S(BP)), ('STAR24', 24, S('<path d="' + ST + '"/>', 1.7)),
 ('FUNNEL18', 18, S('<path d="M3 4.200h18l-7 8.300v5.400l-4 2.600v-8z" fill="currentColor"/>', 2)),
]
CELL = 72; COLS = 8
if __name__ == '__main__':
    out, prof = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    h = '<body style="margin:0;background:#000">' + ''.join('<div style="position:absolute;left:%dpx;top:%dpx;line-height:0">%s</div>' % (i % COLS * CELL, i // COLS * CELL, d % (s, s)) for i, (n, s, d) in enumerate(ICONS))
    open(out + '.html', 'w').write(h)
    subprocess.run(['/Applications/Google Chrome.app/Contents/MacOS/Google Chrome', '--headless=new', '--hide-scrollbars', '--disable-gpu', '--user-data-dir=' + prof, '--force-device-scale-factor=1',
                    '--window-size=600,500', '--screenshot=' + out, 'file://' + out + '.html'], capture_output=True, timeout=90)
    print(Image.open(out).size)
