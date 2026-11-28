#!/bin/sh
# Run the CrossInk X3 simulator with the heap figures measured on this X3.
# Source: device/measurements/boot_20261128.log (flashed build e3c5d062c, reading an EPUB with SD font Lexend Deca 20):
#   "[MEM] Periodic: heap free=88480 total=249088 min=44924 maxAlloc=73716"
# shortcut: the simulator only counts heap_caps_* allocations, so free stays at this value; re-measure after a firmware change.
# Build first: PLATFORMIO_BUILD_DIR=.pio/build-sim pio run -e simulator-X3
cd "$(dirname "$0")/../.." || exit 1
CROSSINK_SIMULATOR_RESOURCE_MODE=on CROSSINK_SIMULATOR_INTERNAL_TOTAL=249088 \
CROSSINK_SIMULATOR_INTERNAL_FREE=88480 CROSSINK_SIMULATOR_INTERNAL_LARGEST=73716 \
exec .pio/build-sim/simulator-X3/program "$@"
