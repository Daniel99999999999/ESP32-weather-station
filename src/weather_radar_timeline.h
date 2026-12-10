#pragma once

#include <stdint.h>
#include <string.h>

namespace WeatherMaps {
constexpr uint8_t RADAR_HISTORY_MAX = 13;
constexpr uint32_t RADAR_HISTORY_SECONDS = 7200;
#if defined(WEATHER_MAPS_NOWCAST)
constexpr uint8_t RADAR_FORECAST_MAX = 8; // Resource bound, not a provider cadence.
constexpr uint8_t RADAR_TIMELINE_MAX = RADAR_HISTORY_MAX + RADAR_FORECAST_MAX;

inline bool forecastTimeValid(uint32_t valid, uint32_t base, uint32_t now) {
  return base && valid > base && valid > now && uint64_t(valid) <= uint64_t(base) + RADAR_HISTORY_SECONDS;
}
#else
constexpr uint8_t RADAR_TIMELINE_MAX = RADAR_HISTORY_MAX;
#endif

inline bool radarTimeValid(uint32_t time, uint32_t now) {
  return time && uint64_t(time) <= uint64_t(now) + 300 && uint64_t(time) + RADAR_HISTORY_SECONDS > now;
}

// Relative, opaque paths from the manifest, restricted to the verified tile host.
inline bool radarPathValid(const char *path) {
  const size_t size = strlen(path);
  if (size < 2 || size > 255 || path[0] != '/') return false;
  const char *segment = path + 1;
  for (const char *p = segment;; ++p) {
    const char c = *p;
    if (!c || c == '/') {
      const auto len = p - segment;
      if (!len || (len <= 2 && segment[0] == '.' && (len == 1 || segment[1] == '.'))) return false;
      if (!c) return true;
      segment = p + 1;
    } else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 c == '-' || c == '_' || c == '.' || c == '~')) return false;
  }
}

struct RadarTimes {
  uint32_t items[RADAR_TIMELINE_MAX]{};
#if defined(WEATHER_MAPS_NOWCAST)
  uint32_t expiry[RADAR_TIMELINE_MAX]{};
#endif
  uint8_t count = 0;

  // Return the position of a new timestamp, or -1 for duplicates (or an older excess item).
  int insert(uint32_t time
#if defined(WEATHER_MAPS_NOWCAST)
             , uint32_t until = 0
#endif
  ) {
#if defined(WEATHER_MAPS_NOWCAST)
    if (count > RADAR_HISTORY_MAX) return -1;
#endif
    unsigned at = 0;
    while (at < count && items[at] < time) ++at;
    if (at < count && items[at] == time) return -1;
    if (count == RADAR_HISTORY_MAX && !at) return -1;
    if (count == RADAR_HISTORY_MAX) {
      --at;
      memmove(items, items + 1, at * sizeof(*items));
#if defined(WEATHER_MAPS_NOWCAST)
      memmove(expiry, expiry + 1, at * sizeof(*expiry));
#endif
    } else {
      memmove(items + at + 1, items + at, (count - at) * sizeof(*items));
#if defined(WEATHER_MAPS_NOWCAST)
      memmove(expiry + at + 1, expiry + at, (count - at) * sizeof(*expiry));
#endif
      ++count;
    }
    items[at] = time;
#if defined(WEATHER_MAPS_NOWCAST)
    expiry[at] = until;
#endif
    return at;
  }

#if defined(WEATHER_MAPS_NOWCAST)
  void append(uint32_t time, uint32_t until) {
    if (count < RADAR_TIMELINE_MAX && (!count || time > items[count - 1])) {
      expiry[count] = until;
      items[count++] = time;
    }
  }
#endif
};
}
