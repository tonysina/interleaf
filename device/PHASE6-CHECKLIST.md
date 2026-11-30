# Phase 6 device session: checklist

**Done 2026-11-30.** Results, numbers and findings are in PLAN.md phase 6 (this file kept as the procedure).

Needs the user's approval before step 2. Nothing here has run yet. Fill in the "Device" column as you go;
differences from the simulator go back into PLAN.md phase 1.

`ESPTOOL=/opt/homebrew/bin/esptool.py`, `PORT=/dev/cu.usbmodem*` (check with `ls /dev/cu.usbmodem*`).

## 0. Before

- [ ] Phase 5 merged, CI green on main, `git status` clean. Tag the commit you flash (`interleaf-device-1`).
- [ ] Battery charged; keyboard charged and nearby.
- [ ] Build: `pio run -e default`; note `RAM:` / `Flash:` and `shasum -a 256 .pio/build/default/firmware.bin`.

## 1. Backup (read only)

- [ ] `$ESPTOOL --chip esp32c3 --port $PORT read_flash 0x0 0x1000000 ~/projects/xteink-x3-dualboot/build/x3_backup_$(date +%Y%m%d-%H%M)-pre-interleaf.bin`
- [ ] `shasum -a 256` the dump; copy it to `~/Documents/xteink-x3-backups/`. It holds Wi-Fi passwords (NVS):
      no cloud copy.
- [ ] The SD card is not touched by the flash. InterLeaf reads the same card; the last card copy is
      `fs_device_20261128`.

## 2. Flash (needs approval)

New table: app0 8 MB at 0x10000, fonts 7.6 MB at 0x810000 (MicroSlate's slot goes; nothing writes the fonts
partition yet), nvs and spiffs keep their offsets, so settings stay.

- [ ] `$ESPTOOL --chip esp32c3 --port $PORT write_flash 0x8000 .pio/build/default/partitions.bin 0x10000 .pio/build/default/firmware.bin`
- [ ] `$ESPTOOL --chip esp32c3 --port $PORT erase_region 0xe000 0x2000` (otadata may still select the
      removed MicroSlate slot; empty otadata boots app0).
- [ ] Verify: `read_flash 0x10000 <firmware.bin size>` and `cmp` against firmware.bin.
- [ ] Keep the device's bootloader (built from the same ESP-IDF 5.5 line). Do not use CrossPoint's web flasher.

## 3. Checks (serial log: `python3 device/tools/serial_capture.py <log> "$PORT"`; connect once, never
reconnect after sleep: a reconnect resets the C3)

| Check | Simulator (`sim_x3.sh`) | Device |
|---|---|---|
| `[MEM] Boot` free / largest | 194,232 / 114,676 (assumes -8,676 B static RAM since 2026-11-28) | |
| Home, idle | ~99,000-105,000 / 94,196 | |
| Reading, built-in font | phase 1 runs; ~19 KB pessimistic (PLAN phase 1) | |
| Keyboard mode entry | 130,020 / 114,676 | |
| Keyboard after the stack starts | not simulated (stack ~49 KB) | |
| Notes editor open | phase 5 report | |

- [ ] Boot log: no `[MEM]` abort; firmware version string is the tagged commit.
- [ ] Reading at DEBUG: flash `pio run -e debug`, read 20+ pages and open an uncached chapter; log `[MEM]`
      lines to explain the simulator's ~19 KB pessimism; reflash `default` afterwards.
- [ ] Unsplit library: open the books `split_epub.py` used to split; if all open, retire the splitter (phase 3).
- [ ] Keyboard: Settings > System > Bluetooth keyboard; pair (passkey shows), type in the test view, Back to Home.
      Power off, power on, enter the mode again: it reconnects to the bond without pairing.
- [ ] Notes: Home > Notes, new note, type two paragraphs, leave, reopen; open an old `.txt` note, add a line.
      Check the files on the card afterwards.
- [ ] File Transfer: upload one book; heap in the log stays near 52-57 KB free (measured 2026-11-28).
- [ ] Screen: no new ghosting on page turns with anti-aliasing on.
- [ ] #2818: Settings > Display > Screen Cleanup: No Flash. Read 30-50 pages (anti-aliasing off, as on this
      card; then on) and judge the ghosting against Full. Keep it or set it back to Full.

## 4. Rollback

- [ ] `$ESPTOOL --chip esp32c3 --port $PORT write_flash 0x0 <pre-interleaf backup>` restores the old table,
      CrossInk, MicroSlate and NVS together.

## 5. After

- [ ] Device numbers into PLAN.md (Measured facts, phase 1 pools, phase 4/5 heap); update `sim_x3.sh` pool A
      from the real boot heap.
- [ ] Note what changed for the device-only checks of phases 4b and 5.
