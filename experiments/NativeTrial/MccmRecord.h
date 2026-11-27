#pragma once
#include <cstdint>
#include <cstring>

// The MCCM vertical channel sends 512-byte, big-endian miniSEED 2 records at 100 Hz.
namespace mccm {
inline uint16_t u16(const uint8_t *p) { return (uint16_t(p[0]) << 8) | p[1]; }
inline uint32_t u32(const uint8_t *p) { return (uint32_t(u16(p)) << 16) | u16(p + 2); }

struct Record {
  uint16_t count;
  int64_t startMs;
  int32_t samples[1600];
};

inline bool decode(const uint8_t *p, Record &out) {
  if (memcmp(p + 8, "MCCM 00HHZBK", 12) || u16(p + 32) != 100 || u16(p + 34) != 1) return false;
  const size_t start = u16(p + 44);
  if (start < 64 || start >= 512 || start % 64) return false;
  size_t block = u16(p + 46);
  while (block >= 48 && block + 8 <= start && u16(p + block) != 1000) {
    size_t next = u16(p + block + 2);
    if (next <= block) return false;
    block = next;
  }
  if (block < 48 || block + 8 > start || p[block+5] != 1 || p[block+6] != 9) return false;
  const uint8_t encoding = p[block+4];
  if (encoding != 10 && encoding != 11) return false;
  const uint16_t total = u16(p + 30);
  if (!total || total > sizeof(out.samples) / sizeof(*out.samples)) return false;
  const int year = u16(p + 20);
  if (year < 2000 || year > 2099 || u16(p + 22) < 1 || u16(p + 22) > 366) return false;
  int days = (year - 1970) * 365 + (year - 1969) / 4 + u16(p + 22) - 1;
  out.startMs = (((int64_t(days) * 24 + p[24]) * 60 + p[25]) * 60 + p[26]) * 1000 + u16(p + 28) / 10;
  uint32_t current = u32(p + start + 4);
  const uint32_t last = u32(p + start + 8);
  unsigned used = 0;
  for (size_t frame = start; frame < 512 && used < total; frame += 64) {
    const uint32_t flags = u32(p + frame);
    for (int w = frame == start ? 3 : 1; w < 16 && used < total; w++) {
      const unsigned code = (flags >> (30 - 2 * w)) & 3;
      if (!code) continue;
      const uint32_t word = u32(p + frame + 4 * w);
      unsigned count = 4, bits = 8;
      if (code > 1 && encoding == 10) {
        count = code == 2 ? 2 : 1;
        bits = 32 / count;
      } else if (code > 1) {
        const unsigned mode = word >> 30;
        if ((code == 2 && !mode) || (code == 3 && mode == 3)) return false;
        count = code == 2 ? mode : 5 + mode;
        bits = (count == 7) ? 4 : 30 / count;
      }
      const uint32_t sign = uint32_t(1) << (bits - 1);
      const uint32_t mask = (sign - 1) | sign;
      for (unsigned j = 0; j < count && used < total; j++) {
        const uint32_t field = (word >> ((count - 1 - j) * bits)) & mask;
        if (used) current += (field ^ sign) - sign;
        out.samples[used++] = int32_t(current);
      }
    }
  }
  out.count = used;
  return used == total && current == last;
}
}
