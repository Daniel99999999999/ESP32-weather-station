#pragma once

#if defined(WEATHER_MAPS_ANIM_BENCH)
#include "weather_maps_fetch.h"
#include <TFT_eSPI.h>

namespace WeatherMaps {
namespace AnimBench {
enum Mode : uint8_t { Off, Png, Prepare, Rgb };
Mode mode();
bool start(const View &view, uint32_t geometryTag);
void stop();
uint32_t frame();
int openPng(uint32_t frame, uint32_t &length);
bool startWrite();
bool writeRow(int x, int y, const uint16_t *pixels, unsigned width);
bool endPngFrame(bool complete, uint32_t wallUs, uint32_t tftUs);
// 0 continues, 1 completed a frame (caller draws labels), -1 aborts.
int rgbStep(TFT_eSPI &lcd, int top);
void endRgbFrame();
void countPngRead(uint32_t elapsedUs);
}
}
#endif
