#!/bin/sh
# Run the X3 simulator with its heap pool sized and started like this X3's heap.
# The simulator counts malloc/new/heap_caps from the firmware, task stacks and the frame buffer
# (simulator/src/SimulatorHeapHooks.cpp); what runs before main() on the device (ESP-IDF, FreeRTOS,
# static constructors) is folded into the start value:
#   device  "[MEM] Boot: heap free=203248 total=249088 ... maxAlloc=114676"  (cold boot, device/measurements/boot_20261128.log:23)
#   sim run with INTERNAL_FREE=249088 printed "[MEM] Boot: heap free=249024", i.e. 64 B used before that line,
#   The wake boot reads 408 B lower: "[MEM] Boot: heap free=202840" (device/measurements/walk_20261128.log:234).
#   The lower boot is used so neither reads optimistic: INTERNAL_FREE = 202840 + 64 = 202904. Re-check after firmware changes that move allocations before [MEM] Boot.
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
CROSSINK_SIMULATOR_INTERNAL_TOTAL=249088 \
CROSSINK_SIMULATOR_INTERNAL_FREE=202904 CROSSINK_SIMULATOR_INTERNAL_LARGEST=114676 \
.pio/build-sim/simulator-X3/program "$@"
