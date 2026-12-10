#pragma once

#include <stdint.h>

namespace WeatherMaps {
enum class RadarSource : uint8_t { RainViewer, LibreWxr };
constexpr uint8_t RADAR_UNIVERSAL_BLUE = 2;
constexpr uint8_t RADAR_MAX_STORM = 12;

struct RadarProvider {
  const char *api, *tiles, *name, *credit;
  uint8_t palette, maxZoom;
  uint16_t maxAge;
};

inline const RadarProvider &radarProvider(RadarSource source) {
  static constexpr RadarProvider rain{"api.rainviewer.com", "tilecache.rainviewer.com",
                                      "RainViewer", "rainviewer.com / Natural Earth", RADAR_UNIVERSAL_BLUE, 7, 7200};
#if defined(WEATHER_MAPS_LIBRE)
#if defined(WEATHER_MAPS_CONFIG)
  constexpr uint8_t librePalette = RADAR_MAX_STORM;
#else
  constexpr uint8_t librePalette = RADAR_UNIVERSAL_BLUE;
#endif
  static constexpr RadarProvider libre{"api.librewxr.net", "api.librewxr.net",
                                       "LibreWXR", "LibreWXR / OPERA, NOAA, Radar-DPC / NE", librePalette, 7, 7200};
  if (source == RadarSource::LibreWxr) return libre;
#else
  (void)source;
#endif
  return rain;
}
}
