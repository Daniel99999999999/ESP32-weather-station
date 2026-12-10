#pragma once

#include "weather_maps_fetch.h"
#include <JsonStreamingParser.h>

namespace WeatherMaps {
constexpr char STORM_HOST[] = "api.open-meteo.com";
constexpr unsigned STORM_BATCH = 16, STORM_PATH_SIZE = 480;

class StormFeed final : public Stream, public JsonListener {
public:
  StormFeed(Fetch &job, unsigned offset, unsigned size) : job_(job), offset_(offset), size_(size) {
    parser_.setListener(this);
  }
  size_t write(uint8_t b) override { return write(&b, 1); }
  size_t write(const uint8_t *src, size_t count) override {
    if (job_.cancel || count > 16384U - received_) return 0;
    const uint32_t began = micros();
    for (size_t i = 0; i < count; ++i) parser_.parse(src[i]);
    parseUs += micros() - began;
    received_ += count;
    delay(1);
    return count;
  }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  void flush() override {}
  void whitespace(char) override {}
  void startDocument() override {}
  void endDocument() override { finished_ = true; }
  void key(String k) override {
    if (depth_ == 2) {
      hourly_ = k == "hourly";
      hasId_ = k == "location_id";
    }
    if (depth_ != 3 || !hourly_) return;
    constexpr const char *names[] = {"time", "cape", "convective_inhibition", "weather_code", "precipitation"};
    field_ = -1;
    for (int i = 0; i < 5; ++i) if (k == names[i]) field_ = i;
  }
  void startObject() override {
    if (depth_ == 1) {
      first_ = 0;
      hourly_ = hasId_ = malformedTime_ = false;
      for (auto &row : values_) for (auto &v : row) v = NAN;
    }
    ++depth_;
  }
  void endObject() override {
    if (depth_-- != 2) return;
    auto &grid = job_.storm;
    if (points >= size_ || !first_ || (grid.firstHour && first_ != grid.firstHour)) { bad_ = true; return; }
    grid.firstHour = first_;
    for (unsigned h = 0; h < STORM_HOURS; ++h) {
      const auto level = stormLevel(values_[0][h], values_[1][h], values_[2][h], values_[3][h]);
      grid.levels[h][offset_ + points] = malformedTime_ ? 0 : level;
      missing += !level || malformedTime_;
    }
    ++points;
  }
  void startArray() override { ++depth_; index_ = 0; }
  void endArray() override {
    if (depth_ == 4 && hourly_ && field_ == 0 && index_ != STORM_HOURS) malformedTime_ = true;
    --depth_;
  }
  void value(String v) override {
    if (depth_ == 2 && hasId_ && unsigned(v.toInt()) != points) bad_ = true;
    if (depth_ != 4 || !hourly_ || field_ < 0 || index_ >= STORM_HOURS) return;
    char *end;
    const auto *str = v.c_str();
    if (!field_) {
      const auto stamp = strtoul(str, &end, 10);
      if (end == str || *end || !stamp) malformedTime_ = true;
      if (!index_) first_ = stamp;
      else if (stamp != first_ + index_ * 3600U) malformedTime_ = true;
    } else {
      const auto f = strtof(str, &end);
      values_[field_ - 1][index_] = end != str && !*end ? f : NAN;
    }
    ++index_;
  }
  bool complete() const { return finished_ && !bad_ && points == size_; }
  unsigned points = 0, missing = 0;
  uint32_t parseUs = 0;
private:
  Fetch &job_;
  const unsigned offset_, size_;
  JsonStreamingParser parser_;
  float values_[4][STORM_HOURS]{};
  uint32_t first_ = 0;
  size_t received_ = 0;
  int depth_ = 0, field_ = -1;
  unsigned index_ = 0;
  bool hourly_ = false, hasId_ = false, malformedTime_ = false, bad_ = false, finished_ = false;
};

inline bool stormUrl(char (&path)[STORM_PATH_SIZE], const View &view, unsigned side, unsigned offset, unsigned count) {
  int used = snprintf(path, sizeof(path), "/v1/dwd-icon?models=icon_eu&forecast_hours=4&timeformat=unixtime"
                      "&hourly=cape,convective_inhibition,weather_code,precipitation&latitude=");
  for (unsigned axis = 0; axis < 2; ++axis) {
    if (axis) {
      if (used + 11 >= int(sizeof(path))) return false;
      used += snprintf(path + used, sizeof(path) - used, "&longitude=");
    }
    for (unsigned i = 0; i < count; ++i) {
      const unsigned cell = offset + i;
      int lat, lon;
      stormPoint(view.x + (2 * (cell % side) + 1) * MAP_WIDTH / (2 * side),
                 view.y + (2 * (cell / side) + 1) * MAP_HEIGHT / (2 * side), view.z, lat, lon);
      const int scaled = axis ? lon : lat, mag = abs(scaled);
      const int added = snprintf(path + used, sizeof(path) - used, "%s%s%d.%04d",
                                 i ? "," : "", scaled < 0 ? "-" : "", mag / 10000, mag % 10000);
      if (added < 0 || added >= int(sizeof(path)) - used) return false;
      used += added;
    }
  }
  return true;
}
}
