#pragma once

#if defined(WEATHER_MAPS_STAGE1)
#include <Arduino.h>
#include <Stream.h>
#include "weather_radar_provider.h"
#if defined(WEATHER_MAPS_ANIMATION)
#include "weather_radar_timeline.h"
#endif

namespace WeatherMaps {
enum class Layer : uint8_t { Clouds, Radar, Storms };
struct TileKey {
  Layer layer;
  uint32_t frame;
  uint16_t x, y;
  uint8_t z, palette, style;
  RadarSource source;
#if defined(WEATHER_MAPS_NOWCAST)
  uint32_t edition; // Nonzero only for forecasts; manifest snapshot, not an issue time.
#endif
};

constexpr size_t IO_BYTES = 4096;
constexpr uint32_t MAX_TILE_BYTES = 65536;
#ifndef WEATHER_MAP_CACHE_MIB
#define WEATHER_MAP_CACHE_MIB 32
#endif
static_assert(WEATHER_MAP_CACHE_MIB >= 1 && WEATHER_MAP_CACHE_MIB <= 64, "cache range is 1-64 MiB");
constexpr uint32_t CACHE_LIMIT = WEATHER_MAP_CACHE_MIB * 1024UL * 1024;
constexpr int CACHE_HEADER = 12;

// Validates the complete PNG incrementally, before publishing a cache file.
class PngCheck {
public:
  bool feed(const uint8_t *bytes, size_t count);
  bool complete() const { return done_; }
private:
  uint32_t remaining_ = 0, crc_ = 0, expected_ = 0, type_ = 0;
  uint8_t state_ = 0, position_ = 0, ihdr_[13]{};
  bool ihdrSeen_ = false, paletteSeen_ = false, indexed_ = false, imageSeen_ = false, done_ = false;
};

class TileSink final : public Stream {
public:
  TileSink(int fd, uint8_t *ram, size_t limit);
  size_t write(uint8_t b) override { return write(&b, 1); }
  size_t write(const uint8_t *bytes, size_t count) override;
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  void flush() override {}
  bool complete() const { return !failed_ && check_.complete(); }
  size_t size() const { return length_; }
#if defined(WEATHER_MAPS_BENCH)
  uint32_t sdWriteUs = 0;
#endif
private:
  PngCheck check_;
  int fd_;
  uint8_t *ram_;
  size_t limit_, length_ = 0;
  uint32_t start_;
  bool failed_ = false;
};

bool mountCache();
void unmountCache();
void tilePath(const TileKey &key, char (&path)[75], bool temporary = false);
int openTile(const TileKey &key, uint32_t &size, uint32_t *expiry = nullptr);
bool verifyTile(const TileKey &key, uint8_t *io, uint32_t now = 0, uint32_t *validUntil = nullptr);
bool commitTile(const TileKey &key, int fd, const TileSink &sink, uint32_t expiry);
bool maintainCache(uint32_t now, uint32_t limit = CACHE_LIMIT);
uint32_t latestCachedFrame(const TileKey &sample, int xEnd, int yEnd, uint32_t now);
#if defined(WEATHER_MAPS_ANIMATION)
RadarTimes cachedRadarTimes(const TileKey &sample, int xEnd, int yEnd, uint32_t now);
#endif
void benchSd4k();
}
#endif
