#pragma once
#include <Arduino_GFX_Library.h>
#include <font/glcdfont.h>
extern uint16_t *pixels;

// Draw two centered lines over the image, within the round display's side margins.
// The trial uses the small ASCII font. Serial preserves the full Unicode labels.
inline void drawCenteredLine(String s, int y, int scale, int maxChars) {
  String ascii;
  for (size_t i = 0; i < s.length(); ++i) {
    uint8_t c = s[i];
    if (c < 0x80) ascii += c >= 32 ? (char)c : ' ';
    else if ((c & 0xc0) != 0x80) ascii += '?';
  }
  if (ascii.length() > (unsigned)maxChars) {
    ascii.remove(maxChars - 3);
    ascii += "...";
  }
  int left = (240 - (int)ascii.length() * 6 * scale) / 2;
  for (size_t i = 0; i < ascii.length(); ++i) {
    for (int x = 0; x < 5; ++x) {
      uint8_t bits = font[(uint8_t)ascii[i] * 5 + x];
      for (int dy = 0; dy < 7; ++dy) if (bits & (1 << dy)) {
        for (int sy = 0; sy < scale; ++sy)
          for (int sx = 0; sx < scale; ++sx)
            pixels[(y + dy * scale + sy) * 240 + left + (i * 6 + x) * scale + sx] = 0xffff;
      }
    }
  }
}
