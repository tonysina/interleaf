#pragma once

#include <Arduino.h>

#define FREEINK_LOG_TRANSPORT_SERIAL 0
#define FREEINK_LOG_TRANSPORT_USB_CDC_WRITE 1
#define FREEINK_LOG_TRANSPORT_ROM_PRINTF 2
// Match the capabilities of the X3 firmware.
#define FREEINK_LOG_TRANSPORT FREEINK_LOG_TRANSPORT_SERIAL
#define FREEINK_SERIAL_HAS_TX_TIMEOUT 1

#define FREEINK_DEVICE_X3 1
#define FREEINK_MCU_C3 1

#define FREEINK_CAP_TOUCH 0
#define FREEINK_CAP_FRONTLIGHT 0
#define FREEINK_CAP_WARMLIGHT 0
#define FREEINK_CAP_USB_MSC 0
#define FREEINK_BATTERY_I2C_GAUGE 1
#define FREEINK_CAP_RTC 1
#define FREEINK_CAP_TEMP_HUMIDITY 0
#define FREEINK_CAP_IMU 1
#define FREEINK_CAP_COLOR 0
#define FREEINK_CAP_AUDIO 0
#define FREEINK_CAP_MIC 0
#define FREEINK_CAP_BUZZER 0
#define FREEINK_CAP_LED 0
#define FREEINK_SD_SDMMC 0

namespace BoardConfig {

enum class Board { XteinkX3 };

struct BoardProfile {
  Board board;
  const char* name;
};

inline constexpr BoardProfile ACTIVE{Board::XteinkX3, "xteink_x3"};

inline constexpr bool hasTouch() { return false; }
inline constexpr bool hasHomeKey() { return false; }
inline constexpr bool hasPwmFrontlight() { return false; }

inline auto& serialTransport() {
  static HWCDC transport;
  return transport;
}

inline void holdPowerRails() {}

}  // namespace BoardConfig
