#pragma once

#include <stdint.h>

namespace WeatherMaps {
enum Option : uint8_t { Source, RainHistory, LibreHistory, LibreForecast, Storms, StormGridSize, Interval, OptionCount };

struct OptionValues {
  uint16_t values[6];
  uint8_t count, defaultIndex;
};

#if defined(WEATHER_MAPS_DEFAULT_LIBRE)
constexpr uint8_t DEFAULT_SOURCE_INDEX = 1;
#else
constexpr uint8_t DEFAULT_SOURCE_INDEX = 0;
#endif

constexpr OptionValues OPTIONS[] = {
    {{0, 1}, 2, DEFAULT_SOURCE_INDEX},      // RadarSource
    {{3, 6, 9, 12, 13}, 5, 4},
    {{3, 6, 9, 12, 13}, 5, 4},
    {{0, 2, 3, 4, 6, 8}, 6, 5},
    {{0, 1}, 2, 1},
    {{4, 6, 8}, 3, 0},
    {{1000, 750, 500}, 3, 1},
};
static_assert(sizeof(OPTIONS) / sizeof(*OPTIONS) == OptionCount, "Missing map option");

struct Settings {
  uint8_t picks[OptionCount] = {OPTIONS[Source].defaultIndex, OPTIONS[RainHistory].defaultIndex,
                               OPTIONS[LibreHistory].defaultIndex, OPTIONS[LibreForecast].defaultIndex,
                               OPTIONS[Storms].defaultIndex, OPTIONS[StormGridSize].defaultIndex,
                               OPTIONS[Interval].defaultIndex};
  constexpr uint16_t get(Option opt) const { return OPTIONS[opt].values[picks[opt]]; }
  constexpr uint16_t defaults(Option opt) const { return OPTIONS[opt].values[OPTIONS[opt].defaultIndex]; }
  void cycle(Option opt) { if (++picks[opt] == OPTIONS[opt].count) picks[opt] = 0; }
};

// Sorted catalogs: use at most the N newest observations; do not prune the SD cache.
constexpr uint8_t firstObservation(uint8_t count, uint8_t limit) {
  return count > limit ? count - limit : 0;
}
}
