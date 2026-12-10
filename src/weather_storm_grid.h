#pragma once

#include <math.h>
#include <stdint.h>

namespace WeatherMaps {
constexpr unsigned STORM_HOURS = 4, STORM_MAX_SIDE = 8;
constexpr uint32_t STORM_FRESH_SECONDS = 900;

struct StormGrid {
  uint32_t firstHour = 0, fetched = 0, freshUntil = 0;
  uint8_t side = 0;
  uint8_t levels[STORM_HOURS][STORM_MAX_SIDE * STORM_MAX_SIDE]{};
};

inline bool stormSideValid(unsigned side) { return side == 4 || side == 6 || side == 8; }

inline uint8_t stormLevel(float cape, float cin, float code, float rain) {
  if (!isfinite(cape) || !isfinite(cin) || !isfinite(code) || !isfinite(rain) ||
      cape < 0 || rain < 0 || code < 0 || code > 99 || code != unsigned(code)) return 0;
  const bool thunder = code == 95 || code == 96 || code == 99;
  const float inhibition = fabsf(cin);
  // Experimental agreement of model signals, not probability, severity, or a warning level.
  if (thunder) return cape >= 1000 && inhibition < 50 && rain >= 0.2f ? 5 : 4;
  if (cape < 100 || inhibition >= 100) return 1;
  if (rain < 0.2f || cape < 500) return 2;
  return cape >= 1000 && inhibition < 50 ? 4 : 3;
}

inline void stormPoint(int px, int py, int zoom, int &lat, int &lon) {
  // Inverse Web Mercator at z=7, sampled every 64 px over the supported viewport.
  constexpr int LAT[] = {
      605870,602398,598889,595343,591759,588137,584477,580779,
      577041,573265,569450,565595,561700,557766,553791,549776,
      545721,541624,537487,533309,529089,524828,520525,516180,
      511793,507365,502893,498380,493824,489225,484584,479899,
      475172,470402,465589,460732,455833,450890,445905,440876,
      435804,430689,425531,420330,415086,409799,404469,399097
  };
  const int shift = 7 - zoom;
  const int y = (py << shift) - 9408;
  const unsigned at = unsigned(y) >> 6;
  lat = at + 1 < sizeof(LAT) / sizeof(*LAT) ? LAT[at] + (LAT[at + 1] - LAT[at]) * (y & 63) / 64 : 0;
  lon = ((px << shift) * 56250 + 256) / 512 - 1800000;
}
}
