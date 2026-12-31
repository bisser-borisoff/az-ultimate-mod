# AZ Ultimate

**A cleaner, faster screen for the XDJ-AZ.** Text you can read at a glance, a clear view of where you are in the track, and smooth waveforms.

A community mod for [AZ-MODS](https://github.com/Kyle-Hosman/xdj-az-mods) by Kyle Hosman, made by the DJ b.sr.

![Two decks playing: waveforms, a phrase ring for each deck, hot cues with names, and the whole track in phrase colors](shots/waveform.png)

> **Status: in testing, no download yet.** This repository holds the source. The first release will appear under [Releases](../../releases) when it has passed our long tests on real decks. Please do not play a set with a version you built yourself.

## What it does

**Always know where you are**
- A ring on each deck counts down the bars of the current phrase and names the next one.
- Vocals and phrases are marked ahead on the waveform and on the overview of the whole track.
- A sign between the decks shows how well their beats match.

**Mix by phrases (Phrase Pilot)**
- **SHIFT + pad** arms a hot cue. It fires in sync when the other deck's phrase ends.
- **SEARCH** repeats the current phrase or skips the next one while you play.
- **TRACK SEARCH** jumps from phrase to phrase.
- Prefer the original buttons? Switch each one back in SHORTCUT.

![A hot cue is armed and counts down to the drop on the other deck. The callout is from the demo video](shots/armed-cue.png)

**Find the next track faster**
- New BROWSE, INFO, SOURCE and SHORTCUT screens in the same design.
- Touch the small waveform in the list to hear a track before you load it, with LINK CUE on.
- Rate a track with stars while you play.

![The BROWSE screen with waveforms, keys, BPM and ratings](shots/browse.png)

**Precision BPM**
- Two decimals on the deck, and a tempo fader that lands more easily on whole BPMs. Off until you switch it on.

## What you need

- An XDJ-AZ with [AZ-MODS](https://github.com/Kyle-Hosman/xdj-az-mods) 1.2.3 or newer and its firmware 2.01. We test with AZ-MODS 1.2.9.
- On a deck program it does not know, AZ Ultimate keeps to the stock screen for everything that depends on it.

**Cloud Library is not supported.** If you rely on it, please keep the standard AlphaTheta screen.

## Is it safe for my deck?

No mod can promise that nothing goes wrong, so here is what this one does and does not do.

- **The drawing runs in its own program**, on top of the stock screen. If that program stops, the stock screen is still underneath.
- **It does not install firmware** and does not change the boot, clocks, heat limits or display modes.
- **It does not process or change the audio signal**, and it takes no real-time priority.
- **It keeps its working files in memory.** They are gone when you power off. Its settings are saved by AZ-MODS.
- **It has one hook in the deck's program**, on the tempo function, for Precision BPM. Phrase Pilot also calls the deck's own beat jump, play and hot cue functions.
- **Sign-in pages stay the deck's own.**

To go back, switch AZ Ultimate off in MOD MENU.

## Streaming tracks

The deck works out phrases for Beatport, TIDAL and Apple Music tracks by itself, a few seconds after you load one. It looks at the waveform and the beats, nothing else.

It does this with small models that we trained ourselves. They learned from the phrases that rekordbox had made for the tracks in b.sr's own library. The model files (`prog/astra_weights.h` and `prog/phrases_wave_weights.h`) hold only numbers: no tracks, names, sound or rekordbox code. The places are estimates and can be wrong.

To build without them, use `WAVE_PHRASES=0 sh build-prog.sh`.

## Beta testers

We are looking for a few people who play on an XDJ-AZ in different ways. Tell us in the AZ-MODS Discord how you use yours.

## Build

You need Docker and the [AZ-MODS SDK](https://github.com/Kyle-Hosman/az-mods-sdk).

```sh
git clone https://github.com/Kyle-Hosman/az-mods-sdk deps/az-mods-sdk
deps/az-mods-sdk/tools/azmod-pack image       # the build container, once
sh build-prog.sh                              # the drawing program: assets/nextscreen
deps/az-mods-sdk/tools/azmod-pack build .     # the mod: out/next-screen.so
deps/az-mods-sdk/tools/azmod-pack package .   # both in one .azmod file, in dist/
```

| Folder | |
|---|---|
| the root | the mod that runs inside the deck's program: reads state, takes touches |
| `prog/` | the separate program that draws |
| `pilot/` | Phrase Pilot |
| `tools/` | scripts that made the letter and icon tables; they need Inter and are not part of the build |

Some comments point to notes and tests that are not in this repository. The tests need program files from the deck, which we may not share.

## License

[GPL-3.0-only](LICENSE), copyright (C) 2026 b.sr. Parts from others are listed in [THIRD-PARTY.md](THIRD-PARTY.md).

Thanks to Kyle Hosman for AZ-MODS, which makes all of this possible.

Not affiliated with AlphaTheta, Pioneer DJ or rekordbox. Trademarks belong to their owners.
