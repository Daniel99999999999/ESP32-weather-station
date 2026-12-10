#include "weather_map_label_pixels.h"
#include <algorithm>
#include <array>
#include <cassert>

namespace WeatherMaps {
#define PROGMEM
#include "weather_map_font_data.h"
#undef PROGMEM
}

int main() {
  using namespace WeatherMaps;
  constexpr int width = 32, split = 16;
  constexpr uint16_t land = 0x2108, ink = 0xffff, dry = land, rain = 0x051f;
  const uint16_t colors[4] = {land, labelColor(ink, land, 1), labelColor(ink, land, 2), ink};
  for (const auto &glyph : MAP_GLYPHS) {
    for (unsigned row = 0; row <= glyph.h; ++row) {
      std::array<uint16_t, width> dryRow, rainRow;
      std::fill(dryRow.begin(), dryRow.end(), dry);
      std::fill(rainRow.begin(), rainRow.end(), rain);
      const int left = split - glyph.w / 2;
      paintGlyphRow(dryRow.data(), width, left, row, glyph, MAP_GLYPH_ALPHA, colors);
      paintGlyphRow(rainRow.data(), split, left, row, glyph, MAP_GLYPH_ALPHA, colors);
      paintGlyphRow(rainRow.data() + split, width - split, left - split, row, glyph, MAP_GLYPH_ALPHA, colors);
      for (int x = 0; x < width; ++x) {
        const unsigned alpha = row < glyph.h && left <= x && x < left + glyph.w ?
            glyphAlpha(MAP_GLYPH_ALPHA + glyph.offset, row * glyph.w + x - left) : 0;
        assert(dryRow[x] == (alpha ? colors[alpha] : dry));
        assert(rainRow[x] == (alpha ? colors[alpha] : rain));
      }
    }
  }
}
