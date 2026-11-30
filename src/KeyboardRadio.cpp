#include "KeyboardRadio.h"

#include "KeyboardRadioPolicy.h"

#ifdef SIMULATOR

// The simulator never runs the NimBLE stack: two fake keyboards answer the
// scan, a "connect" resolves over a couple of polls (connecting -> passkey ->
// connected + bonded), and the host keyboard becomes the key stream through
// the capture queue in simulator/src/HalGPIO.cpp.
#include <SimulatorInput.h>

#include <cstring>

namespace keyboardradio {
namespace {

constexpr char kFakeAddrs[2][18] = {"AA:BB:CC:DD:EE:01", "AA:BB:CC:DD:EE:02"};
constexpr char kFakeNames[2][32] = {"InterLeaf Test Keyboard", "Desk Keyboard"};
constexpr uint32_t kFakePasskey = 123456;

class FakeRadio final : public Radio {
 public:
  void setActive(bool active) override { ::simulatorKeyboard::captureSet(active); }
  bool start() override {
    running = true;
    return true;
  }
  void stop() override {
    running = false;
    scanning = false;
    devicesSeen = 0;
    connecting = false;
    connected = false;
    reconnecting = false;
    passkeyPending = false;
    bondCount = 0;
  }
  bool isRunning() const override { return running; }
  bool startFailed() const override { return false; }

  void scan(uint32_t) override {
    if (running) scanning = true;
  }
  bool isScanning() const override { return scanning; }
  uint8_t deviceCount() const override { return devicesSeen; }
  const Device& device(uint8_t index) const override {
    if (index >= devicesSeen) index = 0;
    return devices[index];
  }

  bool connect(const char* addr) override {
    if (!running || !isBondable(addr)) return false;
    connecting = true;
    stepsLeft = 2;
    std::snprintf(pendingAddr, sizeof(pendingAddr), "%s", addr);
    return true;
  }
  void disconnect() override {
    connecting = false;
    connected = false;
    connectedName_[0] = '\0';
  }
  bool isConnected() const override { return connected; }
  bool isConnecting() const override { return connecting; }
  const char* connectedName() const override { return connectedName_; }

  bool armBondedReconnect(const char* addr) override {
    if (!running || !isBonded(addr)) return false;
    std::snprintf(pendingBondAddr, sizeof(pendingBondAddr), "%s", addr);
    reconnecting = true;
    return true;
  }
  uint8_t bondedCount() const override { return bondCount; }
  const Device& bonded(uint8_t index) const override {
    if (index >= bondCount) index = 0;
    return bonds[index];
  }
  void forget(const char* addr) override {
    for (uint8_t i = 0; i < bondCount; ++i) {
      if (std::strcmp(bonds[i].addr, addr) == 0) {
        for (uint8_t j = i; j + 1 < bondCount; ++j) bonds[j] = bonds[j + 1];
        --bondCount;
        return;
      }
    }
  }

  bool takePairingPasskey(uint32_t& passkey) override {
    if (!passkeyPending) return false;
    passkeyPending = false;
    passkey = kFakePasskey;
    return true;
  }

  void poll() override {
    if (!running) return;
    // The scan "completes" on the next poll so the UI shows the fake list.
    if (scanning && devicesSeen == 0) {
      for (uint8_t i = 0; i < 2; ++i) {
        std::snprintf(devices[i].addr, sizeof(devices[i].addr), "%s", kFakeAddrs[i]);
        std::snprintf(devices[i].name, sizeof(devices[i].name), "%s", kFakeNames[i]);
      }
      devicesSeen = 2;
      scanning = false;
    }
    if (reconnecting) {
      reconnecting = false;
      connect(pendingBondAddr);
    }
    if (connecting && --stepsLeft == 0) {
      connecting = false;
      connected = true;
      const char* name = nullptr;
      for (uint8_t i = 0; i < bondCount; ++i) {
        if (std::strcmp(bonds[i].addr, pendingAddr) == 0) name = bonds[i].name;
      }
      if (!name) {
        for (uint8_t i = 0; i < devicesSeen; ++i) {
          if (std::strcmp(devices[i].addr, pendingAddr) == 0) name = devices[i].name;
        }
      }
      std::snprintf(connectedName_, sizeof(connectedName_), "%s", name ? name : pendingAddr);
      addBond(pendingAddr, connectedName_);
      passkeyPending = true;
    }
  }

  bool popKey(KeyEvent& out) override {
    char ch = 0;
    int special = 0;
    if (!::simulatorKeyboard::pop(ch, special)) return false;
    out.ch = ch;
    out.special = static_cast<SpecialKey>(special);
    return true;
  }

 private:
  bool isBondable(const char* addr) const {
    if (isBonded(addr)) return true;
    for (uint8_t i = 0; i < devicesSeen; ++i) {
      if (std::strcmp(devices[i].addr, addr) == 0) return true;
    }
    return false;
  }
  bool isBonded(const char* addr) const {
    for (uint8_t i = 0; i < bondCount; ++i) {
      if (std::strcmp(bonds[i].addr, addr) == 0) return true;
    }
    return false;
  }
  void addBond(const char* addr, const char* name) {
    if (isBonded(addr) || bondCount >= 4) return;
    std::snprintf(bonds[bondCount].addr, sizeof(bonds[bondCount].addr), "%s", addr);
    std::snprintf(bonds[bondCount].name, sizeof(bonds[bondCount].name), "%s", name);
    ++bondCount;
  }

  bool running = false;
  bool scanning = false;
  uint8_t devicesSeen = 0;
  Device devices[2];
  bool connecting = false;
  int stepsLeft = 0;
  char pendingAddr[18] = {0};
  bool connected = false;
  char connectedName_[32] = {0};
  bool reconnecting = false;
  char pendingBondAddr[18] = {0};
  bool passkeyPending = false;
  uint8_t bondCount = 0;
  Device bonds[4];
};

}  // namespace

std::unique_ptr<Radio> createRadio() { return std::make_unique<FakeRadio>(); }

}  // namespace keyboardradio

#else  // device: the SDK's BleKeyboardHost (NimBLE)

#include <BleKeyboardHost.h>
#include <HalPowerManager.h>
#include <Logging.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <atomic>
#include <cstdio>

namespace keyboardradio {
namespace {

freeink::BleKeyboardHost& host() { return freeink::BleKeyboardHost::getInstance(); }

// begin() blocks while the controller and host task come up; run it on its own
// task (CrossPoint's SdkRadio pattern) so the main loop never stalls.
std::atomic<bool> startTaskDone{false};

void startTaskEntry(void*) {
  host().begin("InterLeaf");
  startTaskDone.store(true, std::memory_order_release);
  vTaskDelete(nullptr);
}

class DeviceRadio final : public Radio {
 public:
  void setActive(bool) override {}  // device keys arrive over BLE, not a host queue
  bool start() override {
    // The X3 check (CrossPoint RadioPolicy, measured): refuse below 81,920 B
    // free or a 32 KiB largest block; log both sides of the start.
    const uint32_t freeBefore = static_cast<uint32_t>(ESP.getFreeHeap());
    const uint32_t largestBefore = static_cast<uint32_t>(ESP.getMaxAllocHeap());
    LOG_INF("BLE", "Start check: free=%u largest=%u (need %u free, %u block)", freeBefore, largestBefore,
            kMinimumFreeBytes, kMinimumLargestBlockBytes);
    if (!canStart(freeBefore, largestBefore)) {
      LOG_ERR("BLE", "[MEM] start refused: free=%u largest=%u", freeBefore, largestBefore);
      return false;
    }
    // The idle loop drops the CPU to 10 MHz after 1 s; the BLE controller then stops
    // answering HCI and hangs on the host's reset (phase 6 device crash). Hold full
    // speed for as long as the radio runs.
    cpuLock = std::make_unique<HalPowerManager::Lock>();
    startTaskDone.store(false, std::memory_order_release);
    if (xTaskCreate(startTaskEntry, "kb-bt-start", 3072, nullptr, 2, nullptr) != pdPASS) {
      LOG_ERR("BLE", "Could not create the Bluetooth start task");
      cpuLock.reset();
      return false;
    }
    starting = true;
    return true;
  }
  void stop() override {
    host().end(1000);
    cpuLock.reset();
  }
  bool isRunning() const override { return host().isRunning(); }
  bool startFailed() const override { return starting && startTaskDone.load(std::memory_order_acquire); }

  void scan(const uint32_t durationMs) override {
    if (durationMs == 0)
      host().stopScan();
    else
      host().startScan(durationMs);
  }
  bool isScanning() const override { return host().isScanning(); }
  uint8_t deviceCount() const override { return host().deviceCount(); }
  const Device& device(const uint8_t index) const override {
    const auto& d = host().device(index);
    std::snprintf(cached_.addr, sizeof(cached_.addr), "%s", d.addr);
    std::snprintf(cached_.name, sizeof(cached_.name), "%s", d.name);
    return cached_;
  }

  bool connect(const char* addr) override { return host().connect(addr); }
  void disconnect() override { host().disconnect(); }
  bool isConnected() const override { return host().isConnected(); }
  bool isConnecting() const override { return host().isConnecting(); }
  const char* connectedName() const override { return host().connectedName(); }

  bool armBondedReconnect(const char* addr) override { return host().armSelectedPeerReconnect(addr); }
  uint8_t bondedCount() const override { return host().pairedCount(); }
  const Device& bonded(const uint8_t index) const override {
    const auto& b = host().paired(index);
    std::snprintf(cached_.addr, sizeof(cached_.addr), "%s", b.addr);
    std::snprintf(cached_.name, sizeof(cached_.name), "%s", b.name);
    return cached_;
  }
  void forget(const char* addr) override { host().forget(addr); }

  bool takePairingPasskey(uint32_t& passkey) override { return host().takePairingPasskey(passkey); }

  void poll() override {
    host().poll();
    if (starting && startTaskDone.load(std::memory_order_acquire)) {
      starting = false;
      if (host().isRunning()) {
        LOG_INF("BLE", "[MEM] started: free=%u largest=%u", static_cast<uint32_t>(ESP.getFreeHeap()),
                static_cast<uint32_t>(ESP.getMaxAllocHeap()));
      }
    }
  }

  bool popKey(KeyEvent& out) override {
    freeink::KeyEvent k;
    if (!host().popKey(k)) return false;
    out.ch = 0;
    if (k.ch != 0) {
      out.ch = k.ch;
      out.special = SpecialKey::None;
      return true;
    }
    using S = freeink::SpecialKey;
    switch (k.special) {
      case S::Enter:
        out.special = SpecialKey::Enter;
        break;
      case S::Backspace:
        out.special = SpecialKey::Backspace;
        break;
      case S::Tab:
        out.special = SpecialKey::Tab;
        break;
      case S::Escape:
        out.special = SpecialKey::Escape;
        break;
      case S::Left:
        out.special = SpecialKey::Left;
        break;
      case S::Right:
        out.special = SpecialKey::Right;
        break;
      case S::Up:
        out.special = SpecialKey::Up;
        break;
      case S::Down:
        out.special = SpecialKey::Down;
        break;
      default:
        out.special = SpecialKey::None;
        break;
    }
    return true;
  }

 private:
  bool starting = false;
  std::unique_ptr<HalPowerManager::Lock> cpuLock;  // full CPU speed while the radio runs
  mutable Device cached_{};                        // one row copied out per call; valid until the next call
};

}  // namespace

std::unique_ptr<Radio> createRadio() { return std::make_unique<DeviceRadio>(); }

}  // namespace keyboardradio

#endif
