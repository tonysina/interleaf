# Hardware Bring-Up: Session Log (2026-07-15 → 2026-07-16)

**Scope**: First hardware-in-the-loop session for this codebase running on the
physical Xteink X3. Started from the checklist in `tools/verify_checklist.md`, ended
with a working, visually-correct dual-boot install. This doc records what broke, what
was fixed, why, and what's still open.

---

## 1. Starting state

The build had been verified only over serial (boot-verified, never seen on-screen).
This session flashed it for real and ran the hardware gate.

---

## 2. Bugs found and fixed

### 2.1 OTA boot-switch wrote to the wrong flash offset
**File**: `CrossInk/src/network/OtaBootSwitch.cpp`

The write path used `i * sizeof(SelectEntry)` (offsets 0 and 32 bytes) to place the two
otadata slot entries, while the read path — and the real ESP-IDF bootloader — expect
one `esp_ota_select_entry_t` per 4 KB flash sector (offsets 0 and `SPI_FLASH_SEC_SIZE`).
A stale comment claimed the otadata partition was 512 bytes; `partitions.csv` and the
read path's own size check (`< 2 * SPI_FLASH_SEC_SIZE`) both say 8192 bytes (two real
sectors). Because the erase covered the whole partition but the write only touched byte
0 and byte 32, the real sector-1 entry the bootloader reads was left blank — "Switch to
MicroSlate" silently rebooted back into CrossInk every time.

**Fix**: write offsets changed to `i * SPI_FLASH_SEC_SIZE`, matching the read path and
MicroSlate's own (already-correct) `switchToOtaApp()` implementation.

### 2.2 CrossInk home-menu scroll couldn't reach Settings
**File**: `CrossInk/src/activities/home/HomeActivity.cpp`

`getMenuItemCount()` is a hand-maintained tally (`count = 4` for File Browser/Recents/
File Transfer/Settings, `+1` per optional feature) that never accounted for the
dual-boot "Switch to <app>" entry `appendHomeMenuItems()` conditionally adds. Whenever
that entry was present — i.e., always, once a sibling app existed — the count was short
by one, so `ButtonNavigator::nextIndex()` wrapped one item early and Settings (the true
last item) became unreachable by Down/scroll.

**Fix**: `getMenuItemCount()` now calls the same `getDualBootAppName()` check
`appendHomeMenuItems()` uses, and increments when the entry will be present.

### 2.3 MicroSlate phantom auto-switch-back (the "frozen screen" investigation)
**Files**: `microslate-firmware/src/main.cpp`, `input_handler.cpp`

After fixing 2.1, switching to MicroSlate would boot correctly, run for several
seconds, then call `switchToOtaApp()` on its own with **zero button input and zero
matching key-event trace** — bouncing straight back to CrossInk. Root cause was never
definitively pinned (would need a hardware debugger/ASAN): a 5-minute live trace with
two added `DBG_PRINTF` calls never reproduced it, while the un-instrumented build
reliably failed within 5–6 seconds every time — a classic Heisenbug signature
(timing/memory-layout-sensitive corruption), correlated with the BLE auto-reconnect
task running.

**Mitigation shipped, then reverted per explicit request**: a two-step "Switch app?
Enter: Yes / Esc: No" confirmation was added so a single stray/corrupted event could
never silently trigger the switch. The user asked for this removed (2026-07-16) since
the real root cause — see 2.4 — made the phantom switch moot. **The underlying memory
corruption is not proven fixed**, only no longer observed since 2.4 landed. If it
resurfaces (most likely correlated with BLE keyboard reconnect activity), the
confirmation-gate pattern in git history (`input_handler.cpp`, commit reverted this
session) is the fastest reinstatement path.

### 2.4 MicroSlate's e-ink display never worked on X3 — root cause: parallel reimplementation instead of reusing the proven driver
**Files**: `microslate-firmware/lib/EInkDisplay/*`, new `microslate-firmware/lib/FreeInkX3/*`

This was the session's core investigation. Symptom: after 2.1–2.3 were fixed, MicroSlate
booted cleanly, logged full "successful" display-refresh sequences (BW/RED RAM writes,
real BUSY-pin waveform timing), yet the physical panel showed **nothing** — CrossInk's
last frame stayed frozen through every app switch and reboot.

Evidence eliminated hardware as the cause: CrossInk renders correctly on the same
physical panel; a full 16 MB backup/restore round-trip changed nothing; BUSY-pin timing
was realistic and varying (not a dead/disconnected controller).

Root cause, found by comparing against freeink-sdk's device-verified X3 driver instead
of continuing to guess from this code:

- `microslate-firmware` never reused freeink-sdk's `Uc8253X3Driver`/`EpdBus`
  classes, which CrossInk uses. It hand-rewrote the
  entire UC8253 protocol from scratch (`initUC8253()`, `refreshUC8253()`, etc.) — a
  parallel reimplementation, not a port.
- That reimplementation's own comment admitted the shortcut:
  *"UC8253 busy polarity: two-phase (HIGH during waveform, then LOW). For simplicity
  we poll HIGH==busy like SSD1677; the extra LOW phase is harmless."* It was not
  harmless — `freeink::BusyPolarity::X3TwoPhase` exists specifically because UC8253's
  BUSY signal isn't the SSD1677 single-phase kind, and treating it as such lets
  commands proceed before the controller has actually finished, corrupting every
  refresh while still producing plausible-looking timing logs.
- `EInkDisplay::beginRefresh()`/`pollRefresh()` (the async path used by every UI screen
  draw) additionally had **no panel-type branch at all** — added for SSD1677 (X4) before
  UC8253 support existed, and never revisited when UC8253 was vendored in. Every
  MicroSlate screen redraw on X3 was sending SSD1677-formatted RAM-write commands to a
  UC8253 controller.

**Fix**: vendored `lib/FreeInkX3/` (EpdBus, PanelDriver, Uc8253X3Driver, LUTs), a
standalone copy of freeink-sdk's X3 driver (no `freeink-sdk` BoardConfig dependency),
into `microslate-firmware`. Rewired `EInkDisplay::begin()`,
`displayBuffer()`, `refreshDisplay()`, `beginRefresh()`, `pollRefresh()`, `deepSleep()`,
and `requestResync()` to delegate to `freeink::uc8253X3Driver()` + a `freeink::EpdBus`
member for the X3 path, deleting the hand-rolled UC8253 command implementation entirely.
Confirmed live on hardware: MicroSlate now renders correctly and stays legible across
repeated CrossInk↔MicroSlate switches.

### 2.5 GfxRenderer used hardcoded X4 dimensions on X3 hardware ("diagonal lines" artifact)
**File**: `microslate-firmware/lib/GfxRenderer/GfxRenderer.cpp`

Immediately after 2.4's protocol fix, the panel showed real but garbled content
(diagonal streaking, no legible text). `EInkDisplay`/`HalDisplay` already expose
runtime-correct per-panel geometry getters (`getDisplayWidth()`, `getDisplayHeight()`,
`getDisplayWidthBytes()`), added when X3 runtime detection was built — but
`GfxRenderer`'s pixel/rotation math (`rotateCoordinates()`, `drawPixel()`,
`getScreenWidth()`/`getScreenHeight()`) was still using the *legacy X4-only*
`HalDisplay::DISPLAY_WIDTH`/`DISPLAY_HEIGHT`/`DISPLAY_WIDTH_BYTES` constants (800×480,
stride 100 bytes/row) unconditionally. On the real X3 panel (792×528, stride 99
bytes/row) every row's byte offset was off by one byte, shearing the image diagonally.

**Fix**: all 12 call sites in `GfxRenderer.cpp` switched to the runtime `display.get*()`
getters that already existed.

### 2.6 Left/Right button navigation was inverted
**File**: `microslate-firmware/src/main.cpp`

In every menu/list Up/Down handler, physical Right was mapped to `HID_KEY_UP` and Left
to `HID_KEY_DOWN` — backwards for this device's physical button orientation. Swapped
consistently across all 8 occurrences (main menu, file browser, settings, etc.).
Left/Right's *literal* meaning elsewhere (text-cursor movement in the editor, BLE
scan/disconnect in Bluetooth settings) was untouched — only the Up/Down-via-Left/Right
scroll mapping was backwards.

### 2.7 UI: hardcoded pixel heights instead of font-metric-relative layout
**File**: `microslate-firmware/src/ui_renderer.cpp`

Once rendering actually worked (2.4/2.5), several screens showed highlight boxes
cutting off text and footer/header lines running into each other. Root cause was the
same class of bug in ~10 separate spots: fixed pixel row-heights/margins
(`int lineH = 38;`, `clippedFillRect(..., 25, ...)`, `90 + i * 30`, hardcoded footer
line gaps of 14px) that didn't scale with the font actually in use. The rule: UI must be
font-metric-relative — derive row heights, highlight boxes, and anchors from
`getLineHeight()`, never fixed pixels.

**Fixed sites**: main-menu highlight/footer, settings-menu row height, Bluetooth
paired-keyboards list, Bluetooth discovered-devices list (row height *and* header-block
stacking — status/paired-device/scanning/"Available devices" lines were colliding),
WiFi network list (row height, header-block stacking for "Select network:"), sync
progress list, and two more two-line footers (Bluetooth, WiFi settings) with hardcoded
inter-line gaps. All now derive spacing from `renderer.getLineHeight(fontId)` /
`rowHeight()` / `marginUnit()`.

**Known gap, deliberately not done this session**: there's still no shared "list row" /
"footer" component — each screen independently re-derives the same layout math, which
is *why* the same bug class appeared ~10 times instead of once. A background
investigation this session concluded a full refactor to a shared helper would conflict
with this repo's goal (the X3 port's "all changes additive/guard-wrapped for upstream
merge compatibility" commit convention) of staying on small, rebasable, upstreamable feature-branch diffs. If
wanted, the recommended path is a new opt-in helper that only screens touched *going
forward* adopt, not a one-shot rewrite of every existing `draw*` function.

### 2.8 PlatformIO shared package-cache corruption (build tooling, not firmware)
**Files**: `CrossInk/platformio.local.ini`, `microslate-firmware/platformio.local.ini`
(both gitignored, both now populated from the repo's own `tools/*.local.ini.example`
templates)

Both projects declare `platform_packages`/toolchain names that collide between
CrossInk's pioarduino fork and MicroSlate's official espressif32 platform. The
project's own `tools/crossink.local.ini.example` / `tools/microslate.local.ini.example`
document this exact failure mode and the `core_dir` isolation fix — but neither
`platformio.local.ini` was actually in place this session, only the `.example`
templates. Repeatedly alternating CrossInk/MicroSlate builds silently corrupted
`esp-nimble-cpp`'s presence in MicroSlate's `.pio/libdeps`, producing a `NimBLEDevice.h:
No such file or directory` build failure with no connection to any code change made
that session (a genuine, confusing regression to debug at the time).

**Fix**: copied both `.example` files into place as real `platformio.local.ini`, and
pinned `esp-nimble-cpp@2.3.4` as an explicit `lib_deps` entry in `microslate-firmware/
platformio.ini` (previously implicit/LDF-discovered, which is what let it silently
vanish) so this can't recur silently.

---

## 3. What's confirmed working on hardware (this session)

- `Hardware detect: X3` in both apps, cached-detection path (no re-probe on subsequent
  boots).
- CrossInk ↔ MicroSlate switching in both directions, repeatedly, without otadata
  corruption or the phantom-switch-back bug reappearing.
- CrossInk: scroll reaches Settings; "Switch to MicroSlate" round-trips correctly.
- MicroSlate: renders correctly and legibly on the real UC8253 panel (first time on this
  hardware); Left/Right navigation corrected; main menu,
  settings, Bluetooth devices, WiFi network list, and sync screens all confirmed
  visually correct after the font-metric fixes.
- Full 16 MB backup/restore round-trip verified (`build/backup_x3_20260715_154954.bin`
  is the last-known-good pre-this-session image, still on disk).

## 4. Still open / not verified this session

Everything in `tools/verify_checklist.md` not explicitly covered above, notably:
- Battery gauge sanity/drift over time.
- ≥10 switch-cycle soak test (only a handful of manual switches were done).
- Editor writing modes at 528×792, word count, line wrap.
- Sleep/wake ghosting, FAST-refresh non-blocking-during-typing behavior on X3 (2.4's
  fix made MicroSlate's X3 refresh **synchronous**; input polling blocked during a
  refresh on X3, unlike X4. Made non-blocking on 2026-09-28, `microslate-firmware`
  `0d13f99`).
- Overnight idle power draw, light-sleep presence.
- The update guard (CrossInk SD/OTA against an occupied sibling slot) — the top
  identified risk, not yet implemented at this point (done 2026-09-28).
- Rollback procedure — re-verified once already (§3), not re-verified after this
  session's final flash.

## 5. Decisions made this session

- Used a standalone copy of freeink-sdk's X3 driver (`FreeInkX3`) rather than patching
  the hand-written reimplementation further, once that root cause was identified — matches the project's own documented lesson ("port from
  source, not from descriptions").
- Removed the two-step OTA-switch confirmation dialog per explicit user request, after
  the real display/protocol root causes made the original justification (defense against
  an unproven memory-corruption trigger) moot for now — see 2.3's residual-risk note.
- Declined to refactor `ui_renderer.cpp`'s per-screen layout duplication into a shared
  component this session, per the project's own additive/upstreamable-diff constraint;
  documented as a deliberate deferral, not an oversight.
