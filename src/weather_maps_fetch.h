#pragma once

#if defined(WEATHER_MAPS_STAGE1)
#include "weather_tile_cache.h"
#include <atomic>
#if defined(WEATHER_MAPS_STORMS)
#include "weather_storm_grid.h"
#endif
#if defined(WEATHER_MAPS_ANIMATION)
#include "weather_radar_timeline.h"
#endif

namespace WeatherMaps {
constexpr int MAP_WIDTH = 320, MAP_HEIGHT = 288;
struct View {
  int32_t x, y;  // Upper-left pixel, XYZ at z.
  uint8_t z;
  Layer layer;
  uint8_t city;
  RadarSource source;
};

struct Fetch {
  View view{};
  bool sd = false, force = false;
#if defined(WEATHER_MAPS_ANIMATION)
  bool history = false;
  uint8_t historyLimit = 13;
  RadarTimes timeline;
  uint32_t retryDelay = 0;
  std::atomic<uint8_t> historyTotal{0};
#if defined(WEATHER_MAPS_NOWCAST)
  uint8_t forecastLimit = 8;
  uint32_t forecastBase = 0, forecastEdition = 0, frameEdition = 0;
#endif
#endif
#if defined(WEATHER_MAPS_BENCH)
  bool cacheOnly = false;
#endif
  uint32_t frame = 0, readyMs = 0, elapsedMs = 0;
#if defined(WEATHER_MAPS_ANIMATION)
  uint32_t ramUntil = 0;
#endif
  uint16_t httpStatus = 0;
  uint8_t readyTiles = 0, total = 0;
  uint8_t *ram = nullptr;
  size_t ramSize = 0;
  TileKey ramKey{};
  std::atomic<uint8_t> progress{0};
  std::atomic<bool> cancel{false};
#if defined(WEATHER_MAPS_STORMS)
  StormGrid storm;
  uint8_t stormSide = 4;
  bool stormOffline = false;
#endif
};

TileKey viewKey(const View &view, uint32_t frame
#if defined(WEATHER_MAPS_NOWCAST)
                , uint32_t edition = 0
#endif
);
void fetchViewport(Fetch &job);
#if defined(WEATHER_MAPS_STORMS)
void fetchStorms(Fetch &job);
#endif
#if defined(WEATHER_MAPS_ANIMATION)
void fetchHistory(Fetch &job);
#endif
void benchKeepAlive(const std::atomic<bool> &cancel);
}
#endif
