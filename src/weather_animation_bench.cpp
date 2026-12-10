#include "weather_animation_bench.h"

#if defined(WEATHER_MAPS_ANIM_BENCH)
#include "hardware_diagnostics.h"
#include "map_diag_png_fixtures.h"
#include <fcntl.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

namespace WeatherMaps {
namespace AnimBench {
namespace {
constexpr unsigned RGB_BYTES = MAP_WIDTH * MAP_HEIGHT * 2;
constexpr uint32_t MAGIC = 0x31525857; // WXR1, temporary RGB565 viewport.
constexpr uint16_t BLOCKS[] = {1024, 4096, 8192, 16384};
struct Header {
  uint32_t magic, stamp, geometry, style;
  int32_t x, y;
  uint16_t width, height;
  uint8_t z, layer, palette, reserved;
};
static_assert(sizeof(Header) == 32, "WXR1 header layout");

Mode active = Off;
Header header{};
uint32_t token, started, offset, frameStarted;
uint32_t workSd, workTft;
uint8_t index, group, owned;
int fd = -1;
std::unique_ptr<uint16_t[]> block;

struct Stats {
  uint32_t sum = 0, slowest = 0, fastest = UINT32_MAX, sd = 0, tft = 0;
  uint32_t minHeap = UINT32_MAX, largestMin = UINT32_MAX;
  uint16_t count = 0;
};
Stats stats;

void path(char (&value)[48], unsigned file) {
  snprintf(value, sizeof(value), "/wm-sd/WXA-%08lX-%u.tmp", (unsigned long)token, file);
}

int makeFile(unsigned file) {
  char name[48];
  path(name, file);
  const int result = ::open(name, O_CREAT | O_EXCL | O_WRONLY, 0600);
  if (result >= 0) owned |= 1U << file;
  return result;
}

void note(uint32_t wall, uint32_t sd, uint32_t tft) {
  stats.sum += wall;
  stats.fastest = min(wall, stats.fastest);
  stats.slowest = max(wall, stats.slowest);
  stats.sd += sd;
  stats.tft += tft;
  ++stats.count;
  const auto mem = diagnosticMemory();
  stats.minHeap = min(stats.minHeap, mem.free);
  stats.largestMin = min(stats.largestMin, mem.largestInternal);
}

void report(const char *kind, unsigned bytes) {
  if (!stats.count) return;
  Serial.printf("[ANIM] %s block=%u frames=%u avgUs=%lu minUs=%lu maxUs=%lu sdUs=%lu tftUs=%lu heapMin=%lu largestMin=%lu fpsMilli=%lu\n",
                kind, bytes, stats.count, (unsigned long)(stats.sum / stats.count), (unsigned long)stats.fastest,
                (unsigned long)stats.slowest, (unsigned long)(stats.sd / stats.count), (unsigned long)(stats.tft / stats.count),
                (unsigned long)stats.minHeap, (unsigned long)stats.largestMin,
                (unsigned long)(1000000000ULL * stats.count / max(1U, stats.sum)));
  stats = {};
}

void pushPixels(TFT_eSPI &lcd, int top, unsigned first, unsigned count, uint16_t *pixels) {
  const bool swap = lcd.getSwapBytes();
  lcd.setSwapBytes(true);
  while (count) {
    const unsigned x = first % MAP_WIDTH, y = first / MAP_WIDTH;
    const unsigned span = x || count < MAP_WIDTH ? min(count, unsigned(MAP_WIDTH - x)) : count / MAP_WIDTH * MAP_WIDTH;
    if (span >= MAP_WIDTH) lcd.pushImage(0, top + y, MAP_WIDTH, span / MAP_WIDTH, pixels);
    else lcd.pushImage(x, top + y, span, 1, pixels);
    first += span; count -= span; pixels += span;
  }
  lcd.setSwapBytes(swap);
}
}

Mode mode() { return active; }
uint32_t frame() { return 1 + (index & 1); }

bool start(const View &view, uint32_t geometryTag) {
  if (active != Off) return false;
  token = esp_random();
  owned = 0;
  started = millis();
  for (unsigned i = 0; i < 2; ++i) {
    const int file = makeFile(i);
    if (file < 0) { stop(); return false; }
    const uint8_t *png = i ? DIAG_PNG_INDEXED_2 : DIAG_PNG_RGBA;
    const uint32_t bytes = i ? sizeof(DIAG_PNG_INDEXED_2) : sizeof(DIAG_PNG_RGBA);
    const uint32_t tileHeader[] = {0, 0, bytes};
    const bool saved = ::write(file, tileHeader, sizeof(tileHeader)) == sizeof(tileHeader) &&
                       ::write(file, png, bytes) == static_cast<ssize_t>(bytes) && !fsync(file);
    const bool closed = ::close(file) == 0;
    if (!saved || !closed) { stop(); return false; }
  }
  header = {MAGIC, 0, geometryTag, 1, view.x, view.y, MAP_WIDTH, MAP_HEIGHT, view.z, uint8_t(view.layer), 2, 0};
  active = Png;
  index = group = 0;
  workSd = 0;
  stats = {};
  Serial.printf("[ANIM] PNG prepMs=%lu temporaryBytes=%u geometry=%08lX\n", (unsigned long)(millis() - started),
                unsigned(2 * CACHE_HEADER + sizeof(DIAG_PNG_RGBA) + sizeof(DIAG_PNG_INDEXED_2)), (unsigned long)geometryTag);
  return true;
}

void stop() {
  if (fd >= 0) ::close(fd);
  fd = -1;
  for (unsigned i = 0; i < 4; ++i) if (owned & (1U << i)) {
    char name[48]; path(name, i); unlink(name);
  }
  owned = 0;
  active = Off;
  block.reset();
}

int openPng(uint32_t stamp, uint32_t &length) {
  if (stamp < 1 || stamp > 2) return -1;
  char name[48]; path(name, stamp - 1);
  const int input = ::open(name, O_RDONLY);
  if (input < 0) return input;
  uint32_t meta[3];
  if (::read(input, meta, sizeof(meta)) != sizeof(meta)) { ::close(input); return -1; }
  length = meta[2];
  return input;
}

bool startWrite() {
  fd = makeFile(2 + index);
  if (fd < 0) return false;
  header.stamp = frame();
  workSd = 0;
  return ::write(fd, &header, sizeof(header)) == sizeof(header);
}

bool writeRow(int x, int y, const uint16_t *pixels, unsigned width) {
  const uint32_t start = micros();
  const unsigned pos = sizeof(header) + (y * MAP_WIDTH + x) * 2;
  const bool ok = lseek(fd, pos, SEEK_SET) == static_cast<off_t>(pos) &&
                  ::write(fd, pixels, width * 2) == static_cast<ssize_t>(width * 2);
  workSd += micros() - start;
  return ok;
}

void countPngRead(uint32_t elapsedUs) { workSd += elapsedUs; }

bool endPngFrame(bool complete, uint32_t wallUs, uint32_t tftUs) {
  if (!complete) { stop(); return false; }
  if (active == Png) {
    note(wallUs, workSd, tftUs);
    workSd = 0;
    if (++index < 100) return true;
    report("PNG", 0);
    index = 0;
    active = Prepare;
    started = millis();
  } else {
    const uint32_t began = micros();
    const bool durable = !fsync(fd);
    const bool closed = !::close(fd);
    fd = -1;
    workSd += micros() - began;
    note(wallUs + micros() - began, workSd, 0);
    if (!durable || !closed) { stop(); return false; }
    if (++index == 2) {
      report("RGB-prepare", 0);
      Serial.printf("[ANIM] RGB prepMs=%lu payload/frame=%u diskBytes=%u\n", (unsigned long)(millis() - started),
                    RGB_BYTES, unsigned(2 * (sizeof(header) + RGB_BYTES)));
      active = Rgb;
      index = 0;
    }
  }
  return true;
}

int rgbStep(TFT_eSPI &lcd, int top) {
  const unsigned bytes = BLOCKS[group];
  if (fd < 0) {
    frameStarted = micros();
    if (!block) block.reset(new (std::nothrow) uint16_t[bytes / 2]);
    if (!block) return -1;
    char name[48]; path(name, 2 + (index & 1));
    fd = ::open(name, O_RDONLY);
    Header saved{};
    struct stat st{};
    header.stamp = frame();
    if (fd < 0 || fstat(fd, &st) || st.st_size != sizeof(header) + RGB_BYTES ||
        ::read(fd, &saved, sizeof(saved)) != sizeof(saved) || memcmp(&saved, &header, sizeof(saved))) return -1;
    offset = 0;
    workSd = micros() - frameStarted;
    workTft = 0;
  }
  const auto budget = micros();
  do {
    const unsigned count = min(bytes, RGB_BYTES - offset);
    uint32_t began = micros();
    if (::read(fd, block.get(), count) != static_cast<ssize_t>(count)) return -1;
    workSd += micros() - began;
    began = micros();
    pushPixels(lcd, top, offset / 2, count / 2, block.get());
    workTft += micros() - began;
    offset += count;
  } while (offset < RGB_BYTES && micros() - budget < 20000U);
  if (offset != RGB_BYTES) return 0;
  const bool closed = !::close(fd);
  fd = -1;
  return closed ? 1 : -1;
}

void endRgbFrame() {
  note(micros() - frameStarted, workSd, workTft);
  if (++index < 25) return;
  report("RGB", BLOCKS[group]);
  block.reset();
  index = 0;
  if (++group == 4) {
    Serial.println("[ANIM] done PNG=100 RGB=100 source=synthetic-SD");
    stop();
  }
}
}
}
#endif
