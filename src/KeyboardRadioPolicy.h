#pragma once

#include <Memory.h>

#include <cstdint>
#include <memory>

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

// HID modifier byte (boot report byte 0: LCtrl 0x01, LShift 0x02, LAlt 0x04, LGui 0x08, then the right-hand
// keys << 4) -> KeyEvent::mods. Right Alt is AltGr, not Alt.
inline constexpr uint8_t modsFromHid(const uint8_t hid) {
  return static_cast<uint8_t>(((hid & 0x11) ? 0x01 : 0) | ((hid & 0x22) ? 0x02 : 0) | ((hid & 0x04) ? 0x04 : 0) |
                              ((hid & 0x40) ? 0x08 : 0) | ((hid & 0x88) ? 0x10 : 0));
}

// HID LED output report bit for Caps Lock (LED page usage 2; byte layout of the boot keyboard output report).
inline constexpr uint8_t kLedCapsLock = 0x02;

// Keeps the keyboard's Caps Lock light in step with our Caps Lock state: one write per change, and one on each
// new link (the keyboard may still show the light from the last link; our state starts off).
class CapsLedSync {
 public:
  // True when `report` must be written to the keyboard now.
  bool update(const bool linkUp, const bool capsOn, uint8_t& report) {
    if (!linkUp) {
      synced_ = false;
      return false;
    }
    if (synced_ && sent_ == capsOn) return false;
    synced_ = true;
    sent_ = capsOn;
    report = capsOn ? kLedCapsLock : 0;
    return true;
  }

 private:
  bool synced_ = false;
  bool sent_ = false;
};

// Phase 6 device crash: the idle loop drops the CPU to 10 MHz after 1 s and the BLE controller then stops
// answering, so a radio must hold HalPowerManager::Lock for as long as it runs. Both radios (device and
// simulator) start and stop through these two functions, and the host test checks the rule on them.
template <class Lock>
class CpuLockHold {
 public:
  // False when the lock object cannot be allocated: the radio must not start without it.
  bool acquire() {
    if (!lock_) lock_ = makeUniqueNoThrow<Lock>();
    return lock_ != nullptr;
  }
  void release() { lock_.reset(); }
  bool held() const { return lock_ != nullptr; }

 private:
  std::unique_ptr<Lock> lock_;
};

// startFn() begins the radio and returns false on failure; the lock is taken first and dropped again on failure.
// No lock (out of memory) means no start; callers acquire() first to log that case.
template <class Lock, class StartFn>
bool startHoldingCpuLock(CpuLockHold<Lock>& hold, StartFn&& startFn) {
  if (!hold.acquire()) return false;
  if (startFn()) return true;
  hold.release();
  return false;
}

// stopFn() shuts the radio down; only then is the lock dropped.
template <class Lock, class StopFn>
void stopHoldingCpuLock(CpuLockHold<Lock>& hold, StopFn&& stopFn) {
  stopFn();
  hold.release();
}

}  // namespace keyboardradio
