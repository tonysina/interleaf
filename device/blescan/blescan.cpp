// Phase 6 diagnostic: scan only, with InterLeaf's exact build setup and the same scan
// parameters as BleKeyboardHost (active, continuous window == interval, no duplicate
// filter). Prints one line per second: reports seen, free heap. If the controller
// stalls the way InterLeaf's keyboard mode does, the count stops rising and the
// host reports "HCI wait for ack" when the 5 s scan ends.
// Build: pio run -e blescan. Not part of the firmware.
#include <Arduino.h>
#include <NimBLEDevice.h>
#include <esp_system.h>

namespace {
volatile uint32_t reports = 0;
volatile uint32_t scansEnded = 0;

class Callbacks : public NimBLEScanCallbacks {
  void onResult(const NimBLEAdvertisedDevice*) override { reports = reports + 1; }
  void onScanEnd(const NimBLEScanResults&, int reason) override {
    scansEnded = scansEnded + 1;
    Serial.printf("[SCAN] end reason=%d\n", reason);
  }
} callbacks;

uint32_t started = 0;
}  // namespace

// The shared build wraps these for InterLeaf's crash screen; pass them straight through here.
extern "C" void __real_panic_abort(const char* message);
extern "C" void __real_panic_print_backtrace(const void* frame, int core);
extern "C" void __wrap_panic_abort(const char* message) { __real_panic_abort(message); }
extern "C" void __wrap_panic_print_backtrace(const void* frame, int core) { __real_panic_print_backtrace(frame, core); }

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.printf("[SCAN] boot reset=%d free=%u\n", static_cast<int>(esp_reset_reason()),
                static_cast<unsigned>(ESP.getFreeHeap()));
  NimBLEDevice::init("blescan");
  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setScanCallbacks(&callbacks, true);
  scan->setMaxResults(0);
  scan->setActiveScan(true);
  scan->setInterval(160);
  scan->setWindow(160);
  started = millis();
  Serial.printf("[SCAN] start free=%u\n", static_cast<unsigned>(ESP.getFreeHeap()));
}

void loop() {
  static uint32_t lastPrint = 0;
  NimBLEScan* scan = NimBLEDevice::getScan();
  if (!scan->isScanning() && millis() - started < 60000) scan->start(5000, false, true);
  if (millis() - lastPrint >= 1000) {
    lastPrint = millis();
    Serial.printf("[SCAN] t=%lus reports=%lu ended=%lu free=%u\n", (millis() - started) / 1000,
                  static_cast<unsigned long>(reports), static_cast<unsigned long>(scansEnded),
                  static_cast<unsigned>(ESP.getFreeHeap()));
  }
  if (millis() - started >= 60000 && millis() - started < 61000) Serial.println("[SCAN] SURVIVED 60 s");
  delay(10);
}
