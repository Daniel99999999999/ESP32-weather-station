#include "city_runtime.h"

#include <new>
#include <nvs.h>

namespace {
CityRuntime baseCities[OPTIONAL_CITY_INDEX];
CityRuntime *optionalCity = nullptr;
constexpr char SETTINGS_NAMESPACE[] = "weather";
constexpr char CITY_ENABLED_KEY[] = "third_city";
}

uint8_t activeCityCount() {
  return optionalCity ? CITY_COUNT : OPTIONAL_CITY_INDEX;
}

CityRuntime *cityRuntime(uint8_t city) {
  if (city < OPTIONAL_CITY_INDEX) {
    return &baseCities[city];
  }
  return city == OPTIONAL_CITY_INDEX ? optionalCity : nullptr;
}

bool setOptionalCityEnabled(bool enabled) {
  if (!enabled) {
    delete optionalCity;  // Also releases the String buffers in the forecast and RAD caches.
    optionalCity = nullptr;
  } else if (optionalCity == nullptr) {
    optionalCity = new (std::nothrow) CityRuntime{};
    if (optionalCity == nullptr) {
      log_e("Not enough memory to enable the optional city (%u bytes)", (unsigned)sizeof(CityRuntime));
      return false;
    }
  }
  return true;
}

bool loadOptionalCitySetting() {
  uint8_t enabled = 1;
  nvs_handle_t handle;
  if (nvs_open(SETTINGS_NAMESPACE, NVS_READONLY, &handle) == ESP_OK) {
    nvs_get_u8(handle, CITY_ENABLED_KEY, &enabled);
    nvs_close(handle);
  }
  return enabled != 0;
}

bool saveOptionalCitySetting(bool enabled) {
  nvs_handle_t handle;
  if (nvs_open(SETTINGS_NAMESPACE, NVS_READWRITE, &handle) != ESP_OK) {
    return false;
  }
  esp_err_t result = nvs_set_u8(handle, CITY_ENABLED_KEY, enabled);
  if (result == ESP_OK) {
    result = nvs_commit(handle);
  }
  nvs_close(handle);
  return result == ESP_OK;
}

void updateHistoryStats(CityRuntime &runtime) {
  const TemperatureHistory &history = runtime.history;
  CityHistoryStats stats;
  for (uint8_t offset = 0; offset < history.count; ++offset) {
    const uint8_t index = history.indexForOffset(offset);
    const float value = history.values[index];
    if (!isfinite(value)) {
      continue;
    }
    if (!stats.hasData || value < stats.minTemp) {
      stats.minTemp = value;
      stats.minTs = history.timestamps[index];
    }
    if (!stats.hasData || value > stats.maxTemp) {
      stats.maxTemp = value;
      stats.maxTs = history.timestamps[index];
    }
    stats.hasData = true;
  }
  runtime.historyStats = stats;
}
