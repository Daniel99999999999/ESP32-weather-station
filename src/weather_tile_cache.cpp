#include "weather_tile_cache.h"

#if defined(WEATHER_MAPS_STAGE1)
#include "hardware_diagnostics.h"
#include <SD.h>
#include <SPI.h>
#include <dirent.h>
#include <errno.h>
#include <esp_rom_crc.h>
#include <fcntl.h>
#include <esp_timer.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

// PNGdec's zlib CRC32 has the same incremental convention as the ESP32 ROM API.
extern "C" unsigned long __wrap_crc32(unsigned long crc, const unsigned char *data, unsigned int length) {
  return data ? esp_rom_crc32_le(crc, data, length) : 0;
}

namespace WeatherMaps {
namespace {
constexpr char ROOT[] = "/wm-sd/WXMAPS1";
constexpr uint32_t MAGIC = 0x31584d57;  // WMX1, little-endian on ESP32.
constexpr uint32_t IHDR = 0x49484452, PLTE = 0x504c5445, IDAT = 0x49444154, IEND = 0x49454e44;
constexpr uint8_t SIG[] = {137, 80, 78, 71, 13, 10, 26, 10};
SPIClass sdBus(HSPI);
bool mounted = false;

uint32_t addCrc(uint32_t crc, uint8_t b) {
  crc ^= b;
  for (int i = 0; i < 8; ++i) crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320U : 0U);
  return crc;
}

bool cacheName(const char *name, TileKey &key, bool &temporary) {
  char provider, layer, suffix[5];
  unsigned frame, z, x, y, palette, style;
  const char *format = "%c-%c-%10u-%2u-%3u-%3u-%2u-%2u.%4s";
#if defined(WEATHER_MAPS_NOWCAST)
  unsigned edition = 0;
  const bool forecast = name[0] == 'F';
  if (forecast) {
    if (siscanf(name, "%c-%c-%10u-%2u-%3u-%3u-%2u-%2u-%10u.%4s",
               &provider, &layer, &frame, &z, &x, &y, &palette, &style, &edition, suffix) != 10 ||
        layer != 'R' || !edition) return false;
  } else
#endif
  if (siscanf(name, format, &provider, &layer, &frame, &z, &x, &y, &palette, &style, suffix) != 9) return false;
  if (layer == 'C' ? provider != 'O' : layer != 'R' || (provider != 'R'
#if defined(WEATHER_MAPS_LIBRE)
                                                        && provider != 'L'
#endif
#if defined(WEATHER_MAPS_NOWCAST)
                                                        && !forecast
#endif
                                                        )) return false;
  if (!frame || z < 5 || z > 7 || x >= (1U << z) || y >= (1U << z) || palette > 99 || style > 99) return false;
  temporary = strcmp(suffix, "part") == 0;
  if (!temporary && strcmp(suffix, "tile") != 0) return false;
  key = {layer == 'R' ? Layer::Radar : Layer::Clouds, frame, uint16_t(x), uint16_t(y),
         uint8_t(z), uint8_t(palette), uint8_t(style), provider != 'R' && layer == 'R' ? RadarSource::LibreWxr : RadarSource::RainViewer
#if defined(WEATHER_MAPS_NOWCAST)
         , edition
#endif
         };
  char canonical[75];
  tilePath(key, canonical, temporary);
  return strcmp(name, canonical + sizeof(ROOT)) == 0;
}

bool benchmarkPart(const char *name) {
  if (strlen(name) != 13 || name[0] != 'B' || strcmp(name + 8, ".part") != 0) return false;
  for (int i = 1; i < 8; ++i) {
    const char c = name[i];
    if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) return false;
  }
  return true;
}
}

bool PngCheck::feed(const uint8_t *bytes, size_t count) {
  while (count--) {
    const uint8_t b = *bytes++;
    if (done_) return false;
    switch (state_) {
      case 0:
        if (b != SIG[position_++]) return false;
        if (position_ == sizeof(SIG)) { state_ = 1; position_ = 0; }
        break;
      case 1:
        remaining_ = (remaining_ << 8) | b;
        if (++position_ == 4) {
          if (remaining_ > MAX_TILE_BYTES) return false;
          state_ = 2; position_ = 0; type_ = 0; crc_ = UINT32_MAX;
        }
        break;
      case 2:
        type_ = (type_ << 8) | b;
        crc_ = addCrc(crc_, b);
        if (++position_ != 4) break;
        if (!ihdrSeen_) {
          if (type_ != IHDR || remaining_ != sizeof(ihdr_)) return false;
        } else if (type_ == IHDR) return false;
        if (type_ == PLTE) {
          if (paletteSeen_ || imageSeen_ || !remaining_ || remaining_ > 768 || remaining_ % 3) return false;
          paletteSeen_ = true;
        } else if (type_ == IDAT) {
          if (indexed_ && !paletteSeen_) return false;
          imageSeen_ = true;
        } else if (type_ == IEND && (remaining_ || !imageSeen_)) return false;
        state_ = remaining_ ? 3 : 4; position_ = 0; expected_ = 0;
        break;
      case 3:
        if (type_ == IHDR) ihdr_[position_++] = b;
        crc_ = addCrc(crc_, b);
        if (!--remaining_) { state_ = 4; position_ = 0; }
        break;
      case 4:
        expected_ = (expected_ << 8) | b;
        if (++position_ != 4) break;
        if ((crc_ ^ UINT32_MAX) != expected_) return false;
        if (type_ == IHDR) {
          static const uint8_t size[] = {0, 0, 1, 0, 0, 0, 1, 0};
          if (memcmp(ihdr_, size, sizeof(size)) || ihdr_[10] || ihdr_[11] || ihdr_[12]) return false;
          indexed_ = ihdr_[9] == 3;
          const uint8_t depth = ihdr_[8];
          if (indexed_ ? (depth != 1 && depth != 2 && depth != 4 && depth != 8)
                       : (depth != 8 || (ihdr_[9] != 0 && ihdr_[9] != 2 && ihdr_[9] != 4 && ihdr_[9] != 6))) return false;
          ihdrSeen_ = true;
        }
        done_ = type_ == IEND;
        state_ = 1; position_ = 0; remaining_ = 0;
        break;
    }
  }
  return true;
}

TileSink::TileSink(int fd, uint8_t *ram, size_t limit)
    : fd_(fd), ram_(ram), limit_(limit), start_(millis()) {}

size_t TileSink::write(const uint8_t *bytes, size_t count) {
  if (failed_ || count > limit_ - length_ || millis() - start_ >= 15000 || !check_.feed(bytes, count)) {
    failed_ = true;
    return 0;
  }
  if (fd_ >= 0) {
#if defined(WEATHER_MAPS_BENCH)
    const uint32_t started = micros();
#endif
    const auto written = ::write(fd_, bytes, count);
#if defined(WEATHER_MAPS_BENCH)
    sdWriteUs += micros() - started;
#endif
    if (written != static_cast<ssize_t>(count)) { failed_ = true; return 0; }
  }
  if (ram_) memcpy(ram_ + length_, bytes, count);
  length_ += count;
  return count;
}

bool mountCache() {
  if (mounted) return true;
  sdBus.begin(18, 19, 23, 5);
  if (!SD.begin(5, sdBus, 10000000, "/wm-sd", 3, false)) { sdBus.end(); return false; }
  struct stat st{};
  mounted = (mkdir(ROOT, 0755) == 0 || (stat(ROOT, &st) == 0 && S_ISDIR(st.st_mode)));
  if (!mounted) { SD.end(); sdBus.end(); }
  return mounted;
}

void unmountCache() {
  if (mounted) { SD.end(); sdBus.end(); mounted = false; }
}

void tilePath(const TileKey &key, char (&path)[75], bool temporary) {
  const bool radar = key.layer == Layer::Radar;
#if defined(WEATHER_MAPS_NOWCAST)
  if (key.edition) {
    snprintf(path, sizeof(path), "%s/F-R-%010lu-%02u-%03u-%03u-%02u-%02u-%010lu.%s", ROOT,
             (unsigned long)key.frame, key.z, key.x, key.y, key.palette, key.style,
             (unsigned long)key.edition, temporary ? "part" : "tile");
    return;
  }
#endif
  snprintf(path, sizeof(path), "%s/%c-%c-%010lu-%02u-%03u-%03u-%02u-%02u.%s", ROOT,
           radar ? (key.source == RadarSource::LibreWxr ? 'L' : 'R') : 'O', radar ? 'R' : 'C', (unsigned long)key.frame,
           key.z, key.x, key.y, key.palette, key.style, temporary ? "part" : "tile");
}

int openTile(const TileKey &key, uint32_t &size, uint32_t *expiry) {
  char path[75];
  tilePath(key, path);
  const int fd = open(path, O_RDONLY);
  if (fd < 0) return -1;
  uint32_t header[3];
  struct stat st{};
  if (read(fd, header, sizeof(header)) != sizeof(header) || header[0] != MAGIC ||
      !header[1] || !header[2] || header[2] > MAX_TILE_BYTES || fstat(fd, &st) ||
      st.st_size != static_cast<off_t>(CACHE_HEADER + header[2])) { close(fd); return -1; }
  size = header[2];
  if (expiry) *expiry = header[1];
  return fd;
}

bool verifyTile(const TileKey &key, uint8_t *io, uint32_t now, uint32_t *validUntil) {
  uint32_t remaining, expiry;
  const int fd = openTile(key, remaining, &expiry);
  if (fd < 0) return false;
  PngCheck check;
  bool ok = expiry > now;
  while (ok && remaining) {
    const size_t count = min<size_t>(remaining, IO_BYTES);
    if (read(fd, io, count) != static_cast<ssize_t>(count) || !check.feed(io, count)) { ok = false; break; }
    remaining -= count;
  }
  close(fd);
  ok = ok && check.complete();
  if (ok && validUntil) *validUntil = expiry;
  return ok;
}

bool commitTile(const TileKey &key, int fd, const TileSink &sink, uint32_t expiry) {
  char temporary[75], target[75];
  tilePath(key, temporary, true);
  tilePath(key, target);
  const uint32_t header[] = {MAGIC, expiry, static_cast<uint32_t>(sink.size())};
  const bool flushed = sink.complete() && expiry && lseek(fd, 0, SEEK_SET) == 0 &&
                       write(fd, header, sizeof(header)) == sizeof(header) && fsync(fd) == 0;
  const bool closed = close(fd) == 0;
  if (flushed && closed) {
    // The target was not a valid cache hit. Do not remove it before the replacement is durable.
    if (rename(temporary, target) == 0) return true;
    if (unlink(target) == 0 && rename(temporary, target) == 0) return true;
  }
  unlink(temporary);
  return false;
}

bool maintainCache(uint32_t now, uint32_t limit) {
  limit = constrain(limit, 1024UL * 1024, 64UL * 1024 * 1024);
  for (;;) {
    DIR *dir = opendir(ROOT);
    if (!dir) return false;
    uint64_t bytes = 0;
    uint32_t oldest = UINT32_MAX;
    char oldestPath[75]{};
    unsigned visited = 0;
    while (dirent *entry = readdir(dir)) {
      if ((++visited % 16) == 0) delay(1);
      TileKey key{};
      bool part;
      if (benchmarkPart(entry->d_name)) {
        char path[40];
        snprintf(path, sizeof(path), "%s/%.13s", ROOT, entry->d_name);
        unlink(path);
        continue;
      }
      if (!cacheName(entry->d_name, key, part)) continue;
      char path[75];
      tilePath(key, path, part);
      if (part) { unlink(path); continue; }
      uint32_t size, expiry;
      const int fd = openTile(key, size, &expiry);
      if (fd >= 0) close(fd);
      if (fd < 0 || (now && expiry <= now)) { unlink(path); continue; }
      bytes += CACHE_HEADER + size;
      if (expiry < oldest) { oldest = expiry; strcpy(oldestPath, path); }
    }
    closedir(dir);
    if (bytes <= limit) return true;
    if (!oldestPath[0] || unlink(oldestPath) != 0) return false;
  }
}

uint32_t latestCachedFrame(const TileKey &sample, int xEnd, int yEnd, uint32_t now) {
  uint32_t latest = 0;
  DIR *dir = opendir(ROOT);
  if (!dir) return 0;
  while (dirent *entry = readdir(dir)) {
    TileKey key{};
    bool part;
    if (cacheName(entry->d_name, key, part) && !part && key.layer == sample.layer && key.source == sample.source &&
#if defined(WEATHER_MAPS_NOWCAST)
        key.edition == sample.edition &&
#endif
        key.z == sample.z && key.palette == sample.palette && key.style == sample.style &&
        key.x >= sample.x && key.x <= xEnd && key.y >= sample.y && key.y <= yEnd && key.frame > latest) {
      uint32_t size, expiry;
      const int fd = openTile(key, size, &expiry);
      if (fd >= 0) { close(fd); if (!now || expiry > now) latest = key.frame; }
    }
  }
  closedir(dir);
  return latest;
}

#if defined(WEATHER_MAPS_ANIMATION)
RadarTimes cachedRadarTimes(const TileKey &sample, int xEnd, int yEnd, uint32_t now) {
  RadarTimes frames;
  DIR *dir = opendir(ROOT);
  if (!dir) return frames;
  while (dirent *entry = readdir(dir)) {
    TileKey key{};
    bool part;
    if (cacheName(entry->d_name, key, part) && !part && key.layer == Layer::Radar && key.source == sample.source &&
#if defined(WEATHER_MAPS_NOWCAST)
        key.edition == sample.edition &&
#endif
        key.z == sample.z && key.palette == sample.palette && key.style == sample.style &&
        key.x >= sample.x && key.x <= xEnd && key.y >= sample.y && key.y <= yEnd && radarTimeValid(key.frame, now)) {
      frames.insert(key.frame);
    }
  }
  closedir(dir);
  return frames;
}
#endif

#if defined(WEATHER_MAPS_BENCH)
void benchSd4k() {
  diagnosticsPrintMemory("sd-4k", "before");
  if (!mountCache()) { Serial.println("[MAP] SD 4 KiB: mount failed"); return; }
  char path[64];
  snprintf(path, sizeof(path), "%s/B%07lX.part", ROOT, (unsigned long)(esp_random() & 0x0FFFFFFFU));
  const int fd = open(path, O_CREAT | O_EXCL | O_RDWR, 0600);
  if (fd < 0) { Serial.println("[MAP] SD 4 KiB: exclusive create failed"); return; }
  std::unique_ptr<uint8_t[]> io(new (std::nothrow) uint8_t[IO_BYTES]);
  diagnosticsPrintMemory("sd-4k", "allocated");
  uint64_t writeUs = 0, readUs = 0;
  unsigned writtenBlocks = 0, readingBlocks = 0;
  bool ok = bool(io);
  const char *failure = ok ? "none" : "allocation";
  const auto content = [](unsigned block, size_t i) { return uint8_t((block * 73U) ^ i ^ (i >> 8)); };
  for (unsigned block = 0; ok && block < 64; ++block) {
    for (size_t i = 0; i < IO_BYTES; ++i) io[i] = content(block, i);
    const uint64_t start = esp_timer_get_time();
    const int sent = write(fd, io.get(), IO_BYTES);
    writeUs += esp_timer_get_time() - start;
    ok = sent == IO_BYTES;
    if (ok) ++writtenBlocks;
    else { failure = "write"; Serial.printf("[MAP] SD write block=%u got=%d errno=%d\n", block, sent, errno); }
    delay(1);
  }
  const uint64_t flushStart = esp_timer_get_time();
  if (ok && fsync(fd) != 0) { ok = false; failure = "sync"; }
  if (ok && lseek(fd, 0, SEEK_SET) != 0) { ok = false; failure = "seek"; }
  writeUs += esp_timer_get_time() - flushStart;
  for (unsigned block = 0; ok && block < 64; ++block) {
    const uint64_t start = esp_timer_get_time();
    const int received = read(fd, io.get(), IO_BYTES);
    readUs += esp_timer_get_time() - start;
    ok = received == IO_BYTES;
    if (!ok) { failure = "read"; Serial.printf("[MAP] SD read block=%u got=%d errno=%d\n", block, received, errno); }
    else ++readingBlocks;
    for (size_t i = 0; ok && i < IO_BYTES; ++i) {
      if (io[i] == content(block, i)) continue;
      ok = false; failure = "integrity";
      Serial.printf("[MAP] SD mismatch block=%u offset=%u got=%u expected=%u\n", block, unsigned(i), io[i], content(block, i));
    }
    delay(1);
  }
  const bool closed = close(fd) == 0;
  const bool removed = unlink(path) == 0;
  if (ok && !closed) failure = "close";
  if (ok && closed && !removed) failure = "cleanup";
  Serial.printf("[MAP] SD buffer=%u writtenBlocks=%u readBlocks=%u writeKiBs=%lu readKiBs=%lu result=%s phase=%s\n",
                (unsigned)IO_BYTES, writtenBlocks, readingBlocks,
                (unsigned long)(writeUs ? writtenBlocks * 4000000ULL / writeUs : 0),
                (unsigned long)(readUs ? readingBlocks * 4000000ULL / readUs : 0), ok && closed && removed ? "PASS" : "FAIL", failure);
  io.reset();
  unmountCache();
  diagnosticsPrintMemory("sd-4k", "released");
}
#endif
}
#endif
