"""Common Inter coverage for deck, list, header and INFO titles."""
# Greek, Cyrillic and Greek Extended. The individual rasterizers already
# discard code points for which this copy of Inter has no glyph.
ORIGINAL = set(range(0x370, 0x530)) | set(range(0x1f00, 0x2000))
# Give every name the same Latin (including Vietnamese), punctuation,
# currency, arrows and common signs. Leave firmware faces on the player.
LETTERS = (ORIGINAL | set(range(0xa0, 0x250)) | set(range(0x1e00, 0x1f00)) |
           set(range(0x2010, 0x2060)) | set(range(0x20a0, 0x20c1)) |
           set(map(ord, "№™℗℠℞ℓ℮℃℉⅓⅔⅛⅜⅝⅞←↑→↓↔↕↗↘↙↖⇒−∞≠≈≤≥√∑∫∂∆∏∙∕★☆♥❤♡♪♫♬♭♯♮✓✔✕✖●○■□▲▼▶◀◊◆◇⚡")))


def with_letters(specs, wide):
    # Render additions last to preserve every original mask and byte offset.
    return specs + [(face, px, weight, group.difference(wide), *options)
                    for group in (ORIGINAL, LETTERS - ORIGINAL)
                    for face, px, weight, chars, *options in specs if chars is wide]


def combine(fonts, glyphs):
    # One sorted index per face so the painters still do just one lookup.
    by_face = {}
    for face, px, start, n in fonts:
        by_face.setdefault((face, px), []).extend(glyphs[start:start+n])
    result, index = [], []
    for (face, px), rows in by_face.items():
        result.append((face, px, len(index), len(rows)))
        index.extend(sorted(rows))
    return result, index
