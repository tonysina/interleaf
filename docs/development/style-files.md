# Style files from the SD card (proposal, not built)

Status: idea, recorded 2026-12-13. The owner wants to work on it soon. Nothing here is implemented.
It depends on the theme split (below) being done first.

## Goal

Let someone change the whole look of InterLeaf (Home, Settings, Library, popups, button hints) by putting one small
text file on the SD card. No firmware build, no flash. A firmware update must never break a style file, and a bad
style file must never stop the device from booting or reading.

## Where it fits: Home layout + Style

The theme work (see the 2026-12-13 direction in PLAN.md) replaces the one "Theme" setting with two:

| Setting | What it decides | Lives in |
|---|---|---|
| **Home screen** | How Home is arranged: Carousel (default) or Minimal | Code: one class per layout |
| **Style** | How everything looks: selection, radius, weights, spacing, popups | Data: one table of numbers |

A style file is that second table, read from the SD card in place of a built-in one. Home layouts draw with the
same table, so one style file restyles Home too. A style file does not change the Home layout, and a Home layout does
not change the style.

## What a style can and cannot change

The style table is today's `ThemeMetrics` (`src/components/themes/BaseTheme.h:65`): 77 fields (`int`, `bool`, one
`float`), about 300 bytes. Not all of them belong in a style file:

- **Style (exposed in the file):** list row height/gap/radius/inset/padding, `listSelectionStyle`, `listTitleBold`,
  header padding/underline/title alignment/battery side, button-hint height, popup frame/radius/bold/inverted, option
  popup spacing/radius/bold/light selection, text field thickness, scroll bar width.
- **Selection shape** is already an enum, `freeink::ui::SelectionStyle` (`freeink-sdk/.../FreeInkUICore.h:622`):
  `InvertFill`, `LightPill`, `Underline`, `Triangle`. The file names one of these; a new shape still needs code.
- **Layout (not in the file):** `homeCoverHeight`, `homeRecentBooksCount`, `homeContinueReadingInMenu`,
  `homeMenuTopOffset` and the other `home*` fields belong to the Home layout, not the style. Move them out of
  `ThemeMetrics` during the split, or ignore them in the file.
- **Device facts (not in the file):** battery icon size, keyboard key sizes, status bar margins. Wrong values here
  break input or clip text; keep them built in.
- **Out of scope for the first version:** fonts (already handled by the SD font system, see `custom-fonts` skill),
  icons (generated headers, `src/components/icons/*.manifest`), colours beyond black/white/dither, any drawing code.

So a style file can make the device look very different (square or round, bold or light, dense or airy, inverted or
outlined selection), but it cannot add a new kind of drawing. That limit is what keeps it safe and testable.

## File format

JSON, because the firmware already links ArduinoJson (`src/CrossPointSettings.h`, `src/CrossPointState.cpp`) and the
settings file is JSON (`/.crosspoint/crossink-settings.json`). No new dependency, no new parser code in flash.

```json
{
  "format": 1,
  "name": "Ledger",
  "base": "RoundedRaff",
  "list": { "rowHeight": 40, "radius": 0, "selection": "Underline", "titleBold": false },
  "header": { "underline": 1, "align": "left" },
  "popup": { "radius": 0, "frame": 2, "bold": true }
}
```

- `format`: file version. Unknown higher version: refuse the file, log, use the built-in style.
- `base`: a built-in style to start from. The file only lists what it changes, so files stay short and a firmware
  that adds a new field gives old files a sensible value (the base's).
- Grouped, readable key names (`list.rowHeight`), not the C++ field names. A small table in code maps each key to its
  field, type and allowed range. That table is the single list of what is customisable.
- Unknown keys: ignore and log once (a file written for a newer firmware still loads).

## Where files live

- `/.crosspoint/styles/<name>.json` on the SD card (keep the `.crosspoint` SD path, per PLAN.md branding rules).
- The **Style** setting lists the built-in styles first, then every valid file in that folder, by `name`.
- The setting stores the file name, not an index, so adding or removing files does not shift the choice.
- Optional, later: upload and delete styles from the web portal (`web/pages/`), like fonts and books today.

## Loading and memory

- Parse **once**: at boot and when the Style setting changes. Never per frame or per screen.
- Parse into one static `ThemeMetrics` (about 300 B, static storage, not heap). Start from the base style's values, then
  overwrite the fields the file sets.
- Use ArduinoJson with a `JsonDocument` sized for the file and a filter, then free it right after. Transient heap
  is roughly 1-2 KB for a file like the one above (estimate; measure in the simulator with `sim_x3.sh`). Cap the file
  size (for example 4 KB) and refuse bigger files before parsing.
- Load before the first Home render, where the heap is largest (wake boot), not in the middle of reading.
- Flash cost: the key table (about 50 entries of name, offset, type, min, max) as `static const`, roughly 1-2 KB of
  flash, no DRAM. The parser is already linked.

## Safety and validation (the trust boundary)

The file comes from anyone. Treat every value as untrusted:

- Clamp every number to its range from the key table (for example row height 24-80, radius 0-20). Out of range: clamp
  and log, do not refuse the whole file.
- Wrong type, bad JSON, missing `format`, file too big: log `LOG_ERR`, use the built-in style, and show a one-line
  notice in the Style setting ("Style file could not be read") with `tr(STR_*)`.
- Cross-field checks where values interact: selected-row text must stay readable (inverted text needs a fill),
  row height must fit the font line height at the current UI scale. Fail safe to the base value.
- Recovery: if a style makes the screen unusable anyway, the user must still get back. Options: a held button at boot
  resets Style to the default, and/or removing the file from the SD card (on a computer or the web portal) falls back
  automatically. Decide which before building.

## Prerequisites (the theme split, in order)

1. All non-Home screens draw with one shared set of components, styled only by `ThemeMetrics`.
2. Remove the style checks by theme name. Done in slice 3: `UIThemeTokens.h` has none left, and the `uiTheme` checks
   left in `HomeActivity.cpp` (grep `UI_THEME::`) only pick the Home layout (Carousel or Minimal), not the style.
3. Theme setting replaced by Home screen + Style; stored values migrated (value 7 maps to the Carousel Home).
   Done in slice 3 (2026-12-13) for the Home screen: `uiTheme` keeps 4 (Carousel) and 5 (Minimal), `migrateHomeScreen`
   in `src/HomeScreenSetting.h`; the old themes are deleted, and the Style row waits for a second style.
4. Any drawing difference that is still code (RoundedRaff header, Minimal menu) becomes either a style field or an
   enum value like `SelectionStyle`, so a file can choose it.

Until step 4 is done, a style file can only reach part of the look. That is fine for a first version, but the
docs for style authors must say which keys exist.

## Testing

- Host test (`test/`): parse good, bad, oversized, future-format and out-of-range files; check clamping and fallback.
- Simulator: `device/tools/sim_theme_sheet.py` renders the same screens per theme. Extend it to take a style file so
  every new style gets a contact sheet before it goes on the device.
- Device: check refresh and ghosting with the style's selection shape (large inverted areas ghost more on fast
  refresh), and boot with a broken file to prove the fallback.

## Open questions

- Ship 2-3 example style files in the repo (for example under `docs/styles/`) as a starting point for others?
- Should built-in styles themselves become JSON files compiled into flash, so built-in and SD styles share one path?
  (Fewer code paths; slightly more flash.)
- Do Home layouts get a few of their own options (show progress bar, stats line, icon labels always/only on select)?
  Keep these as normal settings, not style keys, and keep the list short.
- Recovery method (held button at boot, or file removal only).
