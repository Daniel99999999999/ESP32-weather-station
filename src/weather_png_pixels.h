#pragma once

#include <PNGdec.h>

namespace WeatherMaps {
inline unsigned paletteIndex(const PNGDRAW &row, unsigned x) {
  const unsigned bit = x * row.iBpp;
  return (row.pPixels[bit >> 3] >> (8 - row.iBpp - (bit & 7))) & ((1U << row.iBpp) - 1);
}

inline void rgba(const PNGDRAW &row, int x, uint8_t (&pixel)[4]) {
  const uint8_t *p;
  switch (row.iPixelType) {
    case PNG_PIXEL_INDEXED: {
      const unsigned index = paletteIndex(row, x);
      p = row.pPalette + 3 * index;
      pixel[3] = row.iHasAlpha ? row.pPalette[768 + index] : 255;
      break;
    }
    case PNG_PIXEL_TRUECOLOR_ALPHA: p = row.pPixels + 4 * x; pixel[3] = p[3]; break;
    case PNG_PIXEL_TRUECOLOR: p = row.pPixels + 3 * x; pixel[3] = 255; break;
    case PNG_PIXEL_GRAY_ALPHA:
    case PNG_PIXEL_GRAYSCALE: {
      const bool alpha = row.iPixelType == PNG_PIXEL_GRAY_ALPHA;
      p = row.pPixels + (alpha ? 2 * x : x);
      pixel[0] = pixel[1] = pixel[2] = p[0];
      pixel[3] = alpha ? p[1] : 255;
      return;
    }
    default: pixel[3] = 0; return;
  }
  pixel[0] = p[0]; pixel[1] = p[1]; pixel[2] = p[2];
}

inline bool supported(const PNGDRAW &row) {
  if (row.iPixelType != PNG_PIXEL_INDEXED) return row.iBpp == 8;
  return row.pPalette && (row.iBpp == 1 || row.iBpp == 2 || row.iBpp == 4 || row.iBpp == 8);
}
}
