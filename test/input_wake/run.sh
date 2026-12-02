#!/bin/sh
set -eu
cd "$(dirname "$0")"
BUILD_DIR=$(mktemp -d "${TMPDIR:-/tmp}/crossink-input-wake.XXXXXX")
trap 'rm -rf "$BUILD_DIR"' EXIT
for device in X3; do
  c++ -std=c++17 -Wall -Wextra -Werror -Wno-unused-parameter -DARDUINO_ARCH_ESP32=1 \
    -DFREEINK_CAP_TOUCH=0 -DFREEINK_DEVICE_${device}=1 \
    -Istubs -I../../lib/hal -I../../freeink-sdk/libs/hardware/InputManager/include \
    -I../../freeink-sdk/libs/hardware/BoardConfig/include \
    InputWakeTest.cpp ../../lib/hal/InputWake.cpp \
    ../../freeink-sdk/libs/hardware/InputManager/src/InputManager.cpp -o "$BUILD_DIR/test_$device"
  for scenario in normal shared-service signal-failure service-failure partial-attach-failure partial-type-failure touch-attach-failure other-touch-controller toggle timeout-wrap; do
    "$BUILD_DIR/test_$device" "$scenario"
  done
  "$BUILD_DIR/test_$device" capture-backend
done
