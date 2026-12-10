#pragma once

#include <Arduino.h>

struct DiagnosticMemory {
  uint32_t total, free, minimum, largestInternal, dmaFree;
  uint32_t psramTotal, psramFree;
};

struct DiagnosticHardware {
  const char *chip;
  uint8_t revision, cores, resetReason;
  uint32_t cpuMhz, flashBytes, flashHz, imageBytes, runningSlot, otaSlot;
  FlashMode_t flashMode;
  bool psramDetected;
};

DiagnosticMemory diagnosticMemory();
const DiagnosticHardware &diagnosticHardware();
const char *diagnosticResetName();
const char *diagnosticFlashMode();
uint64_t diagnosticUptimeSeconds();
uint32_t diagnosticLoopStackMinimum();
void diagnosticsInit();
void diagnosticsPrintHardware(bool littleFsMounted);
void diagnosticsPrintMemory(const char *operation, const char *phase, uint32_t elapsedMs = 0);
void diagnosticsTick();

// Scope spans the real operation, including cleanup and early returns.
class NetworkMemoryProbe {
public:
  explicit NetworkMemoryProbe(const char *operation);
  ~NetworkMemoryProbe();
  NetworkMemoryProbe(const NetworkMemoryProbe &) = delete;
  NetworkMemoryProbe &operator=(const NetworkMemoryProbe &) = delete;
private:
  const char *operation_;
  uint32_t startedMs_;
};
