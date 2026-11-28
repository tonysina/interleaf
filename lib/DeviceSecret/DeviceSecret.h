#pragma once

#include <cstdint>

// Random 32-byte per-device secret, created on first use and kept in NVS: it
// survives SD swaps and reformats (only a full flash erase replaces it) and
// never leaves the device. Used to derive the book-key wrapping key.
bool deviceSecret(uint8_t (&out)[32]);

#include <cstddef>
bool secureRandomBytes(uint8_t* out, size_t length);
