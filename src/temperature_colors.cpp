#include "temperature_colors.h"

#include <TFT_eSPI.h>
#include <nvs.h>

const uint16_t TEMPERATURE_PALETTE[TEMPERATURE_PALETTE_SIZE] = {
  DEFAULT_TEMPERATURE_COLORS.minimum, TFT_CYAN, TFT_WHITE,
  DEFAULT_TEMPERATURE_COLORS.maximum, TFT_PINK, TFT_ORANGE,
  TFT_GREENYELLOW, TFT_YELLOW, TFT_LIGHTGREY
};

namespace {
constexpr char SETTINGS_NAMESPACE[] = "weather";
constexpr char COLORS_KEY[] = "temp_colors";

bool isPaletteColor(uint16_t color) {
  for (const uint16_t option : TEMPERATURE_PALETTE) {
    if (color == option) return true;
  }
  return false;
}
}

TemperatureColors loadTemperatureColors() {
  nvs_handle_t handle;
  if (nvs_open(SETTINGS_NAMESPACE, NVS_READONLY, &handle) != ESP_OK) {
    return DEFAULT_TEMPERATURE_COLORS;
  }
  uint32_t packed = 0;
  const esp_err_t result = nvs_get_u32(handle, COLORS_KEY, &packed);
  nvs_close(handle);
  if (result != ESP_OK) return DEFAULT_TEMPERATURE_COLORS;

  const uint16_t minimum = static_cast<uint16_t>(packed);
  const uint16_t maximum = static_cast<uint16_t>(packed >> 16);
  return {isPaletteColor(minimum) ? minimum : DEFAULT_TEMPERATURE_COLORS.minimum,
          isPaletteColor(maximum) ? maximum : DEFAULT_TEMPERATURE_COLORS.maximum};
}

bool saveTemperatureColors(const TemperatureColors &colors) {
  nvs_handle_t handle;
  if (nvs_open(SETTINGS_NAMESPACE, NVS_READWRITE, &handle) != ESP_OK) return false;
  const uint32_t packed = (static_cast<uint32_t>(colors.maximum) << 16) | colors.minimum;
  esp_err_t result = nvs_set_u32(handle, COLORS_KEY, packed);
  if (result == ESP_OK) result = nvs_commit(handle);
  nvs_close(handle);
  return result == ESP_OK;
}
