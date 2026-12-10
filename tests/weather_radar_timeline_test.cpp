#include "weather_radar_timeline.h"
#include <cassert>
#include <cstdio>

int main() {
  using namespace WeatherMaps;
  RadarTimes times;
  assert(times.insert(20) == 0);
  assert(times.insert(5) == 0);
  assert(times.insert(12) == 1);
  assert(times.insert(12) == -1);
  for (unsigned i = 30; i < 50; ++i) times.insert(i);
  assert(times.count == 13 && times.items[0] == 37 && times.items[12] == 49);
  assert(times.insert(6) == -1 && times.insert(55) == 12 && times.items[0] == 38);
  RadarTimes other;
  for (unsigned i = 1; i < 14; ++i) other.insert(i * 2);
  assert(other.insert(9) == 3 && other.items[0] == 4 && other.items[3] == 9 && other.items[4] == 10);
  assert(radarPathValid("/v2/radar/opaque-ID.2"));
  assert(radarPathValid("/new-prefix/file~name"));
  assert(!radarPathValid("//example.com/x") && !radarPathValid("/a/../b") && !radarPathValid("/a/"));
  assert(!radarPathValid("/a?token=1") && !radarPathValid("https://example.com/a"));
  assert(!radarTimeValid(2800, 10000) && radarTimeValid(2801, 10000));
  assert(radarTimeValid(10300, 10000) && !radarTimeValid(10301, 10000));
#if defined(WEATHER_MAPS_NOWCAST)
  static_assert(RADAR_TIMELINE_MAX == RADAR_HISTORY_MAX + RADAR_FORECAST_MAX, "bounded timeline");
  assert(forecastTimeValid(10600, 10000, 10010));
  assert(!forecastTimeValid(10600, 10000, 10600)); // Do not display a prior forecast as an observation.
  assert(!forecastTimeValid(10000, 10000, 9900));
  assert(!forecastTimeValid(17201, 10000, 10010));
  RadarTimes mixed;
  for (uint32_t t = 20; t > 7; --t) mixed.insert(t, t + 7200);
  assert(mixed.expiry[0] == 7208 && mixed.expiry[12] == 7220);
  mixed.insert(21, 7221);
  assert(mixed.expiry[0] == 7209 && mixed.expiry[12] == 7221);
  mixed.append(21, 7210);
  assert(mixed.count == RADAR_HISTORY_MAX);
  for (uint32_t t = 22; t < 34; ++t) mixed.append(t, t - 1);
  assert(mixed.count == RADAR_TIMELINE_MAX && mixed.items[13] == 22 && mixed.expiry[13] == 21);
  assert(mixed.insert(30) == -1);
#endif
  std::puts("Radar timeline, range and route: PASS");
}
