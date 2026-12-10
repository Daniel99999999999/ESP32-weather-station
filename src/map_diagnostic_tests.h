#pragma once

#include <TFT_eSPI.h>

#if defined(MAP_DIAG_SD) || defined(MAP_DIAG_HTTP) || defined(MAP_DIAG_PNG)
#define MAP_DIAGNOSTIC_TESTS 1
void mapDiagnosticsAnnounce();
bool mapDiagnosticsTick(TFT_eSPI &display, bool hardwarePageVisible, bool otaBusy);
void mapDiagnosticsTouchSample(bool active);
void mapDiagnosticsResetPreview();
bool mapDiagnosticsOwnsNetwork();
#if defined(MAP_DIAG_PNG)
void mapDiagnosticsShowHardwarePage();
#endif
#endif
