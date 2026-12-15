#!/bin/sh
# Run the X3 simulator with its internal pools calibrated to this X3's wake boot.
# The simulator counts malloc/new/heap_caps from the firmware, task stacks and the frame buffer
# (simulator/src/SimulatorHeapHooks.cpp); what runs before main() on the device (ESP-IDF, FreeRTOS,
# static constructors) is folded into the start value:
# Wake boot is free=202840 and maxAlloc=114676 (device/measurements/walk_20261128.log:234).
# Starting raw free = 202840 + 3*12 (pool poison deductions) + 88 (simulator boot cost) = 202964.
# B = 78216 - 752 = 77464, C = 2296 - 252 = 2044 after metadata (heap-model-notes.md §5).
# A = 202964 - 77464 - 2044 = 123456, split into the measured 0x1C000 span and 8768 bytes.
# Bluetooth compiled in (phase 4a) grew static RAM by 2,900 B (pio "RAM: used" 74,848 -> 77,748), which the
# device's boot heap loses; A is cut by that much (123,456 -> 120,556) until the device measures it in phase 6.
# The phase 4b keyboard mode grew static RAM by 5,776 B more (77,748 -> 83,524); A is cut again (-> 114,780),
# which leaves 92 B beside the 0x1C000 span: the next static RAM growth cuts into that span.
# The Screen Cleanup setting added 16 B (83,524 -> 83,540): A -> 114,764, 76 B left beside the span.
# The 0x1C000 span is a TLSF class boundary, so its reported largest is 0x1C000 - 12 = 114676.
# Phase 6 (2026-11-30): the device boots 193,528-193,936 B free (interleaf_device1_20261130-0903.log 09:06:34,
# interleaf_device2_20261130.log 10:06:11) and the simulator read 194,232, optimistic by 704 B. The device's Home
# (interleaf_device1_20261130-0903.log 09:03:19, free 97,044) is 1,488 B lower than the simulator's after that cut:
# something the device allocates after boot is not modelled (not found; the button capture task is static).
# 2,200 B are cut in all so no state reads optimistic (boot then reads 1.5 KB, 0.8 %, low).
# 13,264 B move from B to A (A 114,764 -> 128,028, B 77,464 -> 62,000): the device keeps A's 0x1C000 span whole
# with the frame buffer and an 8 KB render stack in use (keyboard mode entry, interleaf_device6_cpulock.log
# 11:53:17: free 127,296, largest 114,676), yet at Home (16 KB render stack) its largest block is 73,716: the
# stack no longer fits B and takes 16 KB out of the span. B must hold 60.5 KB but not 68.7 KB; 62,000 is inside.
# 2026-12-11 (InterLeaf 2026.12.11, interleaf_2026.12.11_calib_20261211-1004.log): the device boots 194,948 B free
# (largest 114,676), Home 97,796/73,716, reader enter 115,848/94,196, reading 114,500/94,196. The simulator read boot
# 191,948, so A grows by 2,800 (128,028 -> 130,828): boot 194,748, Home 94,480, both still below the device.
# Open gap: Home largest reads 77,812 vs the device's 73,716 (4 KB optimistic). The allocator now rounds each
# request up a TLSF size class before it picks a block (simulator/src/esp_heap_caps.h), as the device does; that
# changes nothing here (Home still 94,480/77,812). A pool sweep (A 116-138 KB, B 54-70 KB) reaches 73,716 only with
# A + B <= 180 KB (122,000/58,000: Home 81,672 free, 16 KB below the device, past the 9.8 KB margin); every set with
# Home free inside the margin reads 77,812 or more. So TLSF rounding is not the cause: something puts a 1-8 KB block in A's span
# on the device and not in the simulator (r2-heapgap.md candidates 2-5). Not USB: HWCDC allocates everything
# before Boot. Pools unchanged; treat Home largest as 4 KB optimistic. Parked 2026-12-11: GitHub issue #15.
# 2026-12-15 (InterLeaf 2026.12.13, device-data/logs/interleaf_2026.12.13_calib_20261215.log): total heap 243,352
# (+2,384: static RAM fell in 2026.12.12); wake boot 197,332/114,676. The 2,384 B go to B (62,000 -> 64,384, inside
# 60.5-68.7 KB): put in A they read every largest block 8-12 KB optimistic. Walk on fs_device_20261128 with the open
# book's chapter fully cached (a half-built chapter holds ~48 KB the device does not): all states pass
# sim_compare.py except the device's first reading sample, taken mid-render 0.7 s after open (102,564); steady
# reading is device 115,800 vs simulator 109,608 (pessimistic).
# The allocator takes the smallest pool first and, inside a pool, a block from the first TLSF class that fits the
# request rounded up (TLSF good fit).
# The allocator now tries A, then B, then C, and takes the smallest fitting block (as ESP-IDF does:
# memory_layout.c soc_memory_types, TLSF good fit). That alone reproduces the device's Home largest
# block 73,716 (interleaf_device1_20261130-0903.log 09:03:19) and boot largest 114,676.
# Each run gets a fresh clone of fs_/ (deleted afterwards), so runs repeat and fs_/ stays as it is.
# Set CROSSPOINT_SIM_SD to run on a card folder of your own instead (it is kept).
# Build first: PLATFORMIO_BUILD_DIR=.pio/build-sim pio run -e simulator-X3
cd "$(dirname "$0")/../.." || exit 1
if [ -z "$CROSSPOINT_SIM_SD" ]; then
  scratch=$(mktemp -d) || exit 1
  trap 'rm -rf "$scratch"' EXIT
  cp -Rc fs_ "$scratch/fs_" || exit 1 # -c: APFS clone, no copy of the data
  export CROSSPOINT_SIM_SD="$scratch/fs_"
fi
# The Dock names a bare executable after its file: a hard link gives it a clear name instead of "program".
# Relink only after a build, and by rename: replacing the link while another simulator starts from it makes macOS kill
# that start (Killed: 9) or find no file (exit 127), as four parallel test runs did.
prog=.pio/build-sim/simulator-X3/program
link=".pio/build-sim/simulator-X3/InterLeaf X3"
if [ ! "$prog" -ef "$link" ]; then
  ln -f "$prog" "$link.$$" && mv -f "$link.$$" "$link" || exit 1
fi
CROSSINK_SIMULATOR_RESOURCE_MODE=on CROSSINK_SIMULATOR_RESOURCE_CALIBRATED=boot_20261128 \
CROSSINK_SIMULATOR_INTERNAL_POOLS=130828,64384,2044 \
.pio/build-sim/simulator-X3/"InterLeaf X3" "$@"
