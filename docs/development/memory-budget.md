# X3 Memory Budget

Reference figures for the Xteink X3 (ESP32-C3 rev v0.4, 160 MHz single-core, 16 MB flash, no PSRAM).

## Fixed hardware and build sizes

- **Flash app slot (`app0`)**: `8,388,608 B` (8 MB, `partitions.csv`, 2026-11-28).
- **Build sizes, InterLeaf 2026.12.11** (release build of `f4ce643d4`, `pio run -e default`, 2026-12-11): static RAM
  `83,452 B` (down from `84,184 B` in 2026.12.10), flash `7,373,177 B` of the 8 MB slot (87.9 %).
- **Display framebuffer**: `792 × 528` 1-bit = `52,272 B` internal RAM (`PLAN.md`, 2026-11-28).
- **Total usable heap**: `243,352 B` on InterLeaf 2026.12.13 (`device-data/logs/interleaf_2026.12.13_calib_20261215.log`, 2026-12-15; `240,968 B` on 2026.12.11), down from `249,088 B` in the CrossInk baseline (`PLAN.md`, 2026-11-28) as static RAM grew (e.g. `83,540 B` noted in `device/tools/sim_x3.sh` after phase 4b/Screen Cleanup).

## Measured heap by state

| State | Free (B) | Largest block (B) | Date | Source |
| --- | --- | --- | --- | --- |
| Boot (`[MEM] Boot`) | 197,332 | 114,676 | 2026-12-15 | `device-data/logs/interleaf_2026.12.13_calib_20261215.log` |
| Home after reading (`[MEM] Periodic`) | 118,740 | 94,196 | 2026-12-15 | `device-data/logs/interleaf_2026.12.13_calib_20261215.log` |
| Reader enter (`[EPS]`) | 118,684 | 94,196 | 2026-12-15 | `device-data/logs/interleaf_2026.12.13_calib_20261215.log` |
| Reading (`[MEM] Periodic`) | 115,800 | 94,196 | 2026-12-15 | `device-data/logs/interleaf_2026.12.13_calib_20261215.log` |
| Reader exit (`[EPS]`) | 115,024 | 94,196 | 2026-12-15 | `device-data/logs/interleaf_2026.12.13_calib_20261215.log` |
| Opening uncached chapter | 70,048 | 65,524 | 2026-11-28 | `PLAN.md` (CrossInk era) |
| Wi-Fi sync | 59,000–66,000 | 51,000–59,000 | 2026-11-28 | `PLAN.md` (CrossInk era) |
| File Transfer web server | 52,824–57,248 | 53,236 | 2026-11-28 | `PLAN.md` (CrossInk era) |
| Clipping selection (inferred) | 18,892 | 11,252 | 2026-11-28 | `PLAN.md` (CrossInk era) |
| Clipping selection, lowest free | 29,400 | n/a | 2026-12-10 | `PLAN.md` issue sweep (#13; was 7,700 before the fix) |

## Task stacks

| Task | Stack (B) | Allocation | Source |
| --- | --- | --- | --- |
| `ActivityManagerRender` | 16,384 | Dynamic (`xTaskCreatePinnedToCore`) | `src/activities/ActivityManager.h:147`, `.cpp:81` |
| `DictLookup` | 4,096 | Static (`xTaskCreateStatic`) | `src/util/DictionaryLookupWorker.h:26`, `.cpp:14` |
| `ble-conn` (BLE keyboard) | 4,096 | Dynamic (`xTaskCreate`) | `freeink-sdk/libs/network/BleKeyboardHost/src/BleKeyboardHost.cpp:701` |
| `kb-bt-start` | 3,072 | Dynamic (`xTaskCreate`) | `src/KeyboardRadio.cpp:336` |
| `ButtonCapture` | 2,048 | Static (`xTaskCreateStatic`) | `lib/hal/InputWake.cpp:25`, `261` |

## Thresholds in code

### `lib/MemoryBudget/MemoryBudget.h`

| Constant | Value | Gates |
| --- | --- | --- |
| `EPUB_INLINE_IMAGE_MIN_FREE` / `EPUB_INLINE_IMAGE_MIN_MAX_ALLOC` | 72 KB / 48 KB | Inline non-JPEG image decode during EPUB layout |
| `EPUB_TEXT_LAYOUT_MIN_FREE` / `EPUB_TEXT_LAYOUT_MIN_MAX_ALLOC` | 44 KB / 32 KB | Text layout start (`min_free`) and mid-build abort guard |
| `EPUB_INLINE_IMAGE_SD_FONT_RELEASE_MIN_FREE` / `_MIN_MAX_ALLOC` | 120 KB / 80 KB | Releasing SD font caches before inline image decode |
| `OPTIONAL_EPUB_REBUILD_MIN_FREE` / `_MIN_MAX_ALLOC` | 96 KB / 48 KB | Background/optional EPUB section rebuilds |
| `BOOK_PAGE_COUNT_MIN_MAX_ALLOC` | 47 KB | Background book page-count pass start (accounts for TLSF class reporting) |
| `BOOK_PAGE_COUNT_CONTINUE_MIN_MAX_ALLOC` | 31 KB | Background book page-count pass mid-build guard |
| `OPTIONAL_EPUB_PREFETCH_AFTER_SD_FONT_RELEASE_MIN_FREE` | 88 KB | Prefetching after SD font cache release |
| `DICTIONARY_SD_FONT_MIN_FREE` / `_MIN_MAX_ALLOC` | 64 KB / 32 KB | Switching to a different dictionary `.cpfont` |
| `IMAGE_DECODER_HEADROOM` / `JPEG_DECODER_APPROX_BYTES` | 16 KB / 20 KB | Generic image decoder headroom (`minFree = approx + 16 KB`) |
| `EPUB_INLINE_JPEG_MIN_FREE` / `_MIN_MAX_ALLOC` | 36 KB / 20 KB | Inline JPEG decoder (`JPEGDEC`) |
| `EPUB_OPTIMIZER_PXC_MIN_FREE` / `_MIN_MAX_ALLOC` | 8 KB / 6,500 B | Optimizer PXC2 image preflight |

### `lib/MemoryBudget/PoolBudget.h`

| Constant | Value | Purpose |
| --- | --- | --- |
| `EPUB_INFLATE_INTERNAL_RESERVE` | 16 KB | Post-allocation internal reserve for inflate |
| `EPUB_FONT_INTERNAL_RESERVE` | 40 KB | Post-allocation internal reserve for fonts |
| `EPUB_LAYOUT_INTERNAL_RESERVE` | 44 KB | Post-allocation internal reserve for layout |

### `src/KeyboardRadioPolicy.h`

| Constant | Value | Purpose |
| --- | --- | --- |
| `keyboardradio::kStackBytes` | 49,152 B (48 KB) | NimBLE host + controller RAM budget (`PLAN.md`, 2026-11-28) |
| `keyboardradio::kMinimumLargestBlockBytes` | 32,768 B (32 KB) | Largest contiguous block required to start BLE |
| `keyboardradio::kMinimumFreeBytes` | 81,920 B (80 KB) | Minimum free heap required to start BLE (`kStackBytes + kMinimumLargestBlockBytes`) |

## What fits where

- **Bluetooth keyboard**: Needs 81,920 B free and a 32,768 B block (`keyboardradio::canStart`). Notes mode boots via clean restart so it starts with a fresh heap, and holds `HalPowerManager::Lock` (`CpuLockHold`) so the idle loop does not drop the CPU to 10 MHz and stall BLE.
- **Wi-Fi / TLS / File Transfer**: File Transfer restarts into a clean heap (`silentReboot`) before starting HTTP/WebSocket servers. Sync and OPDS run in-session when heap allows.
- **Clipping selection**: As of 2026.12.10 (`CHANGELOG.md`), clipping selection no longer copies the ~52 KB framebuffer, so its lowest free heap rose from about 7.7 KB to 29.4 KB (#13, `PLAN.md` issue sweep).

## How to measure and simulator limits

- **Device serial logs**: Look for `[MEM] Boot`, `[MEM] Periodic`, `[EPS]`, and `[CPRO]` lines. Capture across sleep/wake without resetting the C3 using `device/tools/serial_capture.py`.
- **Calibrated simulator**: Run `device/tools/sim_x3.sh`, which sets `CROSSINK_SIMULATOR_INTERNAL_POOLS=130828,64384,2044` (calibrated 2026-12-15 against `interleaf_2026.12.13_calib_20261215.log`; compare with the open book's chapter fully cached on the simulator card, see the `sim_x3.sh` comment).
- **Automated comparison**: Run `device/tools/sim_compare.py DEVICE_LOG SIM_LOG`.
- **Known simulator limits** (`device/tools/sim_x3.sh`, `PLAN.md`):
  - **Home largest block (parked, issue #15)**: the simulator reads `77,812 B` vs the device's `73,716 B`, about 4 KB
    optimistic. For anything that needs a large block at Home, use the device figure. Not USB and not TLSF rounding
    (both ruled out); the device puts one more 1-8 KB block in pool A's span. Suspects and the next try are in
    issue #15 and the `device/tools/sim_x3.sh` comment.
  - **No radio**: Wi-Fi, TLS, and NimBLE stack allocations are not executed in the simulator.
  - **64-bit host pointers**: Mac builds slightly over-count pointer/container sizes (safe/pessimistic direction).
