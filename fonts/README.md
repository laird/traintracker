# Fonts

The round screen uses a free look-alike of each city's transit typeface.
`tools/gen_fonts.py` turns these files into the anti-aliased bitmap font
packs that trackers download (`fnt-us`, `fnt-uk`). Which pack a city uses is
set in its entry in `lib/traincore/providers/registry.cpp` (`fontKey`).

| File | Font | Used for | Licence |
|---|---|---|---|
| `texgyreheros-regular.otf`, `texgyreheros-bold.otf` | TeX Gyre Heros, by GUST e-foundry: a Helvetica-style sans | New York, Boston (`fnt-us`) | GUST Font License (`GUST-FONT-LICENSE.txt`) |
| `railway.ttf` | Railway, by Greg Fleming, from Justin Howes's 1994 digitisation of Edward Johnston's proofs | London (`fnt-uk`) | SIL Open Font License 1.1 (`OFL-railway.txt`) |

Both licences allow redistribution and conversion. The packs are derived
works, so they carry their own names (`fnt-us`, `fnt-uk`), not the
fonts' reserved names.

**Not included:**
* **Helvetica and Johnston100 (TfL):** licensed fonts; TfL licenses
  Johnston100 only to its contractors.
* **Logos and symbols:** MTA, MBTA, the TfL roundel. These are
  trademarks.

Lines are shown by their published colors instead.

**Adding a city:**
1. Add a font here, with its licence. It must allow redistribution.
2. Add an entry to `PACKS` in `tools/gen_fonts.py`.
3. Set the city's `fontKey` in `registry.cpp`.
