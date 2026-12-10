#include "forecast_service.h"

#include <HTTPClient.h>
#include <WiFi.h>
#include <utility>
#include <JsonListener.h>
#include <JsonStreamingParser.h>

#include "app_config.h"
#include "current_weather_service.h"
#include "settings.h"
#include "city_runtime.h"
#include "hardware_diagnostics.h"

static uint8_t s_selectedCityIndex = 0;
static uint8_t s_roundRobinCityIndex = 0;
static OpenWeatherMapForecastData s_pendingForecasts[NUMBER_OF_FORECASTS] = {};  // Scratch buffer kept off loopTask's stack.

// Harmonogram odświeżania forecastu.
static const uint32_t FORECAST_REFRESH_MS = REFRESH_WEATHER_MIN * 60UL * 1000UL;
static const uint32_t FORECAST_RETRY_MS = 60UL * 1000UL;
static const uint32_t FORECAST_STALE_MS = FORECAST_REFRESH_MS * 2UL;
static const uint32_t FORECAST_HTTP_TIMEOUT_MS = 6000UL;

class ForecastPayloadParser : public JsonListener {
 public:
  ForecastPayloadParser(OpenWeatherMapForecastData *target, uint8_t maxItems)
      : data(target), maxForecasts(maxItems) {}

  uint8_t getCount() const { return currentForecast; }

  void startDocument() override {
    currentKey = "";
    currentParent = "";
    currentForecast = 0;
    isCurrentForecastAllowed = true;
  }

  void endDocument() override {}
  void whitespace(char) override {}
  void startArray() override {}
  void endArray() override {}

  void key(String key) override {
    currentKey = key;
  }

  void startObject() override {
    currentParent = currentKey;
  }

  void endObject() override {
    currentParent = "";
  }

  void value(String value) override {
    if (currentForecast >= maxForecasts) {
      return;
    }

    if (currentKey == "dt") {
      data[currentForecast].observationTime = value.toInt();

      if (allowedHoursCount > 0) {
        // Firmware używa tylko wybranych godzin UTC, żeby uprościć późniejszy widok
        // forecastu do stałej siatki dziennych punktów.
        isCurrentForecastAllowed = false;
        time_t forecastTime = data[currentForecast].observationTime;
        const struct tm *timeInfo = gmtime(&forecastTime);
        if (timeInfo != nullptr) {
          for (uint8_t i = 0; i < allowedHoursCount; i++) {
            if ((uint8_t)timeInfo->tm_hour == allowedHours[i]) {
              isCurrentForecastAllowed = true;
              break;
            }
          }
        }
      }
      return;
    }

    if (!isCurrentForecastAllowed) {
      if (currentKey == "dt_txt") {
        isCurrentForecastAllowed = true;
      }
      return;
    }

    if (currentKey == "temp") {
      data[currentForecast].temp = value.toFloat();
      data[currentForecast].rain = 0.0f;
    } else if (currentKey == "feels_like") {
      data[currentForecast].feelsLike = value.toFloat();
    } else if (currentKey == "temp_min") {
      data[currentForecast].tempMin = value.toFloat();
    } else if (currentKey == "temp_max") {
      data[currentForecast].tempMax = value.toFloat();
    } else if (currentKey == "pressure") {
      data[currentForecast].pressure = value.toFloat();
    } else if (currentKey == "humidity") {
      data[currentForecast].humidity = (uint8_t)value.toInt();
    } else if (currentKey == "speed") {
      data[currentForecast].windSpeed = value.toFloat();
    } else if (currentKey == "deg") {
      data[currentForecast].windDeg = value.toFloat();
    } else if (currentKey == "3h") {
      data[currentForecast].rain = value.toFloat();
    } else if (currentKey == "dt_txt") {
      data[currentForecast].observationTimeText = value;
      currentForecast++;
    }

    if (currentParent == "weather") {
      if (currentKey == "id") {
        data[currentForecast].weatherId = (uint16_t)value.toInt();
      } else if (currentKey == "main") {
        data[currentForecast].main = value;
      } else if (currentKey == "description") {
        data[currentForecast].description = value;
      } else if (currentKey == "icon") {
        data[currentForecast].icon = value;
      }
    }
  }

  void setAllowedHours(const uint8_t *hours, uint8_t count) {
    allowedHours = hours;
    allowedHoursCount = count;
  }

 private:
  String currentKey;
  String currentParent;
  OpenWeatherMapForecastData *data = nullptr;
  uint8_t maxForecasts = 0;
  uint8_t currentForecast = 0;
  const uint8_t *allowedHours = nullptr;
  uint8_t allowedHoursCount = 0;
  bool isCurrentForecastAllowed = true;
};

// Pobiera pełny payload forecastu i filtruje go do rekordów używanych przez UI.
static bool fetchForecast(OpenWeatherMapForecastData *outData, uint8_t &outCount, uint8_t cityIndex) {
  const NetworkMemoryProbe memory("forecast");
  if (cityRuntime(cityIndex) == nullptr) {
    return false;
  }

  const String url =
    String("http://api.openweathermap.org/data/2.5/forecast?") +
    CITY_OWM_LOCATIONS[cityIndex] +
    "&appid=" + OPEN_WEATHER_MAP_API_KEY +
    "&units=" + (IS_METRIC ? "metric" : "imperial") +
    "&lang=" + OPEN_WEATHER_MAP_LANGUAGE;

  WiFiClient client;
  HTTPClient http;
  if (!http.begin(client, url)) {
    log_e("Forecast HTTP begin failed for city index %u", cityIndex);
    return false;
  }

  http.setTimeout(FORECAST_HTTP_TIMEOUT_MS);
#if defined(WEATHER_MAPS_CONFIG)
  Serial.printf("[API] forecast city=%u\n", unsigned(cityIndex));
#endif
  const int code = http.GET();
  if (code != HTTP_CODE_OK) {
    log_e("Forecast HTTP error for city index %u: %d", cityIndex, code);
    http.end();
    return false;
  }

  const String payload = http.getString();
  http.end();

  JsonStreamingParser parser;
  ForecastPayloadParser listener(outData, NUMBER_OF_FORECASTS);
  listener.setAllowedHours(forecastHoursUtc, sizeof(forecastHoursUtc) / sizeof(forecastHoursUtc[0]));
  parser.setListener(&listener);

  for (uint32_t i = 0; i < payload.length(); i++) {
    parser.parse(payload[i]);
  }

  outCount = listener.getCount();
  if (outCount == 0) {
    log_e("Forecast parse error for city index %u: no records (%u bytes)", cityIndex, payload.length());
    return false;
  }
  return true;
}

void forecastServiceInit(void) {
  s_selectedCityIndex = 0;
  s_roundRobinCityIndex = 0;
}

// Getter bez sufiksu ForCity() ma odwoływać się do tego miasta.
void forecastServiceSetCity(uint8_t cityIndex) {
  if (cityRuntime(cityIndex) == nullptr) {
    return;
  }
  s_selectedCityIndex = cityIndex;
}

// Round-robin po włączonych miastach.
void forecastServiceUpdate(uint32_t nowMs) {
  const uint8_t cityCount = activeCityCount();
  for (uint8_t city = 0; city < cityCount; city++) {
    auto &cache = cityRuntime(city)->forecast;
    if (cache.hasData &&
        (nowMs - cache.lastSuccessMs) > FORECAST_STALE_MS &&
        cache.state == FETCH_OK) {
      cache.state = FETCH_STALE;
    }
  }

  if (WiFi.status() != WL_CONNECTED) {
    return;
  }

  int8_t cityToUpdate = -1;
  for (uint8_t step = 0; step < cityCount; step++) {
    const uint8_t city = (uint8_t)((s_roundRobinCityIndex + step) % cityCount);
    const auto &cache = cityRuntime(city)->forecast;
    if (nowMs < cache.nextAttemptMs) {
      continue;
    }
    const bool refreshDue =
      !cache.hasData || (nowMs - cache.lastSuccessMs) >= FORECAST_REFRESH_MS;
    if (!refreshDue && cache.state != FETCH_ERROR) {
      continue;
    }
    cityToUpdate = (int8_t)city;
    break;
  }
  if (cityToUpdate < 0) {
    return;
  }

  const uint8_t city = (uint8_t)cityToUpdate;
  s_roundRobinCityIndex = (uint8_t)((city + 1U) % cityCount);
  auto &cache = cityRuntime(city)->forecast;
  cache.state = FETCH_RUNNING;

  uint8_t nextCount = 0;
  const bool fetched = fetchForecast(s_pendingForecasts, nextCount, city);
  const uint32_t finishedMs = millis();
  for (uint8_t i = 0; i < NUMBER_OF_FORECASTS; i++) {
    if (fetched) {
      cache.data.records[i] = std::move(s_pendingForecasts[i]);
    }
    s_pendingForecasts[i] = {};
  }
  if (fetched) {
    cache.data.count = nextCount;
    cache.hasData = true;
    cache.lastSuccessMs = finishedMs;
    cache.state = FETCH_OK;
    cache.nextAttemptMs = finishedMs + FORECAST_REFRESH_MS;
    FW_LOG_I("Forecast updated for %s count=%u",
             currentWeatherServiceGetCityNameForCity(city),
             cache.data.count);
    return;
  }

  cache.state = cache.hasData ? FETCH_STALE : FETCH_ERROR;
  cache.nextAttemptMs = finishedMs + FORECAST_RETRY_MS;
}

DataFetchState forecastServiceGetState(void) {
  return forecastServiceGetStateForCity(s_selectedCityIndex);
}

DataFetchState forecastServiceGetStateForCity(uint8_t cityIndex) {
  if (cityRuntime(cityIndex) == nullptr) {
    return FETCH_NONE;
  }
  return cityRuntime(cityIndex)->forecast.state;
}

const char* forecastServiceGetStateLabel(void) {
  switch (forecastServiceGetState()) {
    case FETCH_RUNNING: return "running";
    case FETCH_OK: return "ok";
    case FETCH_STALE: return "stale";
    case FETCH_ERROR: return "error";
    case FETCH_BACKUP: return "backup";
    default: return "none";
  }
}

const OpenWeatherMapForecastData* forecastServiceGetData(void) {
  return forecastServiceGetDataForCity(s_selectedCityIndex);
}

const OpenWeatherMapForecastData* forecastServiceGetDataForCity(uint8_t cityIndex) {
  if (cityRuntime(cityIndex) == nullptr || !cityRuntime(cityIndex)->forecast.hasData) {
    return nullptr;
  }
  return cityRuntime(cityIndex)->forecast.data.records;
}

uint8_t forecastServiceGetCount(void) {
  return forecastServiceGetCountForCity(s_selectedCityIndex);
}

uint8_t forecastServiceGetCountForCity(uint8_t cityIndex) {
  if (cityRuntime(cityIndex) == nullptr) {
    return 0;
  }
  return cityRuntime(cityIndex)->forecast.data.count;
}

uint8_t forecastServiceGetCityIndex(void) {
  return s_selectedCityIndex;
}

const char* forecastServiceGetCityName(void) {
  return currentWeatherServiceGetCityNameForCity(s_selectedCityIndex);
}

bool forecastServiceHasData(void) {
  return forecastServiceHasDataForCity(s_selectedCityIndex);
}

bool forecastServiceHasDataForCity(uint8_t cityIndex) {
  return cityRuntime(cityIndex) != nullptr && cityRuntime(cityIndex)->forecast.hasData;
}

uint32_t forecastServiceGetAgeSeconds(uint32_t nowMs) {
  return forecastServiceGetAgeSecondsForCity(s_selectedCityIndex, nowMs);
}

uint32_t forecastServiceGetAgeSecondsForCity(uint8_t cityIndex, uint32_t nowMs) {
  if (cityRuntime(cityIndex) == nullptr || !cityRuntime(cityIndex)->forecast.hasData || cityRuntime(cityIndex)->forecast.lastSuccessMs == 0) {
    return 0;
  }
  return (nowMs - cityRuntime(cityIndex)->forecast.lastSuccessMs) / 1000UL;
}
