#pragma once

#include <math.h>

#include "app_state.h"
#include "aqi_service.h"
#include "settings.h"

constexpr uint8_t OPTIONAL_CITY_INDEX = 2;  // Tarnowitz is the last city in the configuration.
static_assert(OPTIONAL_CITY_INDEX + 1 == CITY_COUNT, "Optional city must be last");

template <typename T>
struct CityFetchCache {
  T data = {};
  DataFetchState state = FETCH_NONE;
  bool hasData = false;
  uint32_t lastSuccessMs = 0;
  uint32_t nextAttemptMs = 0;
};

struct CityForecastData {
  OpenWeatherMapForecastData records[NUMBER_OF_FORECASTS] = {};
  uint8_t count = 0;
};

struct TemperatureHistory {
  float values[TEMP_HISTORY_SIZE] = {};
  uint32_t timestamps[TEMP_HISTORY_SIZE] = {};
  uint32_t lastSampleMs = 0;
  uint32_t lastCaptureStamp = 0;
  uint8_t head = 0;
  uint8_t count = 0;

  uint8_t indexForOffset(uint8_t offset) const {
    return (head + TEMP_HISTORY_SIZE - count + offset) % TEMP_HISTORY_SIZE;
  }
};

struct CityHistoryStats {
  bool hasData = false;
  float minTemp = NAN;
  float maxTemp = NAN;
  uint32_t minTs = 0;
  uint32_t maxTs = 0;
};

struct CityRuntime {
  CityFetchCache<OpenWeatherMapCurrentData> weather;
  CityFetchCache<CityForecastData> forecast;
  CityFetchCache<AqiServiceData> aqi;
  String radiationDisplay = "n/a";
  String radiationDateEnd;
  CurrentWeatherViewState weatherView = {};
  ForecastViewState forecastView = {};
  AqiViewState aqiView = {};
  TemperatureHistory history;
  CityHistoryStats historyStats;
};

uint8_t activeCityCount();
CityRuntime *cityRuntime(uint8_t city);
bool setOptionalCityEnabled(bool enabled);
bool loadOptionalCitySetting();
bool saveOptionalCitySetting(bool enabled);
void updateHistoryStats(CityRuntime &runtime);
