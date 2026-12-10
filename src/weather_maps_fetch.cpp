#include "weather_maps_fetch.h"

#if defined(WEATHER_MAPS_STAGE1)
#include "weather_map_settings.h"
#include "hardware_diagnostics.h"
#include "map_diagnostic_ca.h"
#include "settings.h"
#include "util.h"
#include "weather_map_http_policy.h"
#if defined(WEATHER_MAPS_STORMS)
#include "weather_storm_feed.h"
#endif
#include <HTTPClient.h>
#include <JsonStreamingParser.h>
#include <WiFiClientSecure.h>
#include <fcntl.h>
#include <memory>
#include <unistd.h>

namespace WeatherMaps {
namespace {
constexpr char CLOUD_TILE[] = "tile.openweathermap.org";
constexpr RadarSource RAIN = RadarSource::RainViewer, LIBRE = RadarSource::LibreWxr;
constexpr size_t RAM_TILE = 32 * 1024;
constexpr uint32_t CLOUD_BUCKET = 900, RADAR_TTL = 7200;
#if defined(WEATHER_MAPS_ANIMATION)
uint32_t retryAfter[3]{};
RadarSource catalogSource = RAIN;
unsigned retryIndex(const View &view) {
  return view.layer != Layer::Radar ? 0 : view.source == LIBRE ? 2 : 1;
}
constexpr size_t REQUEST_PATH = 300;
#else
constexpr size_t REQUEST_PATH = 120;
#endif

class VerifiedClient final : public WiFiClientSecure {
public:
  unsigned connections = 0;
  uint32_t lastTls = 0;
  ~VerifiedClient() { stop(); }
  void stop() override {
    // Arduino-ESP32 2.0.9 clears the socket to zero when freeing the TLS context.
    if (sslclient->socket == 0) sslclient->socket = -1;
    WiFiClientSecure::stop();
    sslclient->socket = -1;
    _connected = false;
  }
  int connect(const char *host, uint16_t port, int32_t) override {
    IPAddress ip;
#if defined(WEATHER_MAPS_STORMS)
    if (!strcmp(host, STORM_HOST)) Serial.println("[STORM] starting DNS/TLS");
#endif
    uint32_t started = millis();
    const bool resolved = WiFi.hostByName(host, ip) == 1;
    const uint32_t dns = millis() - started;
    if (!resolved) { Serial.printf("[MAP] DNS failed host=%s ms=%lu\n", host, (unsigned long)dns); return 0; }
#if defined(WEATHER_MAPS_BENCH)
    if (!connections) {
      WiFiClient probe;
      started = millis();
      const bool tcp = probe.connect(ip, port, 3500) == 1;
      Serial.printf("[MAP] tcp host=%s ms=%lu ok=%d\n", host, (unsigned long)(millis() - started), tcp);
      probe.stop();
      if (!tcp) return 0;
    }
#endif
    setTimeout(4);
    started = millis();
    ++connections;
    const int ok = WiFiClientSecure::connect(ip, port, host, MAP_DIAG_ROOT_CA, nullptr, nullptr);
    lastTls = millis() - started;
    char error[12];
    Serial.printf("[MAP] connect host=%s dnsMs=%lu tcpTlsMs=%lu verified=%d sslCode=%d\n",
                  host, (unsigned long)dns, (unsigned long)lastTls, ok == 1, ok == 1 ? 0 : lastError(error, sizeof(error)));
#if defined(WEATHER_MAPS_LIBRE)
    if (ok == 1 && strcmp(host, radarProvider(LIBRE).api) == 0) diagnosticsPrintMemory("maps", "libre-tls", lastTls);
#endif
#if defined(WEATHER_MAPS_STORMS)
    if (ok == 1 && !strcmp(host, STORM_HOST)) diagnosticsPrintMemory("storm", "tls", lastTls);
#endif
    return ok;
  }
};

class Request {
public:
  Request(const char *host, bool keep) : host_(host) {
    tls_.setCACert(MAP_DIAG_ROOT_CA);
    tls_.setHandshakeTimeout(16);
    http_.setConnectTimeout(4000);
    http_.setTimeout(5000);
    http_.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
    http_.setReuse(keep);
    http_.setUserAgent("ESP32-weather-station/1 (weather maps)");
  }
  ~Request() { http_.end(); tls_.stop(); }
  int start(const char *path) {
    if (!started_) {
      if (!http_.begin(tls_, host_, 443, path, true)) return -1;
      const char *names[] = {"Cache-Control", "Age"
#if defined(WEATHER_MAPS_ANIMATION)
                            , "Retry-After"
#endif
#if defined(WEATHER_MAPS_LIBRE)
                            , "X-Frame-Timestamp"
#endif
      };
      http_.collectHeaders(names, sizeof(names) / sizeof(*names));
      started_ = true;
    } else if (!http_.setURL(path)) return -1;
    const unsigned before = tls_.connections;
    const uint32_t began = millis();
    const int code = http_.GET();
    const uint32_t elapsed = millis() - began;
    const bool fresh = tls_.connections != before;
    Serial.printf("[MAP] GET host=%s http=%d newTls=%d headerMs=%lu\n", host_, code, fresh,
                  (unsigned long)(elapsed - min(elapsed, fresh ? tls_.lastTls : 0U)));
    if (code != 200) {
      if (code < 0 || code >= 500) ++transportErrors_;
#if defined(WEATHER_MAPS_BENCH)
      Serial.printf("[MAP] close host=%s reason=http:%d\n", host_, code);
#endif
      tls_.stop();
    }
    return code;
  }
  int length() { return http_.getSize(); }
  unsigned connections() const { return tls_.connections; }
#if defined(WEATHER_MAPS_LIBRE)
  uint32_t resolvedFrame() { return http_.header("X-Frame-Timestamp").toInt(); }
#endif
#if defined(WEATHER_MAPS_ANIMATION)
  uint32_t retryDelay(uint32_t now) {
    const String header = http_.header("Retry-After");
    const char *p = header.c_str();
    char *end;
    const unsigned long seconds = strtoul(p, &end, 10);
    if (end != p && !*end) return max(60UL, seconds);
    int day, year, hour, minute, second;
    char month[4];
    if (siscanf(p, "%*3s, %d %3s %d %d:%d:%d GMT", &day, month, &year, &hour, &minute, &second) == 6) {
      constexpr char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
      const char *m = strstr(months, month);
      if (m && (m - months) % 3 == 0 && year >= 1970 && year <= 2099 &&
          day >= 1 && day <= 31 && hour >= 0 && hour <= 23 && minute >= 0 && minute <= 59 && second >= 0 && second <= 60) {
        const unsigned mon = (m - months) / 3 + 1;
        year -= mon <= 2;
        const int era = year / 400, yy = year - era * 400;
        const auto days = era * 146097 + yy * 365 + yy / 4 - yy / 100 + (153 * (mon > 2 ? mon - 3 : mon + 9) + 2) / 5 + day - 1 - 719468;
        const uint32_t date = uint64_t(days) * 86400 + hour * 3600 + minute * 60 + second;
        if (date > now) return max(uint32_t(60), date - now);
      }
    }
    return 60;
  }
#endif
  bool canRetry() const { return transportErrors_ < 2; }
#if defined(WEATHER_MAPS_NOWCAST)
  void nextBatch() { transportErrors_ = 0; }
#endif
  void closeSocket() { tls_.stop(); }
  int transfer(Stream &sink) {
    const uint32_t began = millis();
    const int count = http_.writeToStream(&sink);
    Serial.printf("[MAP] body host=%s bytes=%d ms=%lu\n", host_, count, (unsigned long)(millis() - began));
    if (count < 0) { ++transportErrors_; tls_.stop(); }
    return count;
  }
  uint32_t expiry(uint32_t now, uint32_t maxTtl) {
    String control = http_.header("Cache-Control");
    control.toLowerCase();
    if (control.indexOf("no-store") >= 0 || control.indexOf("no-cache") >= 0 ||
        control.indexOf("private") >= 0) return 0;
    const int start = control.indexOf("max-age=");
    if (start >= 0) {
      const unsigned long maxAge = strtoul(control.c_str() + start + 8, nullptr, 10);
      const unsigned long age = http_.header("Age").toInt();
      if (age >= maxAge) return 0;
      maxTtl = min(maxTtl, uint32_t(maxAge - age));
    }
    return now + maxTtl;
  }
private:
  const char *host_;
  VerifiedClient tls_;
  HTTPClient http_;
  bool started_ = false;
  uint8_t transportErrors_ = 0;
};

class ManifestBuffer final : public Stream {
public:
  static constexpr size_t CAPACITY = 8192;
  std::unique_ptr<uint8_t[]> bytes{new (std::nothrow) uint8_t[CAPACITY]};
  size_t count = 0;
  size_t write(uint8_t b) override { return write(&b, 1); }
  size_t write(const uint8_t *src, size_t len) override {
    if (!bytes || len > CAPACITY - count) return 0;
    memcpy(bytes.get() + count, src, len);
    count += len;
    return len;
  }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  void flush() override {}
};

class RadarFeed final : public JsonListener {
public:
  String host, path;
  uint32_t time = 0;
  bool finished = false;
#if defined(WEATHER_MAPS_ANIMATION)
  struct Catalog {
    RadarTimes times;
    String routes[RADAR_HISTORY_MAX];
#if defined(WEATHER_MAPS_NOWCAST)
    uint32_t edition = 0;
    uint32_t forecasts[RADAR_FORECAST_MAX]{};
    String forecastRoutes[RADAR_FORECAST_MAX];
    uint8_t forecastCount = 0;

    void addForecast(uint32_t valid, const String &route) {
      if (!valid) return;
      unsigned at = 0;
      while (at < forecastCount && forecasts[at] < valid) ++at;
      if (at == RADAR_FORECAST_MAX || (at < forecastCount && forecasts[at] == valid)) return;
      if (forecastCount < RADAR_FORECAST_MAX) ++forecastCount;
      for (unsigned i = forecastCount - 1; i > at; --i) {
        forecasts[i] = forecasts[i - 1];
        forecastRoutes[i] = std::move(forecastRoutes[i - 1]);
      }
      forecasts[at] = valid;
      forecastRoutes[at] = route;
    }
#endif

    void add(uint32_t time, const String &route) {
      const bool full = times.count == RADAR_HISTORY_MAX;
      const int at = times.insert(time);
      if (at < 0) return;
      if (full) for (int i = 0; i < at; ++i) routes[i] = std::move(routes[i + 1]);
      else for (int i = times.count - 1; i > at; --i) routes[i] = std::move(routes[i - 1]);
      routes[at] = route;
    }
  };
  Catalog *catalog = nullptr;
  uint32_t now = 0;
#endif
  void whitespace(char) override {}
  void startDocument() override {}
  void endDocument() override { finished = true; }
  void key(String k) override { key_ = k; }
  void startObject() override {
    if (depth_ == 1 && key_ == "radar") radar_ = true;
    if (series_ && depth_ == 3) { frame_ = 0; route_ = ""; }
    ++depth_;
  }
  void endObject() override {
    if (series_ && depth_ == 4 && route_.length()) {
#if defined(WEATHER_MAPS_ANIMATION)
      if (series_ == 1 && radarTimeValid(frame_, now) && radarPathValid(route_.c_str())) {
        if (catalog) catalog->add(frame_, route_);
        if (frame_ > time) { time = frame_; path = route_; }
      }
#if defined(WEATHER_MAPS_NOWCAST)
      if (series_ == 2 && catalog && frame_ > now && radarPathValid(route_.c_str()))
        catalog->addForecast(frame_, route_);
#endif
#else
      if (frame_ > time) { time = frame_; path = route_; }
#endif
    }
    if (depth_ == 2) radar_ = false;
    --depth_;
  }
  void startArray() override {
    if (radar_ && depth_ == 2) {
      if (key_ == "past") series_ = 1;
#if defined(WEATHER_MAPS_NOWCAST)
      if (key_ == "nowcast") series_ = 2;
#endif
    }
    ++depth_;
  }
  void endArray() override { if (depth_ == 3) series_ = 0; --depth_; }
  void value(String v) override {
    if (depth_ == 1 && key_ == "host") host = v;
#if defined(WEATHER_MAPS_NOWCAST)
    if (depth_ == 1 && key_ == "generated" && catalog) catalog->edition = strtoul(v.c_str(), nullptr, 10);
#endif
    if (!series_ || depth_ != 4) return;
    if (key_ == "time") frame_ = strtoul(v.c_str(), nullptr, 10);
    if (key_ == "path") route_ = v;
  }
private:
  int depth_ = 0;
  bool radar_ = false;
  uint8_t series_ = 0;
  uint32_t frame_ = 0;
  String key_, route_;
};

#if defined(WEATHER_MAPS_ANIMATION)
RadarFeed::Catalog catalog;
uint32_t catalogAt = 0;

void selectCatalog(RadarSource source) {
  if (catalogSource == source) return;
  catalog = {};
  catalogAt = 0;
  catalogSource = source;
}

bool radarManifest(uint32_t now, RadarFeed &feed, uint16_t &failure, uint32_t &retryDelay, RadarSource source = RAIN) {
  RadarFeed::Catalog incoming;
  feed.catalog = &incoming;
  feed.now = now;
#else
bool radarManifest(uint32_t now, RadarFeed &feed, uint16_t &failure) {
  constexpr auto source = RAIN;
#endif
  const auto &provider = radarProvider(source);
#if defined(WEATHER_MAPS_BENCH)
  const uint32_t began = millis();
#endif
  ManifestBuffer data;
  if (!data.bytes) return false;
  {
    Request request(provider.api, false);
    const int code = request.start("/public/weather-maps.json");
    if (terminalHttp(code)) failure = code;
#if defined(WEATHER_MAPS_ANIMATION)
    if (code == 429) retryDelay = request.retryDelay(now);
#endif
    if (code != 200 || request.length() > int(data.CAPACITY) ||
        request.transfer(data) <= 0) return false;
  }
  JsonStreamingParser parser;
  parser.setListener(&feed);
  for (size_t i = 0; i < data.count; ++i) parser.parse(data.bytes[i]);
#if defined(WEATHER_MAPS_ANIMATION)
  feed.catalog = nullptr;
  if (!feed.finished || !feed.host.startsWith("https://") || strcmp(feed.host.c_str() + 8, provider.tiles) ||
      !incoming.times.count || !feed.path.length()) return false;
  const auto newest = incoming.times.items[incoming.times.count - 1];
#if defined(WEATHER_MAPS_NOWCAST)
  if (source != LIBRE || incoming.edition < newest || uint64_t(incoming.edition) > uint64_t(now) + 300 ||
      (catalog.edition && incoming.edition < catalog.edition)) incoming.forecastCount = 0;
#endif
  const auto previous = catalog.times.count ? catalog.times.items[catalog.times.count - 1] : 0;
  catalog = std::move(incoming);
  catalogAt = now;
  Serial.printf("[MAP] radar catalog=%u oldest=%lu newest=%lu new=%u now=%lu provider=%s\n", catalog.times.count,
                (unsigned long)catalog.times.items[0], (unsigned long)newest, newest > previous, (unsigned long)now, provider.name);
#if defined(WEATHER_MAPS_NOWCAST)
  if (source == LIBRE) Serial.printf("[MAP] forecast catalog=%u ref=%lu snapshot=%lu issue=unavailable\n",
                                    catalog.forecastCount, (unsigned long)newest, (unsigned long)catalog.edition);
#endif
#else
  if (!feed.finished || feed.host != "https://tilecache.rainviewer.com" || !feed.path.startsWith("/v2/radar/") ||
      feed.path.length() < 11 || feed.path.length() > 70 || feed.time > now + 300 ||
      uint64_t(feed.time) + RADAR_TTL <= now) return false;
  for (size_t i = 10; i < feed.path.length(); ++i) {
    const char c = feed.path[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c == '_' || c == '-')) return false;
  }
#endif
#if defined(WEATHER_MAPS_BENCH)
  Serial.printf("[MAP] manifestMs=%lu bytes=%u\n", (unsigned long)(millis() - began), unsigned(data.count));
#endif
  return true;
}

void endpoint(char (&path)[REQUEST_PATH], const TileKey &key, const String &radarPath) {
  if (key.layer == Layer::Radar) {
    snprintf(path, sizeof(path), "%s/256/%u/%u/%u/%u/%u_%u.png", radarPath.c_str(), key.z, key.x, key.y,
             key.palette, key.style & 1, (key.style >> 1) & 1);
  } else {
    snprintf(path, sizeof(path), "/map/clouds_new/%u/%u/%u.png?appid=%s", key.z, key.x, key.y,
             OPEN_WEATHER_MAP_API_KEY.c_str());
  }
}

bool download(Request &request, Fetch &job, const TileKey &key, const String &radarPath, uint32_t now,
              bool allowRam) {
  char path[REQUEST_PATH];
  endpoint(path, key, radarPath);
  const int code = request.start(path);
  const int length = request.length();
  if (code != 200 || length > int(MAX_TILE_BYTES)) {
    if (terminalHttp(code)) { job.httpStatus = code; job.cancel.store(true); }
#if defined(WEATHER_MAPS_ANIMATION)
    if (code == 429) job.retryDelay = request.retryDelay(now);
#endif
    request.closeSocket();
    return false;
  }
#if defined(WEATHER_MAPS_LIBRE)
  if (key.source == LIBRE && request.resolvedFrame() != key.frame) {
    Serial.println("[MAP] rejected=tile-timestamp");
    request.closeSocket();
    return false;
  }
#endif
  const uint32_t ttl = key.layer == Layer::Radar ? radarProvider(key.source).maxAge : CLOUD_BUCKET;
  const uint32_t expiry = min(request.expiry(now, ttl), key.frame +
#if defined(WEATHER_MAPS_NOWCAST)
                              (key.edition ? 0 : ttl)
#else
                              ttl
#endif
                              );
  if (job.sd && expiry > now) {
    char tmp[75];
    tilePath(key, tmp, true);
    const int fd = open(tmp, O_CREAT | O_EXCL | O_RDWR, 0600);
    if (fd >= 0) {
      const uint32_t blank[3] = {};
      const bool began = write(fd, blank, sizeof(blank)) == sizeof(blank);
      TileSink sink(fd, nullptr, MAX_TILE_BYTES);
      const int read = began ? request.transfer(sink) : -1;
      if (read > 0 && size_t(read) == sink.size() && !job.cancel) {
#if defined(WEATHER_MAPS_BENCH)
        const uint32_t began = micros();
#endif
        const bool ok = commitTile(key, fd, sink, expiry);
#if defined(WEATHER_MAPS_BENCH)
        Serial.printf("[MAP] SD writeUs=%lu commitUs=%lu ok=%d\n", (unsigned long)sink.sdWriteUs,
                      (unsigned long)(micros() - began), ok);
#endif
        return ok;
      }
      close(fd);
      unlink(tmp);
      request.closeSocket();
      return false;
    }
  }
  if (!allowRam || job.ram || length > int(RAM_TILE) ||
      diagnosticMemory().largestInternal < RAM_TILE || diagnosticMemory().free < RAM_TILE + 65536U) {
    request.closeSocket();
    return false;
  }
  std::unique_ptr<uint8_t[]> data(new (std::nothrow) uint8_t[RAM_TILE]);
  if (!data) { request.closeSocket(); return false; }
  TileSink sink(-1, data.get(), RAM_TILE);
  const int read = request.transfer(sink);
  if (read <= 0 || size_t(read) != sink.size() || !sink.complete()) return false;
  job.ramKey = key;
  job.ram = data.release();
  job.ramSize = sink.size();
#if defined(WEATHER_MAPS_ANIMATION)
  job.ramUntil = expiry > now ? expiry : now + 30;
#endif
  return true;
}
}

TileKey viewKey(const View &view, uint32_t frame
#if defined(WEATHER_MAPS_NOWCAST)
                , uint32_t edition
#endif
) {
  return {view.layer, frame, uint16_t(view.x / 256), uint16_t(view.y / 256), view.z,
          uint8_t(view.layer == Layer::Radar ? radarProvider(view.source).palette : 0), 0,
          view.layer == Layer::Radar ? view.source : RAIN
#if defined(WEATHER_MAPS_NOWCAST)
          , edition
#endif
          };
}

namespace {
class TileWindow {
public:
  explicit TileWindow(const View &view) : first(viewKey(view, 0)),
      stopX((view.x + MAP_WIDTH - 1) / 256), stopY((view.y + MAP_HEIGHT - 1) / 256),
      columns(stopX - first.x + 1), total(columns * (stopY - first.y + 1)),
      center(((view.y + MAP_HEIGHT / 2) / 256 - first.y) * columns + (view.x + MAP_WIDTH / 2) / 256 - first.x) {}

  TileKey at(uint8_t order, uint32_t frame
#if defined(WEATHER_MAPS_NOWCAST)
             , uint32_t edition = 0
#endif
  ) const {
    const uint8_t index = !order ? center : order <= center ? order - 1 : order;
    auto tile = first;
    tile.x += index % columns;
    tile.y += index / columns;
    tile.frame = frame;
#if defined(WEATHER_MAPS_NOWCAST)
    tile.edition = edition;
#endif
    return tile;
  }

  const TileKey first;
  const uint8_t stopX, stopY, columns, total, center;
};
}

void fetchViewport(Fetch &job) {
  const auto started = millis();
  const uint32_t now = hasValidTime() ? uint32_t(time(nullptr)) : 0;
  const bool radar = job.view.layer == Layer::Radar;
#if defined(WEATHER_MAPS_ANIMATION)
  if (radar && !now) return;  // Without a clock, retention cannot be verified.
#endif
#if !defined(WEATHER_MAPS_ANIMATION)
  static uint32_t retryAfter[2]{};
  auto &retry = retryAfter[radar];
#else
  auto &retry = retryAfter[retryIndex(job.view)];
#endif
  bool online = now && WiFi.status() == WL_CONNECTED;
#if defined(WEATHER_MAPS_BENCH)
  online = online && !job.cacheOnly;
  unsigned hits = 0, downloaded = 0;
#endif
  if (online && now < retry) { job.httpStatus = 429; online = false; }
  std::unique_ptr<uint8_t[]> io(new (std::nothrow) uint8_t[IO_BYTES]);
  job.sd = io && mountCache() && maintainCache(now);
  if (!job.sd) unmountCache();
  const TileWindow view(job.view);
  job.total = view.total;
  const uint32_t cached = job.sd ? latestCachedFrame(view.first, view.stopX, view.stopY, now) : 0;
  RadarFeed feed;
#if defined(WEATHER_MAPS_ANIMATION)
  bool mayDownload = online;
  if (radar) {
    selectCatalog(job.view.source);
    if (online && !job.cancel && (job.force || !catalogAt || now - catalogAt >= 120))
      radarManifest(now, feed, job.httpStatus, job.retryDelay, job.view.source);
    if (online && !job.httpStatus && catalog.times.count) {
      const auto i = catalog.times.count - 1;
      if (radarTimeValid(catalog.times.items[i], now)) {
        feed.time = catalog.times.items[i];
        feed.path = catalog.routes[i];
      }
    }
    mayDownload = online && feed.path.length();
    job.frame = mayDownload ? feed.time : cached;
  } else {
    mayDownload = online && OPEN_WEATHER_MAP_API_KEY.length() == 32;
    job.frame = mayDownload ? now / CLOUD_BUCKET * CLOUD_BUCKET : cached;
  }
#else
  // Avoid repeated manifest calls for a recent, already cached observation during pan/zoom.
  static uint32_t manifestAt = 0, radarFrame = 0;
  static char radarRoute[72]{};
  bool mayDownload = online;
  if (radar) {
    if (online && !job.force && radarFrame && now >= manifestAt && now - manifestAt < 120) feed.path = radarRoute;
    else if (online && !job.cancel && radarManifest(now, feed, job.httpStatus)) {
      manifestAt = now;
      radarFrame = feed.time;
      snprintf(radarRoute, sizeof(radarRoute), "%s", feed.path.c_str());
    }
    mayDownload = online && feed.path.length() > 0;
    job.frame = mayDownload ? radarFrame : cached;
  } else {
    mayDownload = online && OPEN_WEATHER_MAP_API_KEY.length() == 32;
    job.frame = mayDownload ? now / CLOUD_BUCKET * CLOUD_BUCKET : cached;
  }
#endif
  if (job.frame && !job.cancel) {
    // Same host for the entire viewport. Worker scope ends before ownership moves to UI.
    Request request(radar ? radarProvider(job.view.source).tiles : CLOUD_TILE, true);
    for (uint8_t i = 0; i < view.total && !job.cancel; ++i) {
      const auto item = view.at(i, job.frame);
      const bool center = !i;
      bool available = job.sd && verifyTile(item, io.get(), now);
      if (available) {
#if defined(WEATHER_MAPS_BENCH)
        ++hits;
#endif
#if !defined(WEATHER_MAPS_ANIMATION) || defined(WEATHER_MAPS_BENCH)
        Serial.printf("[MAP] cache hit z=%u x=%u y=%u\n", item.z, item.x, item.y);
#endif
      } else if (mayDownload && request.canRetry() && (job.sd || center) &&
                 download(request, job, item, feed.path, now, center)) {
        available = (job.ram && job.ramKey.x == item.x && job.ramKey.y == item.y) || (job.sd && verifyTile(item, io.get(), now));
#if defined(WEATHER_MAPS_BENCH)
        downloaded += available;
#endif
        if (!available) Serial.printf("[MAP] SD validation failed z=%u x=%u y=%u\n", item.z, item.x, item.y);
      }
      if (available) {
        ++job.readyTiles;
      }
      ++job.progress;
      delay(1);
    }
#if defined(WEATHER_MAPS_BENCH)
    Serial.printf("[MAP] transfer summary: tls=%u cache=%u downloaded=%u cacheOnly=%d\n",
                  request.connections(), hits, downloaded, job.cacheOnly);
#endif
  }
  if (job.sd && !job.readyTiles && cached && cached != job.frame) {
    job.frame = cached;
    for (uint8_t i = 0; i < view.total; ++i)
      if (verifyTile(view.at(i, cached), io.get(), now)) ++job.readyTiles;
  }
#if defined(WEATHER_MAPS_LIBRE)
  if (radar && job.readyTiles != view.total) {
    job.readyTiles = 0;
    if (job.sd && !job.cancel) {
      const auto frames = cachedRadarTimes(view.first, view.stopX, view.stopY, time(nullptr));
      for (int i = frames.count - 1; i >= 0 && !job.cancel; --i) {
        const auto frame = frames.items[i];
        if (frame == job.frame) continue;
        uint8_t j = 0;
        const uint32_t stamp = time(nullptr);
        while (j < view.total && verifyTile(view.at(j, frame), io.get(), stamp)) ++j;
        if (j == view.total) { job.frame = frame; job.readyTiles = j; break; }
      }
    }
  }
#endif
  if (job.sd) maintainCache(now);
  if (job.httpStatus == 429 && online) {
#if defined(WEATHER_MAPS_ANIMATION)
    retry = min(uint64_t(UINT32_MAX), uint64_t(now) + max(60U, job.retryDelay));
#else
    retry = now + 60;
#endif
  }
  job.elapsedMs = millis() - started;
  diagnosticsPrintMemory("maps", "tls-closed", job.elapsedMs);
}

#if defined(WEATHER_MAPS_STORMS)
void fetchStorms(Fetch &job) {
  static uint32_t day = 0, retryAt = 0;
  static unsigned locations = 0;
  job.storm = {};
  const uint32_t began = millis(), now = hasValidTime() ? uint32_t(time(nullptr)) : 0;
  if (!now || job.stormOffline || WiFi.status() != WL_CONNECTED || !stormSideValid(job.stormSide)) {
    Serial.println("[STORM] offline-or-clock");
    return;
  }
  if (!day || now - day >= 86400U) { day = now; locations = 0; }
  const unsigned total = job.stormSide * job.stormSide;
  if (now < retryAt || locations + total > 7680) { job.httpStatus = 429; return; }
  uint32_t parseUs = 0, freshUntil = now + STORM_FRESH_SECONDS;
  unsigned missing = 0, done = 0, attempts = 0;
  {
    Request request(STORM_HOST, true);
    for (unsigned offset = 0; offset < total && !job.cancel; offset += STORM_BATCH) {
      const unsigned count = min(STORM_BATCH, total - offset);
      char path[STORM_PATH_SIZE];
      if (!stormUrl(path, job.view, job.stormSide, offset, count)) break;
      Serial.printf("[STORM] request points=%u offset=%u stack=%u\n", count, offset,
                    unsigned(uxTaskGetStackHighWaterMark(nullptr)));
      delay(1);
      locations += count;  // A batched location still counts toward the API budget.
      ++attempts;
      const int code = request.start(path);
      if (code != 200) {
        if (code == 429) { retryAt = now + min(86400U, request.retryDelay(now)); job.httpStatus = code; }
        break;
      }
      freshUntil = min(freshUntil, request.expiry(now, STORM_FRESH_SECONDS));
      StormFeed sink(job, offset, count);
      const int read = request.transfer(sink);
      parseUs += sink.parseUs;
      if (read < 0 || !sink.complete()) break;
      done += sink.points;
      missing += sink.missing;
      job.progress = done;
    }
  }
  job.elapsedMs = millis() - began;
  if (!job.cancel && done == total && job.storm.firstHour <= now + 3600U &&
      uint64_t(job.storm.firstHour) + STORM_HOURS * 3600 > now) {
    job.storm.side = job.stormSide;
    job.storm.fetched = now;
    job.storm.freshUntil = freshUntil;
  }
  diagnosticsPrintMemory("storm", "tls-closed", job.elapsedMs);
  Serial.printf("[STORM] grid=%u points=%u/%u missing=%u requests=%u ms=%lu parseUs=%lu bytesGrid=%u ok=%u\n",
                job.stormSide, done, total, missing, attempts, (unsigned long)job.elapsedMs, (unsigned long)parseUs,
                unsigned(sizeof(job.storm)), job.storm.side != 0);
}
#endif

#if defined(WEATHER_MAPS_ANIMATION)
void fetchHistory(Fetch &job) {
  const uint32_t began = millis();
  const uint32_t now = hasValidTime() ? uint32_t(time(nullptr)) : 0;
  job.timeline = {};
#if defined(WEATHER_MAPS_NOWCAST)
  job.forecastBase = job.forecastEdition = 0;
#endif
#if !defined(WEATHER_MAPS_LIBRE_HISTORY)
  if (job.view.source == LIBRE) return;
#endif
  if (!now) return;
  std::unique_ptr<uint8_t[]> io(new (std::nothrow) uint8_t[IO_BYTES]);
  job.sd = io && mountCache() && maintainCache(now);
  if (!job.sd) { unmountCache(); return; }
  selectCatalog(job.view.source);
  auto &retry = retryAfter[retryIndex(job.view)];
  bool online = now >= retry && WiFi.status() == WL_CONNECTED;
  RadarFeed feed;
  if (online && !job.cancel && (!catalogAt || now - catalogAt >= 120))
    radarManifest(now, feed, job.httpStatus, job.retryDelay, job.view.source);
  online = online && !job.httpStatus;
  const TileWindow view(job.view);
  RadarTimes candidates = cachedRadarTimes(view.first, view.stopX, view.stopY, now);
  for (unsigned i = 0; i < catalog.times.count; ++i)
    if (radarTimeValid(catalog.times.items[i], now)) candidates.insert(catalog.times.items[i]);
    else Serial.printf("[MAP] frame=%lu rejected=retention-before\n", (unsigned long)catalog.times.items[i]);
  const int oldest = firstObservation(candidates.count, job.historyLimit);
#if defined(WEATHER_MAPS_NOWCAST)
  uint8_t futureFirst = 0;
  while (futureFirst < catalog.forecastCount && catalog.forecasts[futureFirst] <= now) ++futureFirst;
  const uint8_t futureEnd = min<unsigned>(catalog.forecastCount, futureFirst + job.forecastLimit);
  job.historyTotal = candidates.count - oldest + futureEnd - futureFirst;
#else
  job.historyTotal = candidates.count - oldest;
#endif
  unsigned hits = 0, downloaded = 0;
  {
    Request request(radarProvider(job.view.source).tiles, true);
#if defined(WEATHER_MAPS_FORECAST_FIRST)
    const auto observations = [&](int first, int last) {
    for (int i = first; i >= last && !job.cancel; --i) {
#else
    for (int i = candidates.count - 1; i >= oldest && !job.cancel; --i) {
#endif
      const auto frame = candidates.items[i];
      const String *route = nullptr;
      for (unsigned j = 0; j < catalog.times.count; ++j)
        if (catalog.times.items[j] == frame && catalog.routes[j].length()) route = &catalog.routes[j];
      unsigned ready = 0;
      uint32_t validUntil = frame + radarProvider(job.view.source).maxAge;
      const uint32_t frameNow = time(nullptr);
      if (!radarTimeValid(frame, frameNow)) {
        Serial.printf("[MAP] frame=%lu rejected=retention-before\n", (unsigned long)frame);
        ++job.progress;
        continue;
      }
      for (uint8_t j = 0; j < view.total && !job.cancel; ++j) {
        const auto key = view.at(j, frame);
        uint32_t expiry;
        if (verifyTile(key, io.get(), frameNow, &expiry)) ++hits;
        else if (online && route && request.canRetry() && download(request, job, key, *route, frameNow, false) &&
                 verifyTile(key, io.get(), frameNow, &expiry)) ++downloaded;
        else continue;
        validUntil = min(validUntil, expiry);
        ++ready;
        delay(1);
      }
      const uint32_t checkedAt = time(nullptr);
      const char *rejected = job.cancel ? "cancelled" : !radarTimeValid(frame, checkedAt) ? "retention-during" :
                             validUntil <= checkedAt ? "http-expiry-during" : ready == view.total ? nullptr :
                             !online ? "offline-incomplete" : !route ? "no-route" :
                             !request.canRetry() ? "transport-budget" : "incomplete";
      if (!rejected) job.timeline.insert(frame
#if defined(WEATHER_MAPS_NOWCAST)
                                        , validUntil
#endif
      );
      Serial.printf("[MAP] frame=%lu %s=%s tiles=%u/%u until=%lu now=%lu\n", (unsigned long)frame,
                    rejected ? "rejected" : "accepted", rejected ? rejected : "complete", ready, view.total,
                    (unsigned long)validUntil, (unsigned long)checkedAt);
      ++job.progress;
    }
#if defined(WEATHER_MAPS_FORECAST_FIRST)
    };
    const bool priority = job.view.source == LIBRE && online && futureFirst < futureEnd && candidates.count;
    const int newest = candidates.count - 1;
    observations(newest, priority ? newest : oldest);
    RadarTimes futureReady;
#endif
#if defined(WEATHER_MAPS_NOWCAST)
    // Future valid times can repeat after regeneration. Never look them up without a snapshot ID.
    if (online && (
#if defined(WEATHER_MAPS_FORECAST_FIRST)
                   priority ||
#endif
                   job.timeline.count) && catalog.times.count && futureFirst < futureEnd && !job.cancel) {
      const auto base = catalog.times.items[catalog.times.count - 1];
      // One bounded retry budget for each product, on the same connection when healthy.
#if !defined(WEATHER_MAPS_FORECAST_FIRST)
      request.nextBatch();
#endif
      for (unsigned i = futureFirst; i < futureEnd && !job.cancel; ++i) {
        const auto valid = catalog.forecasts[i], beganAt = uint32_t(time(nullptr));
        uint32_t until = valid;
        unsigned ready = 0;
        for (uint8_t j = 0; forecastTimeValid(valid, base, beganAt) && j < view.total && !job.cancel; ++j) {
          const auto key = view.at(j, valid, catalog.edition);
          uint32_t expiry;
          if (verifyTile(key, io.get(), beganAt, &expiry)) ++hits;
          else if (request.canRetry() && download(request, job, key, catalog.forecastRoutes[i], beganAt, false) &&
                   verifyTile(key, io.get(), beganAt, &expiry)) ++downloaded;
          else break;
          until = min(until, expiry);
          ++ready;
          delay(1);
        }
        const char *why = job.cancel ? "cancelled" : until <= uint32_t(time(nullptr)) ? "expired" :
                          !forecastTimeValid(valid, base, beganAt) ? "time" :
                          ready != view.total ? (request.canRetry() ? "incomplete" : "transport-budget") : nullptr;
        if (!why) {
          job.forecastBase = base;
          job.forecastEdition = catalog.edition;
#if defined(WEATHER_MAPS_FORECAST_FIRST)
          futureReady.append(valid, until);
#else
          job.timeline.append(valid, until);
#endif
        }
        Serial.printf("[MAP] forecast=%lu %s=%s tiles=%u/%u snapshot=%lu elapsedMs=%lu\n", (unsigned long)valid,
                      why ? "rejected" : "accepted", why ? why : "complete", ready, view.total, (unsigned long)catalog.edition,
                      (unsigned long)(millis() - began));
        ++job.progress;
      }
    }
#endif
#if defined(WEATHER_MAPS_FORECAST_FIRST)
    if (priority) {
      request.nextBatch();
      observations(newest - 1, oldest);
    }
    const uint32_t checkedAt = time(nullptr);
    for (unsigned i = 0; i < futureReady.count; ++i) {
      if (futureReady.expiry[i] > checkedAt) job.timeline.append(futureReady.items[i], futureReady.expiry[i]);
      else Serial.printf("[MAP] forecast=%lu rejected=expired-before-handoff\n", (unsigned long)futureReady.items[i]);
    }
#endif
    Serial.printf("[MAP] history cached=%u downloaded=%u tls=%u\n", hits, downloaded, request.connections());
  }
  maintainCache(time(nullptr));
  if (job.httpStatus == 429 && now >= retry)
    retry = min(uint64_t(UINT32_MAX), uint64_t(now) + max(60U, job.retryDelay));
  if (job.cancel && !job.httpStatus) job.timeline = {};
  job.elapsedMs = millis() - began;
  Serial.printf("[MAP] history complete=%u/%u ms=%lu http=%u\n", job.timeline.count, unsigned(job.historyTotal.load()),
                (unsigned long)job.elapsedMs, job.httpStatus);
}
#endif

#if defined(WEATHER_MAPS_BENCH)
void benchKeepAlive(const std::atomic<bool> &cancel) {
  static uint32_t previous = 0;
  const uint32_t now = hasValidTime() ? uint32_t(time(nullptr)) : 0;
  if (!now || WiFi.status() != WL_CONNECTED || (previous && now - previous < 60)) return;
  previous = now;
  RadarFeed feed;
  uint16_t failure = 0;
#if defined(WEATHER_MAPS_ANIMATION)
  uint32_t retryDelay = 0;
  if (!radarManifest(now, feed, failure, retryDelay)) return;
#else
  if (!radarManifest(now, feed, failure)) return;
#endif
  for (const bool keep : {true, false}) {
    Request request(radarProvider(RAIN).tiles, keep);
    const uint32_t start = millis();
    unsigned valid = 0;
    for (unsigned i = 0; i < 6 && !cancel; ++i) {
      const TileKey key{Layer::Radar, feed.time, uint16_t(70 + i % 3), uint16_t(41 + i / 3), 7, 2, 0};
      char path[REQUEST_PATH];
      endpoint(path, key, feed.path);
      TileSink sink(-1, nullptr, MAX_TILE_BYTES);
      const int status = request.start(path);
      if (status == 429 || status == 403) return;
      const int received = status == 200 ? request.transfer(sink) : -1;
      if (received > 0 && sink.complete()) ++valid;
      if (!keep || received <= 0) request.closeSocket();
      if (!request.canRetry()) break;
      delay(50);
    }
    Serial.printf("[MAP] keep=%d valid=%u/6 connections=%u totalMs=%lu\n", keep, valid,
                  request.connections(), (unsigned long)(millis() - start));
  }
}
#endif
}
#endif
