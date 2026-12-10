#include "map_diagnostic_tests.h"

#if defined(MAP_DIAG_SD) || defined(MAP_DIAG_HTTP) || defined(MAP_DIAG_PNG)
#include "hardware_diagnostics.h"

#if defined(MAP_DIAG_SD) || defined(MAP_DIAG_HTTP)
#include <atomic>
#include <esp_heap_caps.h>
namespace {
std::atomic<bool> running{false};
std::atomic<bool> stopRequested{false};
}
#endif

#if defined(MAP_DIAG_SD)
#include "ambient.h"
#include "settings.h"
#include <SD.h>
#include <SPI.h>
#include <esp_timer.h>
#include <fcntl.h>
#include <unistd.h>

#if defined(USE_HSPI_PORT) || defined(TFT_PARALLEL_8_BIT)
#error "The microSD diagnostic expects the existing VSPI LCD configuration"
#endif

namespace {
constexpr int SD_CS = 5, SD_MOSI = 23, SD_CLK = 18, SD_MISO = 19;
constexpr uint32_t SD_SPI_HZ = 10000000;
constexpr size_t TEST_BYTES = 256 * 1024;
constexpr const char *MOUNT = "/sd-diag";

constexpr bool usesSdPin(int pin) {
  return pin == SD_CS || pin == SD_MOSI || pin == SD_CLK || pin == SD_MISO;
}
static_assert(!usesSdPin(TFT_MISO) && !usesSdPin(TFT_MOSI) && !usesSdPin(TFT_SCLK) &&
              !usesSdPin(TFT_CS) && !usesSdPin(TFT_DC) && !usesSdPin(TFT_RST) &&
              !usesSdPin(PIN_LCD_BL) && !usesSdPin(TOUCH_SDA) && !usesSdPin(TOUCH_SCL) &&
              !usesSdPin(TOUCH_INT) && !usesSdPin(TOUCH_RST) && !usesSdPin(PIN_LDR) &&
              !usesSdPin(PIN_RGB_R) && !usesSdPin(PIN_RGB_G) && !usesSdPin(PIN_RGB_B),
              "microSD pin conflict");

std::atomic<uint32_t> sdTouchPolls{0}, sdTouchHits{0}, sdLcdWrites{0};
std::atomic<bool> sdDuringIo{false}, sdCheckUi{false};
bool sdAwaitingIdleSample = false;
uint32_t sdIdleSampleAt = 0;

const char *cardName(sdcard_type_t type) {
  switch (type) {
    case CARD_MMC: return "MMC";
    case CARD_SD: return "SDSC";
    case CARD_SDHC: return "SDHC/SDXC";
    default: return "unknown";
  }
}

uint8_t pattern(size_t offset, size_t block) {
  return static_cast<uint8_t>((offset * 37U) ^ (offset >> 8) ^ (offset >> 16) ^ (block >> 10));
}

bool sdBenchmark(int fd, uint8_t *buffer, size_t block) {
  if (lseek(fd, 0, SEEK_SET) != 0) return false;
  uint64_t writeUs = 0, readUs = 0;
  for (size_t offset = 0; offset < TEST_BYTES; offset += block) {
    if (stopRequested) return false;
    for (size_t i = 0; i < block; ++i) buffer[i] = pattern(offset + i, block);
    const uint64_t start = esp_timer_get_time();
    const ssize_t sent = write(fd, buffer, block);
    writeUs += esp_timer_get_time() - start;
    if (sent != static_cast<ssize_t>(block)) return false;
    delay(1);
  }
  const uint64_t start = esp_timer_get_time();
  if (fsync(fd) != 0) return false;
  writeUs += esp_timer_get_time() - start;

  if (lseek(fd, 0, SEEK_SET) != 0) return false;
  for (size_t offset = 0; offset < TEST_BYTES; offset += block) {
    if (stopRequested) return false;
    const uint64_t begin = esp_timer_get_time();
    const ssize_t got = read(fd, buffer, block);
    readUs += esp_timer_get_time() - begin;
    if (got != static_cast<ssize_t>(block)) return false;
    for (size_t i = 0; i < block; ++i) {
      if (buffer[i] != pattern(offset + i, block)) return false;
    }
    delay(1);
  }
  Serial.printf("[SD] block=%u KiB write=%lu KiB/s read=%lu KiB/s integrity=PASS\n",
                (unsigned)(block / 1024),
                (unsigned long)((TEST_BYTES / 1024) * 1000000ULL / (writeUs ? writeUs : 1)),
                (unsigned long)((TEST_BYTES / 1024) * 1000000ULL / (readUs ? readUs : 1)));
  return true;
}

void runSdDiagnostic(bool checkUi) {
  SPIClass bus(HSPI);
  bus.begin(SD_CLK, SD_MISO, SD_MOSI, SD_CS);
  // Last parameter is format_if_empty; never format or retry with formatting.
  if (!SD.begin(SD_CS, bus, SD_SPI_HZ, MOUNT, 1, false)) {
    Serial.println("[SD] mount failed or no card; no format attempted");
    SD.end();
    return;
  }
  const uint64_t total = SD.totalBytes(), used = SD.usedBytes();
  Serial.printf("[SD] type=%s card=%llu total=%llu used=%llu free=%llu\n",
                cardName(SD.cardType()), (unsigned long long)SD.cardSize(),
                (unsigned long long)total, (unsigned long long)used,
                (unsigned long long)(total >= used ? total - used : 0));
  diagnosticsPrintMemory("microSD", "mounted");
  if (total < used || total - used < TEST_BYTES + 32768U) {
    Serial.println("[SD] not enough filesystem space; write skipped");
    SD.end();
    return;
  }

  constexpr size_t sizes[] = {1024, 4096, 16384, 65536};
  uint8_t *buffer = nullptr;
  size_t capacity = 0;
  for (int i = 3; i >= 0 && !buffer; --i) {
    capacity = sizes[i];
    buffer = static_cast<uint8_t *>(heap_caps_malloc(capacity, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  }
  if (!buffer) {
    Serial.println("[SD] no benchmark buffer available");
    SD.end();
    return;
  }
  char path[32];
  snprintf(path, sizeof(path), "%s/W%07lX.BIN", MOUNT, (unsigned long)(esp_random() & 0x0FFFFFFFU));
  const int fd = open(path, O_CREAT | O_EXCL | O_RDWR, 0600);
  if (fd < 0) {
    Serial.println("[SD] could not exclusively create a test file; existing files untouched");
    free(buffer);
    SD.end();
    return;
  }
  Serial.printf("[SD] created %s (temporary)\n", path);
  diagnosticsPrintMemory("microSD", "buffer-and-file");
  bool ok = true;
  bool complete = true;
  sdTouchPolls = sdTouchHits = sdLcdWrites = 0;
  sdDuringIo = checkUi;
  for (const size_t block : sizes) {
    if (block > capacity) {
      Serial.printf("[SD] block=%u KiB SKIP (no contiguous buffer)\n", (unsigned)(block / 1024));
      complete = false;
    } else if (!sdBenchmark(fd, buffer, block)) {
      Serial.printf("[SD] block=%u KiB FAIL (I/O or content mismatch)\n", (unsigned)(block / 1024));
      ok = false;
      break;
    }
  }
  if (ok && checkUi) {
    Serial.println("[SD] 5 s LCD/touch check: touch the Debug screen now");
    for (uint8_t i = 0; i < 50; ++i) {
      if (stopRequested || lseek(fd, i * 1024, SEEK_SET) < 0 || read(fd, buffer, 1024) != 1024) {
        ok = false;
        break;
      }
      delay(100);
    }
  }
  sdDuringIo = false;
  if (checkUi) {
    Serial.printf("[SD] simultaneous lcdWrites=%lu touchPolls=%lu touchActive=%lu humanCheck=%s\n",
                  (unsigned long)sdLcdWrites.load(), (unsigned long)sdTouchPolls.load(),
                  (unsigned long)sdTouchHits.load(),
                  sdLcdWrites.load() && sdTouchHits.load() ? "confirm visually" : "not demonstrated");
  } else {
    Serial.println("[SD] LCD/touch check skipped (UART-only test)");
  }
  if (close(fd) != 0) ok = false;
  if (unlink(path) != 0) {
    Serial.printf("[SD] cleanup FAILED; own test file remains: %s\n", path);
    ok = false;
  }
  free(buffer);
  SD.end();
  Serial.printf("[SD] result=%s\n", !ok ? "FAIL" : complete ? "PASS" : "PARTIAL");
}

void sdTask(void *) {
  diagnosticsPrintMemory("microSD", "before");
  runSdDiagnostic(sdCheckUi);
  diagnosticsPrintMemory("microSD", "after");
  running = false;
  vTaskDelete(nullptr);
}
}
#endif

#if defined(MAP_DIAG_HTTP)
#include "settings.h"
#include "map_diagnostic_ca.h"
#include "util.h"
#include <HTTPClient.h>
#include <JsonStreamingParser.h>
#include <WiFiClientSecure.h>
#include <ctype.h>
#include <esp_timer.h>
#include <memory>
#include <new>

namespace {
constexpr size_t MANIFEST_LIMIT = 8192, TILE_LIMIT = 32768;
struct PhasePeak {
  uint32_t generation = 0, minHeap = 0, minBlock = 0, count = 0;
  bool active = false;
} phase;
portMUX_TYPE phaseLock = portMUX_INITIALIZER_UNLOCKED;

void sampleHttpsPhase(void *) {
  portENTER_CRITICAL(&phaseLock);
  const bool active = phase.active;
  const uint32_t generation = phase.generation;
  portEXIT_CRITICAL(&phaseLock);
  if (!active) return;
  const auto m = diagnosticMemory();
  portENTER_CRITICAL(&phaseLock);
  if (phase.active && phase.generation == generation) {
    phase.minHeap = min(phase.minHeap, m.free);
    phase.minBlock = min(phase.minBlock, m.largestInternal);
    ++phase.count;
  }
  portEXIT_CRITICAL(&phaseLock);
}

class HttpsPhase {
public:
  HttpsPhase(const char *target, const char *name) : target_(target), name_(name) {
    diagnosticsPrintMemory(target_, name_);
    before_ = diagnosticMemory();
    portENTER_CRITICAL(&phaseLock);
    ++phase.generation;
    phase.minHeap = before_.free;
    phase.minBlock = before_.largestInternal;
    phase.count = 0;
    phase.active = true;
    portEXIT_CRITICAL(&phaseLock);
    start_ = millis();
  }
  ~HttpsPhase() {
    const uint32_t elapsed = millis() - start_;
    const auto after = diagnosticMemory();
    portENTER_CRITICAL(&phaseLock);
    const PhasePeak sampled = phase;
    phase.active = false;
    portEXIT_CRITICAL(&phaseLock);
    const uint32_t lowest = min(sampled.minHeap, after.free);
    Serial.printf("[HTTPS] %s %s ms=%lu heapBefore=%lu heapAfter=%lu sampledMin=%lu peakDelta=%lu largestMin=%lu samples=%lu\n",
                  target_, name_, (unsigned long)elapsed, (unsigned long)before_.free,
                  (unsigned long)after.free, (unsigned long)lowest, (unsigned long)(before_.free - lowest),
                  (unsigned long)min(sampled.minBlock, after.largestInternal), (unsigned long)sampled.count);
  }
private:
  const char *target_, *name_;
  DiagnosticMemory before_;
  uint32_t start_;
};

class BodyBuffer final : public Stream {
public:
  explicit BodyBuffer(size_t limit) : limit_(limit) {
    data = static_cast<uint8_t *>(heap_caps_malloc(limit, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  }
  ~BodyBuffer() { free(data); }
  size_t write(uint8_t byte) override { return write(&byte, 1); }
  size_t write(const uint8_t *bytes, size_t count) override {
    if (!data || count > limit_ - length || stopRequested || millis() - started > 16000U) return 0;
    memcpy(data + length, bytes, count);
    length += count;
    return count;
  }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  void flush() override {}
  uint8_t *data = nullptr;
  size_t length = 0;
  uint32_t started = 0;
private:
  const size_t limit_;
};

#if defined(MAP_DIAG_INTEGRATED)
std::atomic<BodyBuffer *> pendingRadarTile{nullptr};
#endif

class RadarManifest final : public JsonListener {
public:
  String host, path;
  uint32_t time = 0;
  bool finished = false;

  void whitespace(char) override {}
  void startDocument() override {}
  void endDocument() override { finished = true; }
  void key(String name) override { key_ = name; }
  void startObject() override {
    if (depth_ == 1 && key_ == "radar") radar_ = true;
    if (past_ && depth_ == 3) {
      frameTime_ = 0;
      framePath_ = "";
    }
    ++depth_;
  }
  void endObject() override {
    if (past_ && depth_ == 4 && frameTime_ > time && framePath_.length()) {
      time = frameTime_;
      path = framePath_;
    }
    if (depth_ == 2) radar_ = false;
    --depth_;
  }
  void startArray() override {
    if (radar_ && depth_ == 2 && key_ == "past") past_ = true;
    ++depth_;
  }
  void endArray() override {
    if (depth_ == 3) past_ = false;
    --depth_;
  }
  void value(String value) override {
    if (depth_ == 1 && key_ == "host") host = value;
    if (!past_ || depth_ != 4) return;
    if (key_ == "time") frameTime_ = strtoul(value.c_str(), nullptr, 10);
    if (key_ == "path") framePath_ = value;
  }
private:
  unsigned depth_ = 0;
  bool radar_ = false, past_ = false;
  String key_, framePath_;
  uint32_t frameTime_ = 0;
};

bool validRadarPath(const String &path) {
  if (!path.startsWith("/v2/radar/") || path.length() < 11 || path.length() > 80) return false;
  for (size_t i = 10; i < path.length(); ++i) {
    const unsigned char c = path[i];
    if (!isalnum(c) && c != '-' && c != '_') return false;
  }
  return true;
}

bool requestHttps(const char *label, const char *host, const char *path, size_t limit, BodyBuffer &body) {
  if (!body.data || stopRequested || WiFi.status() != WL_CONNECTED) return false;
  IPAddress ip;
  bool ok;
  {
    HttpsPhase measure(label, "dns");
    ok = WiFi.hostByName(host, ip) == 1;
  }
  if (!ok) {
    Serial.printf("[HTTPS] %s DNS failed\n", label);
    return false;
  }
  {
    WiFiClient tcp;
    {
      HttpsPhase measure(label, "tcp-only-probe");
      ok = tcp.connect(ip, 443, 3500) == 1;
    }
    tcp.stop();
  }
  if (!ok || stopRequested) {
    Serial.printf("[HTTPS] %s TCP failed or cancelled\n", label);
    return false;
  }

  int code = 0, received = -1;
  diagnosticsPrintMemory(label, "before-tls");
  {
    WiFiClientSecure tls;
    tls.setCACert(MAP_DIAG_ROOT_CA);
    tls.setTimeout(4);
    tls.setHandshakeTimeout(7);
    {
      // Reuse the resolved IP, while retaining SNI and verification of the DNS name.
      HttpsPhase measure(label, "tcp-plus-tls-handshake");
      ok = tls.connect(ip, 443, host, MAP_DIAG_ROOT_CA, nullptr, nullptr) == 1;
    }
    if (ok && !stopRequested) {
      HTTPClient http;
      http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
      http.setTimeout(5000);
      http.setConnectTimeout(3500);
      if (http.begin(tls, String("https://") + host + path)) {
        HttpsPhase measure(label, "http-get");
        body.started = millis();
        code = http.GET();
        if (code == HTTP_CODE_OK && http.getSize() <= static_cast<int>(limit) && tls.connected()) {
          received = http.writeToStream(&body);
        }
        http.end();
      }
    }
    tls.stop();
  }
  // The compressed buffer is the only resource deliberately retained for inspection.
  diagnosticsPrintMemory(label, "tls-released");
  Serial.printf("[HTTPS] %s tls=%s http=%d transfer=%d bytes=%u\n",
                label, ok ? "verified" : "failed", code, received, (unsigned)body.length);
  return code == HTTP_CODE_OK && received > 0 && static_cast<size_t>(received) == body.length;
}

void checkTile(const char *label, const char *host, const char *path) {
  BodyBuffer tile(TILE_LIMIT);
  if (!requestHttps(label, host, path, TILE_LIMIT, tile)) return;
  const uint8_t signature[] = {137, 80, 78, 71, 13, 10, 26, 10};
  if (tile.length < 33 || memcmp(tile.data, signature, sizeof(signature)) ||
      memcmp(tile.data + 12, "IHDR", 4)) {
    Serial.printf("[HTTPS] %s invalid PNG header\n", label);
    return;
  }
  auto be32 = [](const uint8_t *p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
  };
  Serial.printf("[HTTPS] %s PNG after TLS release: %lux%lu bitDepth=%u colorType=%u interlace=%u\n",
                label, (unsigned long)be32(tile.data + 16), (unsigned long)be32(tile.data + 20),
                tile.data[24], tile.data[25], tile.data[28]);
}

bool radarTilePath(const char *label, const char *apiHost, const char *tileHost, char (&path)[112]) {
  BodyBuffer body(MANIFEST_LIMIT);
  if (!requestHttps(label, apiHost, "/public/weather-maps.json", MANIFEST_LIMIT, body)) return false;
  RadarManifest manifest;
  JsonStreamingParser parser;
  parser.setListener(&manifest);
  for (size_t i = 0; i < body.length; ++i) parser.parse(body.data[i]);
  if (!manifest.finished || manifest.host != String("https://") + tileHost || !validRadarPath(manifest.path)) {
    Serial.printf("[HTTPS] %s rejected manifest (host, format or missing past frame)\n", label);
    return false;
  }
  // Fixed public region sample (Kielce), not the user's location.
  const int length = snprintf(path, sizeof(path), "%s/256/7/71/42/2/0_0.png", manifest.path.c_str());
  return length > 0 && static_cast<size_t>(length) < sizeof(path);
}

void radarRequest(const char *manifestLabel, const char *tileLabel, const char *apiHost, const char *tileHost) {
  char path[112];
  if (radarTilePath(manifestLabel, apiHost, tileHost, path)) checkTile(tileLabel, tileHost, path);
}

void probeHttpsProviders() {
  radarRequest("rainviewer-manifest", "rainviewer-tile", "api.rainviewer.com", "tilecache.rainviewer.com");
  radarRequest("librewxr-manifest", "librewxr-tile", "api.librewxr.net", "api.librewxr.net");
  const String &key = OPEN_WEATHER_MAP_API_KEY;
  bool keyValid = key.length() == 32;
  for (size_t i = 0; keyValid && i < key.length(); ++i) keyValid = isxdigit(static_cast<unsigned char>(key[i]));
  if (keyValid && !stopRequested) {
    char path[100];
    snprintf(path, sizeof(path), "/map/clouds_new/7/71/42.png?appid=%s", key.c_str());
    checkTile("openweather-clouds", "tile.openweathermap.org", path);
  } else {
    Serial.println("[HTTPS] openweather-clouds skipped (missing suitable key or cancelled)");
  }
}

#if defined(MAP_DIAG_INTEGRATED)
std::unique_ptr<BodyBuffer> downloadRadarTile() {
  const char *tileHost = "tilecache.rainviewer.com";
  char path[112];
  if (!radarTilePath("radar-manifest", "api.rainviewer.com", tileHost, path)) return nullptr;
  std::unique_ptr<BodyBuffer> tile(new (std::nothrow) BodyBuffer(TILE_LIMIT));
  if (!tile || !requestHttps("radar-tile", tileHost, path, TILE_LIMIT, *tile)) return nullptr;
  return tile;
}
#endif

void httpsTask(void *context) {
#if defined(MAP_DIAG_INTEGRATED)
  const bool integrated = context != nullptr;
  std::unique_ptr<BodyBuffer> tile;
#else
  (void)context;
#endif
  diagnosticsPrintMemory("https-suite", "before");
  if (WiFi.status() != WL_CONNECTED || !hasValidTime()) {
    Serial.println("[HTTPS] requires Wi-Fi and valid SNTP time; no insecure fallback");
  } else {
    esp_timer_handle_t sampler = nullptr;
    esp_timer_create_args_t args{};
    args.callback = sampleHttpsPhase;
    args.name = "https-heap";
    const bool sampling = esp_timer_create(&args, &sampler) == ESP_OK &&
                          esp_timer_start_periodic(sampler, 10000) == ESP_OK;
    if (!sampling) Serial.println("[HTTPS] heap sampler unavailable; using boundary measurements");
#if defined(MAP_DIAG_INTEGRATED)
    if (integrated) tile = downloadRadarTile();
    else
#endif
      probeHttpsProviders();
    if (sampler) {
      if (sampling) esp_timer_stop(sampler);
      esp_timer_delete(sampler);
    }
  }
  diagnosticsPrintMemory("https-suite", "after");
#if defined(MAP_DIAG_INTEGRATED)
  if (tile) {
    Serial.printf("[MAP] HTTPS released; passing %u compressed bytes to LCD task\n", (unsigned)tile->length);
    pendingRadarTile.store(tile.release());
  } else {
    if (integrated) Serial.println("[MAP] FAIL: no verified tile downloaded");
    running = false;
  }
#else
  running = false;
#endif
  vTaskDelete(nullptr);
}
}
#endif

#if defined(MAP_DIAG_PNG)
#include "map_diag_png_fixtures.h"
#include "weather_png_pixels.h"
#include <PNGdec.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <memory>
#include <new>

namespace {
constexpr size_t PNG_HEAP_RESERVE = 16384U;
bool pngPreview = false;

std::unique_ptr<PNG> acquireDecoder(size_t budget) {
  const DiagnosticMemory m = diagnosticMemory();
  if (budget < sizeof(PNG) || m.largestInternal < sizeof(PNG) || m.free < sizeof(PNG) + PNG_HEAP_RESERVE) return nullptr;
  return std::unique_ptr<PNG>(new (std::nothrow) PNG());
}

struct PngRows {
  TFT_eSPI *display = nullptr;
  uint16_t rgb[256];
  uint16_t count = 0;
  uint32_t hash = 2166136261U;
  uint32_t minHeap = UINT32_MAX;
  uint64_t drawUs = 0;
};

int drawPngRow(PNGDRAW *row) {
  auto &test = *static_cast<PngRows *>(row->pUser);
  if (row->iWidth != 256 || row->y != test.count || row->y >= 256) return 0;
  const bool indexed = row->iPixelType == PNG_PIXEL_INDEXED &&
                       WeatherMaps::supported(*row) &&
                       row->iHasAlpha && row->pPalette;
  const bool rgba = row->iPixelType == PNG_PIXEL_TRUECOLOR_ALPHA && row->iBpp == 8;
  if (!indexed && !rgba) return 0;

  constexpr uint8_t backgrounds[2][3] = {{15, 40, 72}, {80, 104, 120}};
  const auto mix = [](uint8_t fg, uint8_t bg, uint8_t alpha) {
    return (fg * alpha + bg * (255 - alpha) + 127) / 255;
  };
  for (int x = 0; x < row->iWidth; ++x) {
    const uint8_t *pixel;
    uint8_t alpha;
    if (indexed) {
      const uint8_t p = WeatherMaps::paletteIndex(*row, x);
      pixel = row->pPalette + p * 3;
      alpha = row->pPalette[768 + p];
    } else {
      pixel = row->pPixels + 4 * x;
      alpha = pixel[3];
    }
    const uint8_t *bg = backgrounds[(x / 32 + row->y / 32) & 1];
    const uint16_t color = ((mix(pixel[0], bg[0], alpha) >> 3) << 11) |
                           ((mix(pixel[1], bg[1], alpha) >> 2) << 5) |
                            (mix(pixel[2], bg[2], alpha) >> 3);
    test.rgb[x] = color;
    test.hash = (test.hash ^ (color & 0xFFU)) * 16777619U;
    test.hash = (test.hash ^ (color >> 8)) * 16777619U;
  }
  if (test.display) {
    const uint64_t start = esp_timer_get_time();
    test.display->pushImage(32, 96 + row->y, 256, 1, test.rgb);
    test.drawUs += esp_timer_get_time() - start;
  }
  ++test.count;
  if ((test.count % 32) == 1) {
    test.minHeap = min(test.minHeap, diagnosticMemory().free);
    yield();
  }
  return 1;
}

template <size_t Size>
bool pngBenchmark(PNG &decoder, const char *label, const uint8_t (&data)[Size], TFT_eSPI *display,
                  uint32_t expected = DIAG_EXPECTED_RGB565_HASH) {
  PngRows rows;
  rows.display = display;
  const uint32_t heapBefore = diagnosticMemory().free;
  rows.minHeap = heapBefore;
  const uint64_t start = esp_timer_get_time();
  const int opened = decoder.openFLASH(const_cast<uint8_t *>(data), Size, drawPngRow);
  const int result = opened == PNG_SUCCESS ? decoder.decode(&rows, PNG_CHECK_CRC) : opened;
  decoder.close();
  const uint64_t elapsed = esp_timer_get_time() - start;
  const bool passed = result == PNG_SUCCESS && rows.count == 256 && rows.hash == expected;
  Serial.printf("[PNG] %s %s result=%d rows=%u hash=%08lx expected=%08lx totalUs=%llu tftUs=%llu heapBefore=%lu sampledMin=%lu\n",
                label, passed ? "PASS" : "FAIL", result, rows.count, (unsigned long)rows.hash,
                (unsigned long)expected, (unsigned long long)elapsed,
                (unsigned long long)rows.drawUs, (unsigned long)heapBefore, (unsigned long)rows.minHeap);
  return passed;
}

#if !defined(MAP_DIAG_INTEGRATED)
bool runPngDiagnostic(TFT_eSPI &display, char command) {
  Serial.printf("[PNG] sizeof(PNG)=%u; simulated low-memory refusal=%s\n", (unsigned)sizeof(PNG),
                acquireDecoder(sizeof(PNG) - 1) ? "FAIL" : "PASS");
  diagnosticsPrintMemory("png-suite", "before");
  auto decoder = acquireDecoder(SIZE_MAX);
  if (!decoder) {
    Serial.println("[PNG] skipped safely: insufficient free heap or contiguous block");
    return false;
  }
  diagnosticsPrintMemory("png-suite", "allocated");
  pngBenchmark(*decoder, "indexed-1+tRNS", DIAG_PNG_INDEXED_1, nullptr, DIAG_EXPECTED_RGB565_HASH_1);
  pngBenchmark(*decoder, "indexed-2+tRNS", DIAG_PNG_INDEXED_2, nullptr);
  pngBenchmark(*decoder, "indexed-4+tRNS", DIAG_PNG_INDEXED_4, nullptr);
  pngBenchmark(*decoder, "indexed-8+tRNS", DIAG_PNG_INDEXED_8, nullptr);
  pngBenchmark(*decoder, "rgba", DIAG_PNG_RGBA, nullptr);

  display.fillRect(0, 76, display.width(), display.height() - 76, TFT_BLACK);
  const bool rendered = command == 'i'
    ? pngBenchmark(*decoder, "indexed-4+tRNS LCD", DIAG_PNG_INDEXED_4, &display)
    : pngBenchmark(*decoder, "rgba LCD", DIAG_PNG_RGBA, &display);
  decoder.reset();
  diagnosticsPrintMemory("png-suite", "released");
  return rendered;
}
#else
bool renderRadarTile(TFT_eSPI &display, const BodyBuffer &tile) {
  constexpr uint8_t signature[] = {137, 80, 78, 71, 13, 10, 26, 10};
  if (tile.length < 33 || memcmp(tile.data, signature, sizeof(signature)) ||
      memcmp(tile.data + 12, "IHDR", 4) || tile.data[28] != 0) return false;
  diagnosticsPrintMemory("integrated", "before-decoder");
  auto decoder = acquireDecoder(SIZE_MAX);
  if (!decoder) {
    Serial.println("[MAP] insufficient contiguous heap for PNG decoder");
    return false;
  }
  diagnosticsPrintMemory("integrated", "decoder-allocated");
  PngRows rows;
  rows.display = &display;
  rows.minHeap = diagnosticMemory().free;
  const uint64_t start = esp_timer_get_time();
  const int opened = decoder->openRAM(tile.data, tile.length, drawPngRow);
  if (opened != PNG_SUCCESS || decoder->getWidth() != 256 || decoder->getHeight() != 256) return false;
  display.fillRect(0, 76, display.width(), display.height() - 76, TFT_BLACK);
  const int result = decoder->decode(&rows, PNG_CHECK_CRC);
  decoder->close();
  Serial.printf("[MAP] result=%d rows=%u hash=%08lx totalUs=%llu tftUs=%llu sampledMin=%lu\n",
                result, rows.count, (unsigned long)rows.hash,
                (unsigned long long)(esp_timer_get_time() - start),
                (unsigned long long)rows.drawUs, (unsigned long)rows.minHeap);
  return result == PNG_SUCCESS && rows.count == 256;
}
#endif
}
#endif

void mapDiagnosticsAnnounce() {
#if defined(MAP_DIAG_SD)
  Serial.println("[SD] send s for storage test; open Debug > Sprzet first to also check LCD/touch.");
#elif defined(MAP_DIAG_INTEGRATED)
  Serial.println("[MAP] send r for one verified RainViewer tile on TFT, or h for HTTPS-only probes.");
#elif defined(MAP_DIAG_HTTP)
  Serial.println("[HTTPS] send h in serial monitor to run public HTTPS probes.");
#elif defined(MAP_DIAG_PNG)
  Serial.println("[PNG] send p for RGBA or i for indexed LCD preview; opens Debug > Sprzet.");
#endif
}

bool mapDiagnosticsOwnsNetwork() {
#if defined(MAP_DIAG_SD) || defined(MAP_DIAG_HTTP)
  return running;
#else
  return false;
#endif
}

void mapDiagnosticsTouchSample(bool active) {
#if defined(MAP_DIAG_SD)
  if (sdDuringIo) {
    ++sdTouchPolls;
    if (active) ++sdTouchHits;
  }
#else
  (void)active;
#endif
}

void mapDiagnosticsResetPreview() {
#if defined(MAP_DIAG_PNG)
  pngPreview = false;
#endif
}

bool mapDiagnosticsTick(TFT_eSPI &display, bool hardwarePageVisible, bool otaBusy) {
#if defined(MAP_DIAG_SD) || defined(MAP_DIAG_HTTP)
  if (otaBusy) stopRequested = true;
#endif
#if defined(MAP_DIAG_INTEGRATED)
  if (std::unique_ptr<BodyBuffer> tile{pendingRadarTile.exchange(nullptr)}) {
    // HTTPS clients are already destroyed. Only the bounded compressed buffer crosses tasks.
    if (!stopRequested) {
      if (!hardwarePageVisible) {
        mapDiagnosticsShowHardwarePage();
        hardwarePageVisible = true;
      }
      pngPreview = renderRadarTile(display, *tile);
    }
    tile.reset();
    diagnosticsPrintMemory("integrated", "released");
    Serial.printf("[MAP] cycle=%s\n", stopRequested ? "CANCELLED" : pngPreview ? "PASS" : "FAIL");
    running = false;
  }
#endif
#if defined(MAP_DIAG_SD)
  static uint32_t lastDraw = 0;
  static bool marker = false;
  if (sdAwaitingIdleSample && !running) {
    // Let the idle task reclaim the benchmark worker's stack and TCB.
    if (!sdIdleSampleAt) sdIdleSampleAt = millis() + 250U;
    if (static_cast<int32_t>(millis() - sdIdleSampleAt) >= 0) {
      diagnosticsPrintMemory("microSD", "worker-released");
      sdAwaitingIdleSample = false;
      sdIdleSampleAt = 0;
    }
  }
  if (sdDuringIo && hardwarePageVisible && millis() - lastDraw >= 250U) {
    lastDraw = millis();
    marker = !marker;
    display.fillRect(289, 412, 14, 14, marker ? TFT_GREEN : TFT_CYAN);
    ++sdLcdWrites;
  }
#endif
  for (uint8_t read = 0; read < 8 && Serial.available(); ++read) {
    const char command = Serial.read();
    if (otaBusy) continue;
#if defined(MAP_DIAG_SD)
    if (command == 's' && !sdAwaitingIdleSample && !running.exchange(true)) {
      stopRequested = false;
      sdCheckUi = hardwarePageVisible;
      diagnosticsPrintMemory("microSD", "before-worker");
      if (xTaskCreate(sdTask, "sd-diag", 6144, nullptr, 1, nullptr) != pdPASS) {
        running = false;
        Serial.println("[SD] could not allocate worker");
      } else {
        sdAwaitingIdleSample = true;
      }
    }
#elif defined(MAP_DIAG_HTTP)
    void *context = nullptr;
#if defined(MAP_DIAG_INTEGRATED)
    if (command == 'r') context = &pendingRadarTile;
#endif
    if ((command == 'h' || context) && !running.exchange(true)) {
      stopRequested = false;
      if (context) diagnosticsPrintMemory("integrated", "before-worker");
      if (xTaskCreate(httpsTask, "https-diag", 10240, context, 1, nullptr) != pdPASS) {
        running = false;
        Serial.println("[HTTPS] could not allocate worker");
      }
    }
#elif defined(MAP_DIAG_PNG)
    if (command == 'p' || command == 'i') {
      if (!hardwarePageVisible) {
        mapDiagnosticsShowHardwarePage();
        hardwarePageVisible = true;
      }
      pngPreview = runPngDiagnostic(display, command);
    }
#endif
  }
#if defined(MAP_DIAG_PNG)
  return pngPreview && hardwarePageVisible;
#else
  return false;
#endif
}
#endif
