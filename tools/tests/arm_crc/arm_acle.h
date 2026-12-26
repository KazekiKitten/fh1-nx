// The ARM CRC32 instructions in software, so that a host test can run the code the console runs (huella_test.cpp).
#pragma once

#include <cstdint>

inline uint32_t SoftCrc(uint32_t crc, uint64_t value, int bits, uint32_t polynomial) {
  for (int i = 0; i < bits; ++i) {
    const uint32_t low = (crc ^ uint32_t(value >> i)) & 1u;
    crc = (crc >> 1) ^ (low ? polynomial : 0u);
  }
  return crc;
}

// Macros: the x86 headers have functions of some of these names.
#define __crc32b(crc, v) SoftCrc((crc), uint8_t(v), 8, 0xEDB88320u)
#define __crc32h(crc, v) SoftCrc((crc), uint16_t(v), 16, 0xEDB88320u)
#define __crc32w(crc, v) SoftCrc((crc), uint32_t(v), 32, 0xEDB88320u)
#define __crc32d(crc, v) SoftCrc((crc), uint64_t(v), 64, 0xEDB88320u)
#define __crc32cb(crc, v) SoftCrc((crc), uint8_t(v), 8, 0x82F63B78u)
#define __crc32ch(crc, v) SoftCrc((crc), uint16_t(v), 16, 0x82F63B78u)
#define __crc32cw(crc, v) SoftCrc((crc), uint32_t(v), 32, 0x82F63B78u)
#define __crc32cd(crc, v) SoftCrc((crc), uint64_t(v), 64, 0x82F63B78u)
