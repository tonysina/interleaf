#include "KeyboardRadio.h"

#include "KeyboardRadioPolicy.h"

#ifdef SIMULATOR

// The simulator never runs the NimBLE stack: two fake keyboards answer the
// scan, a "connect" resolves over a couple of polls (connecting -> passkey ->
// connected + bonded), and the host keyboard becomes the key stream through
// the capture queue in simulator/src/HalGPIO.cpp.
#include <HalPowerManager.h>
#include <SimulatorInput.h>
#include <esp_heap_caps.h>
#include <unistd.h>

#include <cstdlib>
#include <cstring>

namespace keyboardradio {
namespace {

constexpr char kFakeAddrs[2][18] = {"AA:BB:CC:DD:EE:01", "AA:BB:CC:DD:EE:02"};
constexpr char kFakeNames[2][32] = {"InterLeaf Test Keyboard", "Desk Keyboard"};
constexpr uint32_t kFakePasskey = 123456;
// Device evidence (interleaf_device5_bufdefaults.log): last scan result 11:37:04.360, "HCI wait for ack returned
// 19" at 11:37:09.744 (5.4 s later), interrupt watchdog panic at 11:37:10.728. Same in device4 (11:25:16.369).
constexpr uint32_t kHciAckTimeoutMs = 5400;
constexpr int kDeviceRuleExitCode = 86;
// What the NimBLE stack holds once started, as measured on the device (interleaf_device6_cpulock.log 11:53:17-18:
// keyboard mode entry free=127,296 largest=114,676 -> "[BLE] [MEM] started" free=78,056 largest=69,620). The
// largest block drops by 45,056 (0xB000), so one block that size, plus the rest of the 49,240 as a small block.
constexpr size_t kBleBigBlock = 45056 - 12;  // - 12: the poison overhead the simulator adds
constexpr size_t kBleSmallBlock = 4184 - 12;

class FakeRadio final : public Radio {
 public:
  void setActive(bool active) override { ::simulatorKeyboard::captureSet(active); }
  bool start() override {
    // Mirror of DeviceRadio::start: the idle loop drops the CPU to 10 MHz after 1 s and the real controller
    // stops answering then, so the radio holds full speed while it runs (poll() enforces the rule).
    if (!cpuLock.acquire()) {
      LOG_ERR("BLE", "OOM: CPU lock, Bluetooth not started");
      return false;
    }
    return startHoldingCpuLock(cpuLock, [this] { return startFake(); });
  }
  bool startFake() {
    // The simulator does not run NimBLE: charge the heap what the device's stack takes, or the editor and
    // pairing screens read 49 KB optimistic.
    bleBig = heap_caps_malloc(kBleBigBlock, MALLOC_CAP_INTERNAL);
    bleSmall = heap_caps_malloc(kBleSmallBlock, MALLOC_CAP_INTERNAL);
    if (!bleBig || !bleSmall) LOG_ERR("BLE", "[MEM] simulator could not reserve the NimBLE stack's heap");
    running = true;
    return true;
  }
  void stop() override {
    stopHoldingCpuLock(cpuLock, [this] {
      heap_caps_free(bleBig);
      heap_caps_free(bleSmall);
      bleBig = bleSmall = nullptr;
    });
    frozenSince = 0;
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

  void scan(uint32_t durationMs) override {
    scanning = running && durationMs != 0;
    scanPolls = 0;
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
    stepsLeft = 300;
    passkeyPending = !isBonded(addr);  // a first pairing shows its passkey while connecting
    std::snprintf(pendingAddr, sizeof(pendingAddr), "%s", addr);
    return true;
  }
  void disconnect() override {
    reconnecting = false;
    connecting = false;
    connected = false;
    connectedName_[0] = '\0';
  }
  bool isConnected() const override { return connected; }
  bool isConnecting() const override { return connecting; }
  const char* connectedName() const override { return connectedName_; }

  bool armBondedReconnect() override {
    if (!running || bondCount == 0 || scanning) return false;
    std::snprintf(pendingBondAddr, sizeof(pendingBondAddr), "%s", bonds[0].addr);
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
        if (connected && std::strcmp(bonds[i].name, connectedName_) == 0) disconnect();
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
    if (controllerFrozen()) return;  // a frozen controller delivers nothing: no scan results, no connect steps
    // The fake devices appear on the first poll of a scan; the scan ends about 150 polls later.
    if (scanning) {
      // CROSSPOINT_SIM_BT_NONE: no keyboard answers the scan (shows the Keyboard tab's empty state).
      static const bool noneAnswer = std::getenv("CROSSPOINT_SIM_BT_NONE") != nullptr;
      if (scanPolls++ == 0 && !noneAnswer) {
        for (uint8_t i = 0; i < 2; ++i) {
          std::snprintf(devices[i].addr, sizeof(devices[i].addr), "%s", kFakeAddrs[i]);
          std::snprintf(devices[i].name, sizeof(devices[i].name), "%s", kFakeNames[i]);
          devices[i].hid = true;
        }
        devicesSeen = 2;
      } else if (scanPolls > 150) {
        scanning = false;
      }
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
    }
    if (!connected) caps = false;  // as on the device: Caps Lock does not outlive the link
    uint8_t leds = 0;
    // No keyboard to light: log the report the device would write, so a scripted run shows it.
    if (capsLed.update(connected, caps, leds)) LOG_INF("BLE", "Caps Lock LED report 0x%02x", leds);
  }

  bool popKey(KeyEvent& out) override {
    if (running && powerManager.lowPower()) return false;
    char ch = 0;
    int special = 0;
    uint8_t mods = 0;
    do {
      if (!::simulatorKeyboard::pop(ch, special, mods)) return false;
      if (special != ::simulatorKeyboard::CapsLock) break;
      caps = !caps;  // toggled and swallowed, as DeviceRadio::popKey does with the HID usage
    } while (true);
    out.ch = applyCaps(caps, ch);
    out.special = static_cast<SpecialKey>(special);
    out.mods = mods;
    out.keycode = 0;  // the host keyboard gives text, not HID usages
    return true;
  }

 private:
  // Device rule (phase 6 crash): with the CPU at 10 MHz the BLE controller stops answering. Fail the way the
  // device does: freeze, log loudly, then die like the interrupt watchdog (a non-zero exit fails any run).
  bool controllerFrozen() {
    if (!powerManager.lowPower()) {
      frozenSince = 0;
      return false;
    }
    const uint32_t now = millis();
    if (frozenSince == 0) {
      frozenSince = now ? now : 1;
      LOG_ERR("BLE",
              "SIMULATOR DEVICE RULE VIOLATED: CPU in low-power mode (10 MHz) while the radio runs; the "
              "controller stops answering (device: interleaf_device5_bufdefaults.log 11:37:04-11:37:10). "
              "Hold HalPowerManager::Lock while the radio runs.");
    } else if (now - frozenSince >= kHciAckTimeoutMs) {
      LOG_ERR("BLE", "SIMULATOR DEVICE RULE VIOLATED: HCI wait for ack returned 19, Host reset, interrupt watchdog");
      _exit(kDeviceRuleExitCode);
    }
    return true;
  }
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

  CpuLockHold<HalPowerManager::Lock> cpuLock;
  void* bleBig = nullptr;
  void* bleSmall = nullptr;
  uint32_t frozenSince = 0;
  bool running = false;
  bool scanning = false;
  uint8_t devicesSeen = 0;
  int scanPolls = 0;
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
  bool caps = false;
  CapsLedSync capsLed;
};

}  // namespace

std::unique_ptr<Radio> createRadio() { return std::make_unique<FakeRadio>(); }

}  // namespace keyboardradio

#else  // device: the SDK's BleKeyboardHost (NimBLE)

#include <BleKeyboardHost.h>
#include <HalPowerManager.h>
#include <Logging.h>
#include <NimBLEDevice.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <atomic>
#include <cstdio>

namespace keyboardradio {
namespace {

freeink::BleKeyboardHost& host() { return freeink::BleKeyboardHost::getInstance(); }

// Finds the keyboard's HID Output report, where its LED byte (bit 1 = Caps Lock) goes: a Report characteristic
// (0x2A4D) of the HID service (0x1812) whose Report Reference descriptor (0x2908) says type 2. The SDK owns the link.
// The lookup waits on GATT round trips (discovery, a descriptor read), so DeviceRadio::poll() runs it once per link.
// shortcut: the first writable Output report is taken as the LED report; a keyboard with several Output reports
// would need its report map parsed for the LED usage page.
NimBLERemoteCharacteristic* findLedReport() {
  for (NimBLEClient* client : NimBLEDevice::getConnectedClients()) {
    NimBLERemoteService* hid = client->getService(NimBLEUUID(static_cast<uint16_t>(0x1812)));
    if (!hid) continue;
    for (NimBLERemoteCharacteristic* c : hid->getCharacteristics(false)) {
      if (!c || c->getUUID() != NimBLEUUID(static_cast<uint16_t>(0x2A4D))) continue;
      if (!c->canWrite() && !c->canWriteNoResponse()) continue;
      NimBLERemoteDescriptor* ref = c->getDescriptor(NimBLEUUID(static_cast<uint16_t>(0x2908)));
      if (!ref) continue;
      const NimBLEAttValue v = ref->readValue();
      if (v.size() < 2 || v[1] != 0x02) continue;
      return c;
    }
  }
  return nullptr;
}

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
    if (!cpuLock.acquire()) {
      LOG_ERR("BLE", "OOM: CPU lock, Bluetooth not started");
      return false;
    }
    const bool started = startHoldingCpuLock(cpuLock, [] {
      startTaskDone.store(false, std::memory_order_release);
      if (xTaskCreate(startTaskEntry, "kb-bt-start", 3072, nullptr, 2, nullptr) != pdPASS) {
        LOG_ERR("BLE", "Could not create the Bluetooth start task");
        return false;
      }
      return true;
    });
    starting = started;
    return started;
  }
  void stop() override {
    // end() is a no-op until begin() finishes on kb-bt-start; stopping in that window would leave NimBLE up with no
    // owner and no CPU lock, so wait for the start task first.
    constexpr TickType_t kStartWaitStep = pdMS_TO_TICKS(20);
    constexpr int kStartWaitSteps = 3000 / 20;
    int waited = 0;
    while (starting && !startTaskDone.load(std::memory_order_acquire) && waited < kStartWaitSteps) {
      vTaskDelay(kStartWaitStep);
      ++waited;
    }
    if (starting && !startTaskDone.load(std::memory_order_acquire)) {
      LOG_ERR("BLE", "Stop: start task still running after 3 s, stopping anyway");
    }
    starting = false;
    stopHoldingCpuLock(cpuLock, [] { host().end(1000); });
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
    cached_.hid = d.hid;
    return cached_;
  }

  bool connect(const char* addr) override { return host().connect(addr); }
  void disconnect() override { host().disconnect(); }
  bool isConnected() const override { return host().isConnected(); }
  bool isConnecting() const override { return host().isConnecting(); }
  const char* connectedName() const override { return host().connectedName(); }

  bool armBondedReconnect() override { return host().armBondedReconnect(freeink::PickPolicy::First, nullptr); }
  uint8_t bondedCount() const override { return host().pairedCount(); }
  const Device& bonded(const uint8_t index) const override {
    const auto& b = host().paired(index);
    std::snprintf(cached_.addr, sizeof(cached_.addr), "%s", b.addr);
    std::snprintf(cached_.name, sizeof(cached_.name), "%s", b.name);
    cached_.hid = false;
    return cached_;
  }
  void forget(const char* addr) override { host().forget(addr); }

  bool takePairingPasskey(uint32_t& passkey) override { return host().takePairingPasskey(passkey); }

  void poll() override {
    host().poll();
    if (!host().isConnected()) {  // Caps Lock and the LED report do not outlive the link
      caps_ = false;
      ledReport_ = nullptr;
      ledLookupDone_ = false;
    }
    uint8_t leds = 0;
    if (capsLed_.update(host().isConnected(), caps_, leds)) {
      if (!ledLookupDone_) {
        ledReport_ = findLedReport();
        ledLookupDone_ = true;
      }
      if (!ledReport_ || !ledReport_->writeValue(&leds, 1, !ledReport_->canWriteNoResponse())) {
        LOG_DBG("BLE", "Caps Lock LED not set (no writable output report)");
      }
    }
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
    do {
      if (!host().popKey(k)) return false;
      // Caps Lock is a state of ours (the SDK passes it through with no char): toggle and swallow the press.
      if (k.keycode != kHidCapsLock) break;
      if (k.pressed) caps_ = !caps_;
    } while (true);
    out.ch = 0;
    out.mods = modsFromHid(k.mods);
    out.keycode = k.keycode;
    if (k.ch != 0) {
      out.ch = applyCaps(caps_, k.ch);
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
  bool caps_ = false;
  CapsLedSync capsLed_;
  // shortcut: NimBLE owns the characteristic until the link's services go; poll() drops the pointer when it sees the
  // link down, so a drop and reconnect between two polls would keep a stale one (key it to the conn handle if seen).
  NimBLERemoteCharacteristic* ledReport_ = nullptr;
  bool ledLookupDone_ = false;                 // per link, also when the keyboard has no LED report
  CpuLockHold<HalPowerManager::Lock> cpuLock;  // full CPU speed while the radio runs
  mutable Device cached_{};                    // one row copied out per call; valid until the next call
};

}  // namespace

std::unique_ptr<Radio> createRadio() { return std::make_unique<DeviceRadio>(); }

}  // namespace keyboardradio

#endif
