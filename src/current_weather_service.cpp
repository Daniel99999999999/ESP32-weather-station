#include "current_weather_service.h"

#include <HTTPClient.h>
#include <WiFi.h>
#include <math.h>

#include "app_config.h"
#include "settings.h"
#include "city_runtime.h"
#include "hardware_diagnostics.h"

static uint8_t s_selectedCityIndex = 0;
static uint8_t s_roundRobinCityIndex = 0;

// Harmonogram odświeżania i retry dla bieżącej pogody.
static const uint32_t CURRENT_WEATHER_REFRESH_MS = REFRESH_WEATHER_MIN * 60UL * 1000UL;
static const uint32_t CURRENT_WEATHER_RETRY_MS = 60UL * 1000UL;
static const uint32_t CURRENT_WEATHER_STALE_MS = CURRENT_WEATHER_REFRESH_MS * 2UL;
static const uint32_t CURRENT_WEATHER_HTTP_TIMEOUT_MS = 5000UL;

static void clearCurrentWeather(OpenWeatherMapCurrentData &data) {
  data = {};
}

static bool parseJsonFloatField(const String &json, const char *token, float &outValue) {
  int pos = json.indexOf(token);
  if (pos < 0) return false;
  pos += strlen(token);

  while (pos < (int)json.length() && (json[pos] == ' ' || json[pos] == '\"')) pos++;

  int end = pos;
  bool seen = false;
  while (end < (int)json.length()) {
    char c = json[end];
    if ((c >= '0' && c <= '9') || c == '-' || c == '.') {
      seen = true;
      end++;
      continue;
    }
    break;
  }

  if (!seen) return false;
  outValue = json.substring(pos, end).toFloat();
  return true;
}

static bool parseJsonUIntField(const String &json, const char *token, uint32_t &outValue) {
  int pos = json.indexOf(token);
  if (pos < 0) return false;
  pos += strlen(token);

  while (pos < (int)json.length() && (json[pos] == ' ' || json[pos] == '\"')) pos++;

  int end = pos;
  bool seen = false;
  while (end < (int)json.length()) {
    char c = json[end];
    if (c >= '0' && c <= '9') {
      seen = true;
      end++;
      continue;
    }
    break;
  }

  if (!seen) return false;
  outValue = (uint32_t)json.substring(pos, end).toInt();
  return true;
}

static bool parseJsonStringField(const String &json, const char *token, String &outValue) {
  int pos = json.indexOf(token);
  if (pos < 0) return false;
  pos += strlen(token);

  int end = json.indexOf('\"', pos);
  if (end < 0) return false;

  outValue = json.substring(pos, end);
  return true;
}

static bool extractJsonObjectField(const String &json, const char *fieldToken, String &outObject) {
  int searchPos = 0;
  const int tokenLength = strlen(fieldToken);

  while (searchPos < (int)json.length()) {
    const int keyPos = json.indexOf(fieldToken, searchPos);
    if (keyPos < 0) return false;

    int pos = keyPos + tokenLength;
    while (pos < (int)json.length() && json[pos] == ' ') pos++;
    if (pos >= (int)json.length() || json[pos] != ':') {
      searchPos = keyPos + tokenLength;
      continue;
    }

    pos++;
    while (pos < (int)json.length() && json[pos] == ' ') pos++;
    if (pos >= (int)json.length() || json[pos] != '{') {
      // OWM wcześniej zwraca np. weather[].main jako tekst. Szukamy main będącego obiektem.
      searchPos = keyPos + tokenLength;
      continue;
    }

    const int start = pos;
    int depth = 0;
    for (; pos < (int)json.length(); pos++) {
      const char c = json[pos];
      if (c == '{') {
        depth++;
      } else if (c == '}') {
        depth--;
        if (depth == 0) {
          outObject = json.substring(start, pos + 1);
          return true;
        }
      }
    }

    return false;
  }

  return false;
}

// Pobiera i parsuje bieżącą pogodę dla wskazanego miasta.
// Zwraca true tylko wtedy, gdy udało się zbudować kompletny snapshot z ważnym timestampem.
static bool fetchCurrentWeather(OpenWeatherMapCurrentData &outData, uint8_t cityIndex) {
  const NetworkMemoryProbe memory("current-weather");
  if (cityRuntime(cityIndex) == nullptr) {
    return false;
  }

  const String url =
    String("http://api.openweathermap.org/data/2.5/weather?") +
    CITY_OWM_LOCATIONS[cityIndex] +
    "&appid=" + OPEN_WEATHER_MAP_API_KEY +
    "&units=" + (IS_METRIC ? "metric" : "imperial") +
    "&lang=" + OPEN_WEATHER_MAP_LANGUAGE;

  WiFiClient client;
  HTTPClient http;
  if (!http.begin(client, url)) {
    log_e("Current weather HTTP begin failed for city index %u", cityIndex);
    return false;
  }

  http.setTimeout(CURRENT_WEATHER_HTTP_TIMEOUT_MS);
#if defined(WEATHER_MAPS_CONFIG)
  Serial.printf("[API] current city=%u\n", unsigned(cityIndex));
#endif
  const int code = http.GET();
  if (code != HTTP_CODE_OK) {
    log_e("Current weather HTTP error for city index %u: %d", cityIndex, code);
    http.end();
    return false;
  }

  String payload = http.getString();
  http.end();

  clearCurrentWeather(outData);
  outData.cityName = CITY_FALLBACK_NAMES[cityIndex];

  uint32_t weatherId = 0;
  uint32_t humidity = 0;
  uint32_t pressure = 0;
  uint32_t visibility = 0;
  uint32_t observationTime = 0;
  uint32_t sunrise = 0;
  uint32_t sunset = 0;
  String description;
  String icon;
  String serverCityName;
  String mainBlock;

  bool ok = true;
  ok &= parseJsonFloatField(payload, "\"lon\":", outData.lon);
  ok &= parseJsonFloatField(payload, "\"lat\":", outData.lat);
  ok &= parseJsonUIntField(payload, "\"id\":", weatherId);
  ok &= parseJsonStringField(payload, "\"description\":\"", description);
  ok &= parseJsonStringField(payload, "\"icon\":\"", icon);
  ok &= extractJsonObjectField(payload, "\"main\"", mainBlock);
  ok &= parseJsonFloatField(mainBlock, "\"temp\":", outData.temp);
  ok &= isfinite(outData.temp);
  ok &= parseJsonFloatField(mainBlock, "\"feels_like\":", outData.feelsLike);
  ok &= parseJsonUIntField(mainBlock, "\"pressure\":", pressure);
  ok &= parseJsonUIntField(mainBlock, "\"humidity\":", humidity);
  parseJsonUIntField(payload, "\"visibility\":", visibility);
  parseJsonFloatField(payload, "\"speed\":", outData.windSpeed);
  parseJsonFloatField(payload, "\"deg\":", outData.windDeg);
  const bool hasObservationTime =
    parseJsonUIntField(payload, "\"dt\":", observationTime) && observationTime > 0;
  ok &= hasObservationTime;
  parseJsonUIntField(payload, "\"sunrise\":", sunrise);
  parseJsonUIntField(payload, "\"sunset\":", sunset);
  parseJsonStringField(payload, "\"name\":\"", serverCityName);

  if (!ok) {
    log_e("Current weather parse error for city index %u (dt=%s)",
          cityIndex,
          hasObservationTime ? "ok" : "missing");
    clearCurrentWeather(outData);
    outData.cityName = CITY_FALLBACK_NAMES[cityIndex];
    return false;
  }

  outData.weatherId = (uint16_t)weatherId;
  outData.description = description;
  outData.icon = icon;
  outData.humidity = (uint8_t)humidity;
  outData.pressure = (uint16_t)pressure;
  outData.visibility = (uint16_t)visibility;
  outData.observationTime = observationTime;
  outData.sunrise = sunrise;
  outData.sunset = sunset;
  if (serverCityName.length() > 0) {
    outData.cityName = serverCityName;
  }
  return true;
}

void currentWeatherServiceInit(void) {
  s_selectedCityIndex = 0;
  s_roundRobinCityIndex = 0;
}

// Getter bez sufiksu ForCity() ma odwoływać się do tego miasta.
void currentWeatherServiceSetCity(uint8_t cityIndex) {
  if (cityRuntime(cityIndex) == nullptr) {
    return;
  }
  s_selectedCityIndex = cityIndex;
}

// Round-robin po włączonych miastach.
void currentWeatherServiceUpdate(uint32_t nowMs) {
  const uint8_t cityCount = activeCityCount();
  for (uint8_t city = 0; city < cityCount; city++) {
    auto &cache = cityRuntime(city)->weather;
    if (cache.hasData &&
        (nowMs - cache.lastSuccessMs) > CURRENT_WEATHER_STALE_MS &&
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
    const auto &cache = cityRuntime(city)->weather;
    if (nowMs < cache.nextAttemptMs) {
      continue;
    }
    const bool refreshDue =
      !cache.hasData || (nowMs - cache.lastSuccessMs) >= CURRENT_WEATHER_REFRESH_MS;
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
  auto &cache = cityRuntime(city)->weather;

  cache.state = FETCH_RUNNING;

  OpenWeatherMapCurrentData nextData = {};
  const bool fetched = fetchCurrentWeather(nextData, city);
  const uint32_t finishedMs = millis();
  if (fetched) {
    cache.data = nextData;
    cache.hasData = true;
    cache.lastSuccessMs = finishedMs;
    cache.state = FETCH_OK;
    cache.nextAttemptMs = finishedMs + CURRENT_WEATHER_REFRESH_MS;
    FW_LOG_I("Current weather updated for %s temp=%.1f weatherId=%u",
          cache.data.cityName.c_str(),
          cache.data.temp,
          cache.data.weatherId);
    return;
  }

  cache.state = cache.hasData ? FETCH_STALE : FETCH_ERROR;
  cache.nextAttemptMs = finishedMs + CURRENT_WEATHER_RETRY_MS;
}

DataFetchState currentWeatherServiceGetState(void) {
  return currentWeatherServiceGetStateForCity(s_selectedCityIndex);
}

DataFetchState currentWeatherServiceGetStateForCity(uint8_t cityIndex) {
  if (cityRuntime(cityIndex) == nullptr) {
    return FETCH_NONE;
  }
  return cityRuntime(cityIndex)->weather.state;
}

const char* currentWeatherServiceGetStateLabel(void) {
  switch (currentWeatherServiceGetState()) {
    case FETCH_RUNNING: return "running";
    case FETCH_OK: return "ok";
    case FETCH_STALE: return "stale";
    case FETCH_ERROR: return "error";
    case FETCH_BACKUP: return "backup";
    default: return "none";
  }
}

const OpenWeatherMapCurrentData* currentWeatherServiceGetData(void) {
  return currentWeatherServiceGetDataForCity(s_selectedCityIndex);
}

const OpenWeatherMapCurrentData* currentWeatherServiceGetDataForCity(uint8_t cityIndex) {
  if (cityRuntime(cityIndex) == nullptr || !cityRuntime(cityIndex)->weather.hasData) {
    return nullptr;
  }
  return &cityRuntime(cityIndex)->weather.data;
}

const char* currentWeatherServiceGetCityName(void) {
  return currentWeatherServiceGetCityNameForCity(s_selectedCityIndex);
}

const char* currentWeatherServiceGetCityNameForCity(uint8_t cityIndex) {
  if (cityRuntime(cityIndex) == nullptr) {
    return "n/a";
  }
  if (cityRuntime(cityIndex)->weather.hasData && cityRuntime(cityIndex)->weather.data.cityName.length() > 0) {
    return cityRuntime(cityIndex)->weather.data.cityName.c_str();
  }
  return CITY_FALLBACK_NAMES[cityIndex];
}

uint8_t currentWeatherServiceGetCityIndex(void) {
  return s_selectedCityIndex;
}

bool currentWeatherServiceHasData(void) {
  return currentWeatherServiceHasDataForCity(s_selectedCityIndex);
}

bool currentWeatherServiceHasDataForCity(uint8_t cityIndex) {
  return cityRuntime(cityIndex) != nullptr && cityRuntime(cityIndex)->weather.hasData;
}

uint32_t currentWeatherServiceGetAgeSeconds(uint32_t nowMs) {
  return currentWeatherServiceGetAgeSecondsForCity(s_selectedCityIndex, nowMs);
}

uint32_t currentWeatherServiceGetAgeSecondsForCity(uint8_t cityIndex, uint32_t nowMs) {
  if (cityRuntime(cityIndex) == nullptr || !cityRuntime(cityIndex)->weather.hasData || cityRuntime(cityIndex)->weather.lastSuccessMs == 0) {
    return 0;
  }
  return (nowMs - cityRuntime(cityIndex)->weather.lastSuccessMs) / 1000UL;
}

uint32_t currentWeatherServiceGetLastSuccessMsForCity(uint8_t cityIndex) {
  if (cityRuntime(cityIndex) == nullptr) {
    return 0;
  }
  return cityRuntime(cityIndex)->weather.lastSuccessMs;
}
