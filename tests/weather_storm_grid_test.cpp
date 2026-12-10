#include "weather_storm_grid.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>

int main() {
  using namespace WeatherMaps;
  assert(stormLevel(NAN, 0, 3, 0) == 0);
  assert(stormLevel(0, NAN, 3, 0) == 0);
  assert(stormLevel(0, 0, 61, NAN) == 0);
  assert(stormLevel(0, 0, 61, 0.9f) == 1);  // Stratiform rain is not a thunderstorm.
  assert(stormLevel(200, 30, 3, 0) == 2);
  assert(stormLevel(750, 75, 80, 0.5f) == 3);
  assert(stormLevel(1500, 35, 81, 1.0f) == 4);
  assert(stormLevel(1500, -35, 95, 1.0f) == 5);
  assert(stormLevel(1900, -120, 81, 1.0f) == 1);
  assert(stormLevel(0, 0, 99, 0) == 4);
  assert(!stormSideValid(5) && stormSideValid(4) && stormSideValid(6) && stormSideValid(8));
  int lat, lon;
  stormPoint(9131, 5495, 6, lat, lon);
  assert(abs(lat - 508700) < 300 && abs(lon - 206300) < 300);
  stormPoint(8829, 5386, 6, lat, lon);
  assert(abs(lat - 523456) < 400 && abs(lon - 140057) < 400);
  static_assert(sizeof(StormGrid) <= 272, "Storm snapshot memory budget");
  std::puts("Storm grid projection, null handling and classes: PASS");
}
