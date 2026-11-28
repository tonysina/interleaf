#!/bin/sh
# Run the X3 simulator with its heap pool sized and started like this X3's heap.
# The simulator counts malloc/new/heap_caps from the firmware, task stacks and the frame buffer
# (simulator/src/SimulatorHeapHooks.cpp); what runs before main() on the device (ESP-IDF, FreeRTOS,
# static constructors) is folded into the start value:
#   device  "[MEM] Boot: heap free=203248 total=249088 ... maxAlloc=114676"  (device/measurements/boot_20261128.log:23)
#   sim run with INTERNAL_FREE=249088 printed "[MEM] Boot: heap free=249024", i.e. 64 B used before that line,
#   so INTERNAL_FREE = 203248 + 64 = 203312. Re-check after firmware changes that move allocations before [MEM] Boot.
# Build first: PLATFORMIO_BUILD_DIR=.pio/build-sim pio run -e simulator-X3
cd "$(dirname "$0")/../.." || exit 1
CROSSINK_SIMULATOR_RESOURCE_MODE=on CROSSINK_SIMULATOR_RESOURCE_CALIBRATED=boot_20261128 \
CROSSINK_SIMULATOR_INTERNAL_TOTAL=249088 \
CROSSINK_SIMULATOR_INTERNAL_FREE=203312 CROSSINK_SIMULATOR_INTERNAL_LARGEST=114676 \
exec .pio/build-sim/simulator-X3/program "$@"
