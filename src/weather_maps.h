#pragma once

#if defined(WEATHER_MAPS_STAGE1)
#include "touch_gesture.h"
#if defined(WEATHER_MAPS_CONFIG)
#include "weather_map_settings.h"
#endif
#include <TFT_eSPI.h>

namespace WeatherMaps {
void setup(TFT_eSPI &display);
void open(uint8_t city, bool uart);
void close();
void paint();
void tick(bool otaBusy);
bool blocksNetwork();
bool uartMode();
uint8_t city();
// Return true when Back was requested by touch or UART.
bool touch(const GestureEvent &gesture);
bool command(char key, uint8_t activeCities);
#if defined(WEATHER_MAPS_CONFIG)
void describeOption(Option option, char *line, size_t size);
void cycleOption(Option option);
void resetOptions();
#endif
}
#endif
