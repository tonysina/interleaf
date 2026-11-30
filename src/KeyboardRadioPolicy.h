#pragma once

#include <cstdint>

// The pure start decision for the Bluetooth keyboard mode, free of ESP32 types
// so the host tests can run it.
namespace keyboardradio {

// X3 numbers from CrossPoint's RadioPolicy (measured in every X3 stack start):
// the NimBLE host + controller take 49,152 to 51,188 B of internal RAM.
inline constexpr uint32_t kStackBytes = 49152;
// The keyboard runs alone in its restart mode, but the mode still needs a
// 32 KiB block beside the stack for render buffers and the activity's state.
inline constexpr uint32_t kMinimumLargestBlockBytes = 32768;
// A start with less free than the stack plus that block can only roll back.
inline constexpr uint32_t kMinimumFreeBytes = kStackBytes + kMinimumLargestBlockBytes;  // 81,920

// Refuse when the heap is short in total (freeBytes) or in pieces (largest block).
inline constexpr bool canStart(const uint32_t freeBytes, const uint32_t largestBlockBytes) {
  return freeBytes >= kMinimumFreeBytes && largestBlockBytes >= kMinimumLargestBlockBytes;
}

// HID usage of the Caps Lock key. The SDK's key decode leaves it as ch == 0, special == None, keycode == 0x39.
inline constexpr uint8_t kHidCapsLock = 0x39;

// Caps Lock inverts letters only, so Shift+letter gives lowercase while it is on (as on a computer).
inline constexpr char applyCaps(const bool capsOn, const char ch) {
  const bool letter = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
  return capsOn && letter ? static_cast<char>(ch ^ 0x20) : ch;
}

}  // namespace keyboardradio
