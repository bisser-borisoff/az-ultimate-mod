# Third-party parts

AZ Ultimate is GPL-3.0-only, see [LICENSE](LICENSE). These parts come from others.

| Part | Where | Origin and licence |
|---|---|---|
| Clock code | `prog/core/clock_set.h`, `prog/core/clock_tz.h` | AZ-MODS, copyright (C) 2026 Kyle Hosman, GPL-3.0-only, https://github.com/Kyle-Hosman/xdj-az-mods |
| Makefile (adapted from the SDK's template) | `Makefile` | AZ-MODS SDK, copyright (C) 2026 Kyle Hosman, GPL-3.0-only, https://github.com/Kyle-Hosman/az-mods-sdk |
| Letters, drawn into tables | `prog/*_fonts.h`, `prog/atlas*`, `prog/top_labels.h`, `splash_word.h`, `splash_credit.h`, `welcome_art.h` | Inter, copyright (c) 2016 The Inter Project Authors, SIL Open Font License 1.1, full text in [licenses/OFL-Inter.txt](licenses/OFL-Inter.txt), https://github.com/rsms/inter |
| X11 headers | `third_party/X11` | X.Org and others, permissive licences, stated in the files, https://gitlab.freedesktop.org/xorg |

The phrase models (`prog/astra_weights.h`, `prog/phrases_wave_weights.h`) are our own, trained on phrases that rekordbox had made for the tracks in b.sr's library. They hold no rekordbox code and no track data.

The mod builds against the AZ-MODS SDK and runs inside the AZ-MODS core. Neither is copied here in full.

No firmware, keys, fonts, artwork or program files of AlphaTheta or Pioneer DJ are in this repository.
The screenshots in `shots/` show AZ Ultimate running on an XDJ-AZ. Track names and covers in them belong to their owners.
