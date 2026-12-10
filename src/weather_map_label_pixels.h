#pragma once

#include <stdint.h>

namespace WeatherMaps {
struct MapGlyph { uint16_t code, offset; uint8_t w, h, advance; int8_t dx, dy; };

inline unsigned glyphAlpha(const uint8_t *pixels, unsigned bit) {
  return (pixels[bit >> 2] >> (6 - ((bit & 3) << 1))) & 3;
}

inline uint16_t labelColor(uint16_t fg, uint16_t bg, unsigned alpha) {
  const auto mix = [alpha](unsigned f, unsigned b) { return (alpha * f + (3 - alpha) * b + 1) / 3; };
  return uint16_t((mix(fg >> 11, bg >> 11) << 11) | (mix((fg >> 5) & 63, (bg >> 5) & 63) << 5) | mix(fg & 31, bg & 31));
}

// Keep even the antialiased edge identical across weather frames.
inline void paintGlyphRow(uint16_t *line, int width, int left, unsigned row, const MapGlyph &glyph,
                          const uint8_t *bitmap, const uint16_t (&colors)[4]) {
  if (row >= glyph.h || left >= width || left + glyph.w <= 0) return;
  for (int col = left < 0 ? -left : 0; col < glyph.w && left + col < width; ++col) {
    const unsigned alpha = glyphAlpha(bitmap + glyph.offset, row * glyph.w + col);
    if (alpha) line[left + col] = colors[alpha];
  }
}
}
