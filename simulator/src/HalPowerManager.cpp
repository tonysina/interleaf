#include "HalPowerManager.h"

#include "HalGPIO.h"

HalPowerManager powerManager;

void HalPowerManager::begin() {}
void HalPowerManager::startDeepSleep(HalGPIO& gpio) const { gpio.startDeepSleep(); }
// Same rule as lib/hal/HalPowerManager.cpp: low power only when no Lock is held.
void HalPowerManager::setPowerSaving(bool enable) { isLowPower = enable && lockCount == 0; }
uint16_t HalPowerManager::getBatteryPercentage() const { return 100; }

HalPowerManager::Lock::Lock() {
  ++powerManager.lockCount;
  powerManager.isLowPower = false;
}
HalPowerManager::Lock::~Lock() { --powerManager.lockCount; }
