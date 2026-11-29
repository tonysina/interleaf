# Upstream ports eval (task_60ad23bdef88)
InterLeaf main @ b779c9ad3; crosspoint/develop @ 22ac5b74e; PR data from `gh pr view/diff -R crosspoint-reader/crosspoint-reader` 2026-11-29.
"Context match" = PR context/removed lines (>8 chars) found verbatim in the InterLeaf file. All five PRs are OPEN.

| # | Candidate | State | Size | Memory | Sim checks | Verdict |
|---|---|---|---|---|---|---|
| 2818 | No-flash periodic refresh | open, 2026-07-31 | +128/-13, 38 files (~15 code lines) | +1 B setting, ~2 KB flash; no buffer | branch only, not the look | port now |
| 4522 | Knuth-Plass layout | open, 2026-11-17 | +2,820/-199, 24 files (2,124 = test) | +5,590 B flash; ≤8 KB temp heap during layout | heap in library check; not C3 time | after device session |
| 4339 | Sync check on open | open, 2026-11-05 | +213/-87, 20 files | +1,952 B flash; Wi-Fi with book open | no (no radio) | skip |
| 4428 | Queued page turns | open, 2026-11-10 | +295/-9, 6 files | none | host test | skip (already in) |
| 4017 | Smaller font tables | open, 2026-10-17 | +14,417/-22,186, 36 files | -182,896 B flash upstream; UI compression adds heap | host test | skip |

## #2818 no-flash periodic refresh on X3
- Reader: the periodic cleanup turns the page with the X3 grayscale-base waveform instead of a full black/white flash (opt-in "Screen Cleanup: No Flash").
- Maps to `src/activities/reader/ReaderUtils.h:256-277` (`displayWithRefreshCycle`); diverged: InterLeaf has a `PageRefresh` enum and `-1` = manual refresh (3/10 context lines missing), so rewrite the ~15 lines by hand. `renderer.displayGrayscaleBase()` exists (`src/activities/boot_sleep/SleepActivity.cpp:897,1074`). Forced-cleanup sites to change `=1` -> `=0`: `EpubReaderActivity.cpp:3051,6913,8515,8574`; Txt/Xtc already use `0`/`-1` (`TxtReaderActivity.h:113,133`, `XtcReaderActivity.h:129,148`). X3-only repo: drop the PR's board check in `SettingsList.h`.
- Memory: one `uint8_t` in settings (PR `CrossPointSettings.h`), labels in flash; no heap or framebuffer added.
- Sim: can only assert the branch is taken. Ghosting and the look need the device. No overlap with phases 1/3/4.
- Verdict: port now: tiny, default off, zero heap; judge it on the panel in the phase 6 session.

## #4522 Knuth-Plass line breaking
- Reader: better justified spacing and hyphenation (DP over hyphenated paragraphs, Bresenham space spread, 1-3 px optical margins, U+2011 kept).
- Maps to `lib/Epub/Epub/ParsedText.cpp` (2,274 lines vs 1,958 upstream); 133/287 context lines missing. InterLeaf already runs a DP for unhyphenated text on an arena (`ParsedText.cpp:1366-1405`, `ArenaVector`, slab 4,096 B at :39/:1044); hyphenated or bounded text goes greedy (`:1101-1110`). Upstream uses `std::vector` + `makeUniqueNoThrow`: rewrite against the arena.
- Memory (PR body): 0 B static RAM, +5,590 B flash; `BreakPoint[]` ≤3,200 B + `DpCell[]` ≤4,800 B per paragraph (<400 words), freed after, greedy on OOM. That lands during page layout, where the build already aborts under 44 KB free (`EPUB_TEXT_LAYOUT_MIN_FREE`, PLAN.md:163).
- Cache: bumps section version; here `SECTION_FILE_VERSION = 125` (`Section.cpp:57`): every book re-indexes once.
- Sim: heap via `device/tools/sim_library_check.py` (33 books) and host tests; C3 layout time and page count change need the device.
- Overlap: phase 3 page-index spill and layout guard (same build path); render-mode fallback.
- Verdict: after the device session: phase 6 should calibrate the sim against today's layout; a layout change plus forced re-index would blur that comparison.

## #4339 sync check on book open
- Reader: on open, connect Wi-Fi, pull KOReader progress, offer "Apply remote / Keep local" if remote is ahead (opt-in, skipped <20 % battery).
- Maps to `KOReaderSyncActivity.cpp` (1,250 lines vs 676 upstream; 52/93 context lines missing), `WifiSelectionActivity.cpp` (8/54), `EpubReaderActivity.cpp` (20/33), `ReaderActivity.cpp` (15/15 missing), `ActivityManager.cpp` (6/7).
- InterLeaf already offers a remote position on open with no radio: `src/sync/KeptPosition.h` ("Continue from 45% (Phone)?"), looked up at `EpubReaderActivity.cpp:2706-2713`. Sync runs as a clean-heap restart (`EpubReaderActivity.cpp:4836-4844`), the PR runs Wi-Fi in place with the book open.
- Memory: PR says static RAM unchanged, flash +1,952 B. Wi-Fi in place costs heap: device sync state 59-66 KB free, largest 51-59 KB (PLAN.md:47) vs 70,048 B opening an uncached chapter (:45); both at once: unknown.
- Sim: nothing (no radio). Overlap: phase 4 network/keyboard restart targets; PLAN "Later" restart-after-sync (:245); sync scope is tabled.
- Verdict: skip: KeptPosition covers it without radio; revisit only when sync scope is decided.

## #4428 queued page turns
- Reader: presses during a refresh are kept (up to 4) and applied with one repaint.
- InterLeaf already has this: `src/activities/reader/ManualPageTurnQueue.h:15` (5 turns, opposite press cancels), `EpubReaderActivity.h:203-204`, test `test/manual_page_turn_queue/` (CrossInk `60e96fd5d`, `ff81db940`). PR patches the old single `pendingManualTurn` path (16/23 context lines missing).
- Memory: none. Verdict: skip: already present; only "carry turns across a chapter edge" is new.

## #4017 smaller font tables
- Reader: nothing visible; smaller firmware.
- Patches `notosans_*`/`ubuntu_*` headers that InterLeaf does not have (`lib/EpdFont/builtinFonts/`: bitter, lexenddeca, inter, ui_symbols). Only `dedupe_font_tables.py` and the 1-bit group decompressor could port; headers regenerate.
- InterLeaf duplicate tables ≈299 KB (my script estimate over the headers, guessed struct sizes). UI fonts `inter_8/10/12` are 1-bit uncompressed, 167,656 B bitmaps; compressing them needs a decompress buffer while drawing UI (PR: groups ≤2 KiB, shared hot buffer).
- Flash is not a limit: 7,021,199 B = 83.7 % of the 8 MB app0 (PLAN.md 4b). Verdict: skip: saves flash we do not need; the UI half costs heap.

## Suggested order
1. #2818 now (hand port, ~20 lines + labels), check on the panel in phase 6.
2. #4522 after phase 6: port onto the arena, run sim library check, then a second flash to measure C3 layout time.
3. #4339, #4428, #4017: skip; reopen #4339 when sync scope is decided, #4017 table sharing only if app0 passes ~95 %.
