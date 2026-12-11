#include "HalTiltSensor.h"

#include <Logging.h>

#if defined(ARDUINO_ARCH_ESP32)
#include <BoardConfig.h>
#include <Wire.h>
#endif

HalTiltSensor halTiltSensor;  // Singleton instance

namespace {
#if defined(ARDUINO_ARCH_ESP32)
// The QMI8658 runs from the battery, so an MCU reset does not reset it. On an X3 it once kept a
// state in which it accepted the SDK's configuration but never took a reading (data-ready never
// set, data registers at reset values). A soft reset before the SDK configures it fixed that
// (measured in xteink-xperiments, 2026-12-04). The SDK's Imu driver has no reset, and the SDK is
// an upstream submodule, so the reset lives here.
uint8_t qmi8658Read(uint8_t addr, uint8_t reg) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(addr, static_cast<uint8_t>(1)) != 1) return 0;
  return Wire.read();
}

void softResetQmi8658() {
  const auto& s = BoardConfig::ACTIVE.sensors;
  if (s.imuType != BoardConfig::ImuType::Qmi8658 || s.i2cSda < 0 || s.i2cScl < 0) return;
  Wire.begin(s.i2cSda, s.i2cScl, s.i2cHz);  // the SDK's later begin() on the same pins is a no-op
  for (const uint8_t addr : {static_cast<uint8_t>(0x6B), static_cast<uint8_t>(0x6A)}) {
    if (qmi8658Read(addr, 0x00) != 0x05) continue;  // WHO_AM_I
    Wire.beginTransmission(addr);
    Wire.write(0x60);  // RESET register
    Wire.write(0xB0);  // soft reset command
    if (Wire.endTransmission() != 0) {
      LOG_ERR("GYR", "QMI8658 soft reset write failed");
      return;
    }
    for (int ms = 5; ms <= 50; ms += 5) {
      delay(5);
      if (qmi8658Read(addr, 0x4D) == 0x80) {  // reset-done flag
        LOG_INF("GYR", "QMI8658 soft reset done after %d ms", ms);
        return;
      }
    }
    LOG_ERR("GYR", "QMI8658 soft reset not confirmed after 50 ms");
    return;
  }
}
#else
void softResetQmi8658() {}
#endif
}  // namespace

bool HalTiltSensor::readGyro(float& gx, float& gy, float& gz) const {
  Imu::Sample sample;
  if (!_sdkImu.read(sample)) return false;
  gx = sample.gx;
  gy = sample.gy;
  gz = sample.gz;
  return true;
}

void HalTiltSensor::begin() {
#ifdef FORCE_TILT_SENSOR_AVAILABLE
  _available = true;
  _isAwake = false;
  _initMs = millis();
  _lastPollMs = millis();
  LOG_INF("GYR", "Tilt sensor override active via build flag");
  return;
#endif

  _available = false;
  softResetQmi8658();
  if (!_sdkImu.begin()) {
    LOG_ERR("GYR", "SDK IMU not found");
    return;
  }
  // Stand by even accelerometer-only parts; they cannot drive gyro page turns.
  if (!_sdkImu.sleep()) LOG_ERR("GYR", "IMU standby failed");
  _available = _sdkImu.hasGyroscope();
  if (!_available) {
    LOG_INF("GYR", "IMU has no gyroscope");
    return;
  }
  _initMs = millis();
  _lastPollMs = millis();
  LOG_INF("GYR", "SDK IMU initialized");
}

bool HalTiltSensor::wake() {
  if (!_available) {
    return false;
  }

  if (!_sdkImu.wake()) {
    LOG_ERR("GYR", "IMU wake failed");
    return false;
  }

  _lastPollMs = millis();
  _lastTiltMs = millis();
  _wakeMs = millis();
  _isAwake = true;
  return true;
}

bool HalTiltSensor::deepSleep() {
  if (!_available) {
    return false;
  }

  if (!_sdkImu.sleep()) {
    LOG_ERR("GYR", "IMU sleep failed");
    return false;
  }

  clearPendingEvents();
  _inTilt = false;
  _isAwake = false;
  return true;
}

void HalTiltSensor::update(const uint8_t enabled, const uint8_t direction, const uint8_t orientation,
                           const bool inReader, const uint8_t sensitivity) {
  if (!_available) {
    return;
  }

  const bool shouldBeAwake = (enabled != CrossPointTiltPageTurn::TILT_OFF) && inReader;

  // State machine: keep the sensor awake only while tilt is enabled in a reader.
  if (shouldBeAwake && !_isAwake) {
    _isAwake = wake();
    return;
  } else if (!shouldBeAwake && _isAwake) {
    _isAwake = !deepSleep();
    return;
  }

  // If disabled or outside a reader, skip polling and avoid unnecessary I2C traffic.
  if (!shouldBeAwake) {
    return;
  }

  const unsigned long now = millis();
  // Stabilization: discard readings during gyro startup transient
  if ((now - _wakeMs) < WAKE_STABILIZE_MS) {
    return;
  }

  if ((now - _lastPollMs) < POLL_INTERVAL_MS) {
    return;
  }
  _lastPollMs = now;

  float gx, gy, gz;
  if (!readGyro(gx, gy, gz)) {
    return;
  }

  // Map the gyro axis to the selected gesture based on reader orientation.
  // On the X3 PCB: X axis = left/right in portrait, Y axis = left/right in landscape.
  const bool forwardBack = direction == CrossPointTiltPageTurnDirection::TILT_FORWARD_BACK ||
                           direction == CrossPointTiltPageTurnDirection::TILT_FORWARD_BACK_INVERTED;
  const bool inverted = direction == CrossPointTiltPageTurnDirection::TILT_LEFT_RIGHT ||
                        direction == CrossPointTiltPageTurnDirection::TILT_FORWARD_BACK_INVERTED;
  float tiltAxis;
  switch (orientation) {
    case CrossPointOrientation::PORTRAIT:
      tiltAxis = forwardBack ? gy : gx;
      break;
    case CrossPointOrientation::INVERTED:
      tiltAxis = forwardBack ? -gy : -gx;
      break;
    case CrossPointOrientation::LANDSCAPE_CW:
      tiltAxis = forwardBack ? gx : -gy;
      break;
    case CrossPointOrientation::LANDSCAPE_CCW:
      tiltAxis = forwardBack ? -gx : gy;
      break;
    default:
      tiltAxis = forwardBack ? gy : gx;
      break;
  }
  if (inverted) {
    tiltAxis = -tiltAxis;
  }

  // Keep Normal's existing board calibration. Low stays below the Sticky's
  // ±245 dps range; High accepts gentler flicks without changing rearm/cooldown.
  float rateThreshold = RATE_THRESHOLD_DPS;
  if (sensitivity == TiltSensitivity::LOW_SENSITIVITY) rateThreshold *= 1.15f;
  if (sensitivity == TiltSensitivity::HIGH_SENSITIVITY) rateThreshold *= 0.75f;

  if (_inTilt) {
    // Wait for device to return to neutral before allowing next trigger
    if (fabsf(tiltAxis) < NEUTRAL_RATE_DPS) {
      _inTilt = false;
    }
  } else {
    // Check for new tilt gesture (with cooldown)
    if ((now - _lastTiltMs) >= COOLDOWN_MS) {
      if (tiltAxis > rateThreshold) {
        _tiltForwardEvent = true;
        _hadActivity = true;
        _inTilt = true;
        _lastTiltMs = now;
        LOG_INF("GYR", "Forward Trigger=(%.1f) dps", tiltAxis);
      } else if (tiltAxis < -rateThreshold) {
        _tiltBackEvent = true;
        _hadActivity = true;
        _inTilt = true;
        _lastTiltMs = now;
        LOG_INF("GYR", "Backward Trigger=(%.1f) dps", tiltAxis);
      }
    }
  }
}

bool HalTiltSensor::wasTiltedForward() {
  const bool val = _tiltForwardEvent;
  _tiltForwardEvent = false;
  return val;
}

bool HalTiltSensor::wasTiltedBack() {
  const bool val = _tiltBackEvent;
  _tiltBackEvent = false;
  return val;
}

bool HalTiltSensor::hadActivity() {
  const bool val = _hadActivity;
  _hadActivity = false;
  return val;
}

void HalTiltSensor::clearPendingEvents() {
  _tiltForwardEvent = false;
  _tiltBackEvent = false;
  _hadActivity = false;
  // Intentionally preserve _inTilt so a held tilt doesn't retrigger on next poll
}
