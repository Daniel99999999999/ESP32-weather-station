#include "aqi_service.h"

#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

#include "app_config.h"
#include "current_weather_service.h"
#include "settings.h"
#include "city_runtime.h"
#include "hardware_diagnostics.h"

static uint8_t s_selectedCityIndex = 0;
static uint8_t s_roundRobinCityIndex = 0;

// Harmonogram odświeżania i retry dla AQI.
static const uint32_t AQI_REFRESH_MS = REFRESH_AQI_MIN * 60UL * 1000UL;
static const uint32_t AQI_RETRY_MS = 60UL * 1000UL;
static const uint32_t AQI_STALE_MS = AQI_REFRESH_MS * 2UL;
static const uint32_t AQI_HTTP_TIMEOUT_MS = 5000UL;

static bool parseJsonStringField(const String &json, const char *token, String &outValue) {
  int pos = json.indexOf(token);
  if (pos < 0) return false;
  pos += strlen(token);

  int end = json.indexOf('\"', pos);
  if (end < 0) return false;

  outValue = json.substring(pos, end);
  return true;
}

static bool parseJsonIntField(const String &json, const char *token, int &outValue) {
  int pos = json.indexOf(token);
  if (pos < 0) return false;
  pos += strlen(token);

  while (pos < (int)json.length() && (json[pos] == ' ' || json[pos] == '\"')) pos++;

  int end = pos;
  bool seen = false;
  while (end < (int)json.length()) {
    char c = json[end];
    if ((c >= '0' && c <= '9') || c == '-') {
      seen = true;
      end++;
      continue;
    }
    break;
  }

  if (!seen) return false;
  outValue = json.substring(pos, end).toInt();
  return true;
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

// Pobiera AQI z konkretnej ścieżki WAQI; może to być id stacji albo nazwa miasta.
static bool fetchAqiFromPath(AqiServiceData &outData, const String &path) {
  const NetworkMemoryProbe memory("aqi");
  const String url = String("https://api.waqi.info/feed/") + path + "/?token=" + AQI_TOKEN;

  WiFiClientSecure client;
  client.setInsecure();

  HTTPClient http;
  if (!http.begin(client, url)) {
    log_e("AQI HTTP begin failed for path %s", path.c_str());
    return false;
  }

  http.setTimeout(AQI_HTTP_TIMEOUT_MS);
  const int code = http.GET();
  if (code != HTTP_CODE_OK) {
    log_e("AQI HTTP error for path %s: %d", path.c_str(), code);
    http.end();
    return false;
  }

  const String payload = http.getString();
  http.end();

  String status;
  if (!parseJsonStringField(payload, "\"status\":\"", status) || status != "ok") {
    return false;
  }

  outData = {-1, -1, -1};
  bool ok = parseJsonIntField(payload, "\"aqi\":", outData.aqi);

  float pm25f = -1.0f;
  float pm10f = -1.0f;
  parseJsonFloatField(payload, "\"pm25\":{\"v\":", pm25f);
  parseJsonFloatField(payload, "\"pm10\":{\"v\":", pm10f);
  int pm25 = (pm25f >= 0.0f) ? (int)(pm25f + 0.5f) : -1;
  int pm10 = (pm10f >= 0.0f) ? (int)(pm10f + 0.5f) : -1;
  outData.pm25 = pm25;
  outData.pm10 = pm10;

  return ok;
}

// Próbuje pobrać AQI najpierw po station id, a potem po nazwie miasta jako fallback.
static bool fetchAqi(AqiServiceData &outData, uint8_t cityIndex) {
  if (cityRuntime(cityIndex) == nullptr) {
    return false;
  }

  const String stationId = AQI_STATION_IDS[cityIndex];
#if defined(WEATHER_MAPS_CONFIG)
  Serial.printf("[API] aqi city=%u station\n", unsigned(cityIndex));
#endif
  if (fetchAqiFromPath(outData, stationId)) {
    return true;
  }

  String cityName = currentWeatherServiceGetCityNameForCity(cityIndex);
  cityName.replace(" ", "%20");
#if defined(WEATHER_MAPS_CONFIG)
  Serial.printf("[API] aqi city=%u fallback\n", unsigned(cityIndex));
#endif
  if (fetchAqiFromPath(outData, cityName)) {
    return true;
  }

  return false;
}

void aqiServiceInit(void) {
  s_selectedCityIndex = 0;
  s_roundRobinCityIndex = 0;
}

// Getter bez sufiksu ForCity() ma odwoływać się do tego miasta.
void aqiServiceSetCity(uint8_t cityIndex) {
  if (cityRuntime(cityIndex) == nullptr) {
    return;
  }
  s_selectedCityIndex = cityIndex;
}

// Round-robin po włączonych miastach.
void aqiServiceUpdate(uint32_t nowMs) {
  const uint8_t cityCount = activeCityCount();
  for (uint8_t city = 0; city < cityCount; city++) {
    auto &cache = cityRuntime(city)->aqi;
    if (cache.hasData &&
        (nowMs - cache.lastSuccessMs) > AQI_STALE_MS &&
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
    const auto &cache = cityRuntime(city)->aqi;
    if (nowMs < cache.nextAttemptMs) {
      continue;
    }
    const bool refreshDue =
      !cache.hasData || (nowMs - cache.lastSuccessMs) >= AQI_REFRESH_MS;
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
  auto &cache = cityRuntime(city)->aqi;
  cache.state = FETCH_RUNNING;

  AqiServiceData nextData = {-1, -1, -1};
  if (fetchAqi(nextData, city)) {
    cache.data = nextData;
    cache.hasData = true;
    cache.lastSuccessMs = nowMs;
    cache.state = FETCH_OK;
    cache.nextAttemptMs = nowMs + AQI_REFRESH_MS;
    FW_LOG_I("AQI updated for %s aqi=%d pm25=%d pm10=%d",
          currentWeatherServiceGetCityNameForCity(city),
          cache.data.aqi,
          cache.data.pm25,
          cache.data.pm10);
    return;
  }

  cache.state = cache.hasData ? FETCH_STALE : FETCH_ERROR;
  cache.nextAttemptMs = nowMs + AQI_RETRY_MS;
}

DataFetchState aqiServiceGetState(void) {
  return aqiServiceGetStateForCity(s_selectedCityIndex);
}

DataFetchState aqiServiceGetStateForCity(uint8_t cityIndex) {
  if (cityRuntime(cityIndex) == nullptr) {
    return FETCH_NONE;
  }
  return cityRuntime(cityIndex)->aqi.state;
}

const char* aqiServiceGetStateLabel(void) {
  switch (aqiServiceGetState()) {
    case FETCH_RUNNING: return "running";
    case FETCH_OK: return "ok";
    case FETCH_STALE: return "stale";
    case FETCH_ERROR: return "error";
    case FETCH_BACKUP: return "backup";
    default: return "none";
  }
}

bool aqiServiceHasData(void) {
  return aqiServiceHasDataForCity(s_selectedCityIndex);
}

bool aqiServiceHasDataForCity(uint8_t cityIndex) {
  return cityRuntime(cityIndex) != nullptr && cityRuntime(cityIndex)->aqi.hasData;
}

uint8_t aqiServiceGetCityIndex(void) {
  return s_selectedCityIndex;
}

const char* aqiServiceGetCityName(void) {
  return currentWeatherServiceGetCityNameForCity(s_selectedCityIndex);
}

uint32_t aqiServiceGetAgeSeconds(uint32_t nowMs) {
  return aqiServiceGetAgeSecondsForCity(s_selectedCityIndex, nowMs);
}

uint32_t aqiServiceGetAgeSecondsForCity(uint8_t cityIndex, uint32_t nowMs) {
  if (cityRuntime(cityIndex) == nullptr || !cityRuntime(cityIndex)->aqi.hasData || cityRuntime(cityIndex)->aqi.lastSuccessMs == 0) {
    return 0;
  }
  return (nowMs - cityRuntime(cityIndex)->aqi.lastSuccessMs) / 1000UL;
}

const AqiServiceData* aqiServiceGetData(void) {
  return aqiServiceGetDataForCity(s_selectedCityIndex);
}

const AqiServiceData* aqiServiceGetDataForCity(uint8_t cityIndex) {
  if (cityRuntime(cityIndex) == nullptr || !cityRuntime(cityIndex)->aqi.hasData) {
    return nullptr;
  }
  return &cityRuntime(cityIndex)->aqi.data;
}
