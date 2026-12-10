#include "../src/weather_map_settings.h"
#include "../src/weather_radar_provider.h"
#include <cassert>

int main() {
  using namespace WeatherMaps;
  constexpr Settings defaults;
  static_assert(defaults.get(Source) == DEFAULT_SOURCE_INDEX && defaults.get(RainHistory) == 13 &&
                defaults.get(LibreHistory) == 13, "");
  static_assert(defaults.get(LibreForecast) == 8 && defaults.get(Storms) == 1, "");
  static_assert(defaults.get(StormGridSize) == 4 && defaults.get(Interval) == 750, "");
  static_assert(firstObservation(13, 3) == 10 && firstObservation(5, 6) == 0 && firstObservation(0, 3) == 0, "");
  static_assert(sizeof(Settings) == 7, "");

  assert(radarProvider(RadarSource::RainViewer).palette == 2);
#if defined(WEATHER_MAPS_LIBRE) && defined(WEATHER_MAPS_CONFIG)
  assert(radarProvider(RadarSource::LibreWxr).palette == 12);
#else
  assert(radarProvider(RadarSource::LibreWxr).palette == 2);
#endif

  Settings candidate;
  for (uint8_t row = 0; row < OptionCount; ++row) {
    const auto option = Option(row);
    for (uint8_t step = 1; step <= OPTIONS[row].count; ++step) {
      candidate.cycle(option);
      assert(candidate.get(option) == OPTIONS[row].values[(OPTIONS[row].defaultIndex + step) % OPTIONS[row].count]);
      for (uint8_t other = 0; other < OptionCount; ++other) {
        if (other != row) assert(candidate.get(Option(other)) == defaults.get(Option(other)));
      }
    }
  }
  candidate.cycle(LibreForecast);
  candidate.cycle(Source);
  assert(candidate.get(LibreForecast) == 0);
  assert(candidate.get(Source) != defaults.get(Source));
  candidate = {};
  assert(candidate.get(LibreForecast) == 8 && candidate.get(Source) == defaults.get(Source));
}
