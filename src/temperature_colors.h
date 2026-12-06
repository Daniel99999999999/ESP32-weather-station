#pragma once

#include <stdint.h>

struct TemperatureColors {
  uint16_t minimum;
  uint16_t maximum;
};

// RGB565 equivalents of light blue #90D5FF and light red #FF9292.
constexpr TemperatureColors DEFAULT_TEMPERATURE_COLORS = {0x96BF, 0xFC92};
constexpr uint8_t TEMPERATURE_PALETTE_SIZE = 9;
extern const uint16_t TEMPERATURE_PALETTE[TEMPERATURE_PALETTE_SIZE];

TemperatureColors loadTemperatureColors();
bool saveTemperatureColors(const TemperatureColors &colors);
