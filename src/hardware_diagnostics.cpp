#include "hardware_diagnostics.h"

#include <LittleFS.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <esp_timer.h>

namespace {
DiagnosticHardware hardware = {};
TaskHandle_t loopTask = nullptr;
uint32_t lastPeriodicMs = 0;
constexpr uint32_t PERIOD_MS = 60000;
}

DiagnosticMemory diagnosticMemory() {
  return {ESP.getHeapSize(), ESP.getFreeHeap(), ESP.getMinFreeHeap(),
          heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
          heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA),
          ESP.getPsramSize(), ESP.getFreePsram()};
}

const DiagnosticHardware &diagnosticHardware() {
  return hardware;
}

const char *diagnosticResetName() {
  switch (static_cast<esp_reset_reason_t>(hardware.resetReason)) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_EXT: return "pin reset";
    case ESP_RST_SW: return "software";
    case ESP_RST_PANIC: return "panic";
    case ESP_RST_INT_WDT: return "interrupt watchdog";
    case ESP_RST_TASK_WDT: return "task watchdog";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_SDIO: return "SDIO";
    default: return "unknown";
  }
}

const char *diagnosticFlashMode() {
  switch (hardware.flashMode) {
    case FM_QIO: return "QIO";
    case FM_QOUT: return "QOUT";
    case FM_DIO: return "DIO";
    case FM_DOUT: return "DOUT";
    case FM_FAST_READ: return "FAST_READ";
    case FM_SLOW_READ: return "SLOW_READ";
    default: return "unknown";
  }
}

uint64_t diagnosticUptimeSeconds() {
  return static_cast<uint64_t>(esp_timer_get_time()) / 1000000ULL;
}

uint32_t diagnosticLoopStackMinimum() {
  // ESP-IDF FreeRTOS reports the high-water mark in bytes.
  return loopTask ? uxTaskGetStackHighWaterMark(loopTask) : 0U;
}

void diagnosticsInit() {
  loopTask = xTaskGetCurrentTaskHandle();
  const esp_partition_t *running = esp_ota_get_running_partition();
  const esp_partition_t *next = esp_ota_get_next_update_partition(nullptr);
  hardware = {ESP.getChipModel(), static_cast<uint8_t>(ESP.getChipRevision()),
              static_cast<uint8_t>(ESP.getChipCores()), static_cast<uint8_t>(esp_reset_reason()),
              ESP.getCpuFreqMHz(), ESP.getFlashChipSize(), ESP.getFlashChipSpeed(),
              ESP.getSketchSize(), running ? running->size : 0U, next ? next->size : 0U,
              ESP.getFlashChipMode(), psramFound()};
}

void diagnosticsPrintHardware(bool littleFsMounted) {
  Serial.printf("[DIAG] cpu=%s rev=%u cores=%u cpuMHz=%lu flash=%lu flashMode=%s flashHz=%lu reset=%s(%u)\n",
                hardware.chip, hardware.revision, hardware.cores, (unsigned long)hardware.cpuMhz,
                (unsigned long)hardware.flashBytes, diagnosticFlashMode(), (unsigned long)hardware.flashHz,
                diagnosticResetName(), hardware.resetReason);
  Serial.printf("[DIAG] firmware=%lu runningSlot=%lu otaSlot=%lu psramFound=%u\n",
                (unsigned long)hardware.imageBytes, (unsigned long)hardware.runningSlot,
                (unsigned long)hardware.otaSlot, hardware.psramDetected);
  if (littleFsMounted) {
    const size_t total = LittleFS.totalBytes(), used = LittleFS.usedBytes();
    Serial.printf("[DIAG] LittleFS total=%u used=%u free=%u\n",
                  (unsigned)total, (unsigned)used, (unsigned)(total >= used ? total - used : 0));
  } else {
    Serial.println("[DIAG] LittleFS not mounted");
  }
  diagnosticsPrintMemory("hardware", "sample");
}

void diagnosticsPrintMemory(const char *operation, const char *phase, uint32_t elapsedMs) {
  const auto m = diagnosticMemory();
  Serial.printf("[MEM] %s %s ms=%lu up=%llus heap=%lu/%lu min=%lu largest=%lu dma=%lu psram=%lu/%lu stackMin=%lu\n",
                operation, phase, (unsigned long)elapsedMs, (unsigned long long)diagnosticUptimeSeconds(),
                (unsigned long)m.free, (unsigned long)m.total, (unsigned long)m.minimum,
                (unsigned long)m.largestInternal, (unsigned long)m.dmaFree, (unsigned long)m.psramFree,
                (unsigned long)m.psramTotal, (unsigned long)diagnosticLoopStackMinimum());
}

void diagnosticsTick() {
  const uint32_t now = millis();
  if (now - lastPeriodicMs >= PERIOD_MS) {
    lastPeriodicMs = now;
    diagnosticsPrintMemory("periodic", "sample");
  }
}

NetworkMemoryProbe::NetworkMemoryProbe(const char *operation) : operation_(operation), startedMs_(0) {
  diagnosticsPrintMemory(operation_, "before");
  startedMs_ = millis();
}

NetworkMemoryProbe::~NetworkMemoryProbe() {
  diagnosticsPrintMemory(operation_, "after", millis() - startedMs_);
}
