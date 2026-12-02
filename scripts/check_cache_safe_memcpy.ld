/* Espressif's ROM libc linker scripts define these entry points.
 * The flash driver calls memcpy while code in flash is inaccessible. */
ASSERT(DEFINED(memcpy), "Missing cache-safe memcpy")
ASSERT(DEFINED(IDF_TARGET_ESP32C3) && memcpy == 0x40000358,
       "memcpy must use the ESP32-C3 ROM copy before InterLeaf can boot")
