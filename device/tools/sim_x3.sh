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
CROSSINK_SIMULATOR_RESOURCE_MODE=on CROSSINK_SIMULATOR_RESOURCE_CALIBRATED=boot_20261128 \
CROSSINK_SIMULATOR_INTERNAL_POOLS=114764,77464,2044 \
.pio/build-sim/simulator-X3/program "$@"
