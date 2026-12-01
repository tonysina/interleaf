#pragma once

#include <cstdint>
#include <memory>

// The Bluetooth keyboard mode's radio. The device implementation wraps the SDK's
// BleKeyboardHost (NimBLE); the simulator implementation fakes two keyboards,
// connects instantly, and turns host keyboard input into events (see
// simulator/src/HalGPIO.cpp). The activity only talks to this interface, so the
// pairing, typing and test flows are identical in both builds.
namespace keyboardradio {

// Special keys the mode cares about; printable keys arrive as `ch` instead.
enum class SpecialKey : uint8_t { None = 0, Enter, Backspace, Tab, Escape, Left, Right, Up, Down };

struct Device {
  char addr[18] = {0};  // "AA:BB:CC:DD:EE:FF"
  char name[32] = {0};  // falls back to the address when unnamed
  bool hid = false;     // scan result advertises HID (a keyboard, mouse...); false for bonds
};

// Modifier bits held with a key (KeyEvent::mods). Ctrl+letter arrives as ch = the US letter with Ctrl set: a
// shortcut, never text. AltGr is the right Alt key (layouts read it for their third and fourth column).
enum Mod : uint8_t { ModCtrl = 0x01, ModShift = 0x02, ModAlt = 0x04, ModAltGr = 0x08, ModGui = 0x10 };

struct KeyEvent {
  char ch = 0;  // printable US ASCII (after Caps Lock), or 0
  SpecialKey special = SpecialKey::None;
  uint8_t mods = 0;     // Mod bits
  uint8_t keycode = 0;  // HID usage when the radio knows it (device), else 0 (simulator)
};

class Radio {
 public:
  virtual ~Radio() = default;

  // Route host keyboard input to the mode (simulator); no-op on the device.
  virtual void setActive(bool active) = 0;

  // Device: runs the SDK begin() on a start task after the heap check in
  // KeyboardRadioPolicy.h, so the blocking NimBLE init cannot stall the main
  // loop. True once accepted; isRunning()/startFailed() report the outcome.
  virtual bool start() = 0;
  virtual void stop() = 0;
  virtual bool isRunning() const = 0;
  virtual bool startFailed() const = 0;

  virtual void scan(uint32_t durationMs) = 0;
  virtual bool isScanning() const = 0;
  virtual uint8_t deviceCount() const = 0;
  virtual const Device& device(uint8_t index) const = 0;

  virtual bool connect(const char* addr) = 0;
  virtual void disconnect() = 0;
  virtual bool isConnected() const = 0;
  virtual bool isConnecting() const = 0;
  virtual const char* connectedName() const = 0;

  // Reconnect to whichever bonded keyboard wakes up first; refused with no bonds, or while scanning.
  virtual bool armBondedReconnect() = 0;
  virtual uint8_t bondedCount() const = 0;
  virtual const Device& bonded(uint8_t index) const = 0;
  virtual void forget(const char* addr) = 0;

  virtual bool takePairingPasskey(uint32_t& passkey) = 0;

  // Cheap per-loop pump.
  virtual void poll() = 0;
  // Pop the next key; false when none.
  virtual bool popKey(KeyEvent& out) = 0;
};

std::unique_ptr<Radio> createRadio();

}  // namespace keyboardradio
