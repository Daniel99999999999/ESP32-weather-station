#include "weather_maps.h"

#if defined(WEATHER_MAPS_STAGE1)
#include "hardware_diagnostics.h"
#if defined(WEATHER_MAPS_BENCH)
#include "map_diag_png_fixtures.h"
#endif
#include "util.h"
#include "weather_maps_fetch.h"
#include "weather_animation_bench.h"
#include "weather_map_label_pixels.h"
#include "weather_map_settings.h"
#include "weather_png_pixels.h"
#include <esp_rom_crc.h>
#include <esp_timer.h>
#include <fcntl.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

namespace WeatherMaps {
namespace {
constexpr int MAP_TOP = 76, BAR = MAP_TOP + MAP_HEIGHT;
constexpr int STORM_STATUS_Y = BAR + 34, MAP_STATUS_Y = BAR + 39, RADAR_STATUS_Y = BAR + 64;
#if defined(WEATHER_MAPS_CONFIG)
constexpr uint16_t mapRgb565(uint32_t rgb) {
  return ((rgb & 0xf80000) >> 8) | ((rgb & 0x00fc00) >> 5) | ((rgb & 0x0000f8) >> 3);
}
// Match the graphite theme in tools/preview_weather_map_colors.py.
constexpr uint16_t LAND = mapRgb565(0x303731), WATER = mapRgb565(0x243d46),
                   BORDER = mapRgb565(0x8c9383), SHORE = mapRgb565(0x547176);
#else
constexpr uint16_t LAND = 0x2108, WATER = 0x098b, BORDER = 0x93ed, SHORE = 0x4e3b;
#endif
constexpr uint16_t ICE = 0xbf7f;
constexpr int Z_MAX = 7, Z_MIN = 5;
constexpr char COMMANDS[] = "Mapy: m=mapy c=chmury r=radar b=burze +/-=zoom w/a/s/d=przesun g=wycentruj f=odswiez 1/2/3=miasto x=wroc l=podklad"
#if defined(WEATHER_MAPS_BENCH)
    " k=TLS t=PNG-100 v=SD4 n=ekran-100 o=offline p=pakiet-SD"
#endif
#if defined(WEATHER_MAPS_ANIMATION)
    " P=odtwarzaj H=historia [/]=klatka S=szybkosc J=probe"
#endif
#if defined(WEATHER_MAPS_LIBRE)
    " e=zrodlo radaru"
#endif
#if defined(WEATHER_MAPS_STORMS)
    " 4/6/8=siatka u/i=godzina T=odrys-100 O=offline"
#endif
#if defined(WEATHER_MAPS_ANIM_BENCH)
    " B=benchmark A/B"
#endif
    ;

struct BaseLine { uint16_t x1, y1, x2, y2; uint8_t style, reserved; };
struct BasePlace { uint16_t x, y; const char *name; };
#include "weather_base_data.h"
#include "weather_map_font_data.h"

enum Phase : uint8_t { Idle, Net, Ready, Draw };
std::atomic<Phase> phase{Idle};
Fetch job;
View selected{};
Settings settings;
TFT_eSPI *lcd;
bool visible = false, remote = false, dirtyView = false, dirtyHeader = true;
bool manualRefresh = false;
bool localPreview = false, drawingBase = false;
#if defined(WEATHER_MAPS_BENCH)
char pendingTest = 0;
uint8_t stressLeft = 0, stressPass = 0;
bool offlineBench = false;
uint32_t rowBaseUs, blendUs, openUs, readUs, labelsUs;
uint16_t openPngFiles = 0;
#else
constexpr char pendingTest = 0;
#endif
uint32_t viewChanged = 0, lastRefresh = 0;
uint32_t displayedFrame = 0, frameDrawStart = 0;
uint32_t footerMinute = 0;
uint8_t displayedTiles = 0, totalTiles = 0, shownProgress = UINT8_MAX;
uint16_t viewHttpStatus = 0;
bool sdUsed = false, previewReady = false;
std::unique_ptr<PNG> decoder;
std::unique_ptr<BaseLine[]> geometry;
uint16_t geometryCount = 0;
bool geometryAvailable = false;
#if defined(WEATHER_MAPS_STORMS)
StormGrid storm;
View stormView{};
uint8_t stormHour = 0, stormReplays = 0;
const uint8_t *stormRowLevels = nullptr;
bool stormOffline = false, stormFetchPending = false, stormRedraw = false;
uint32_t stormNextFetch = 0;
constexpr uint16_t STORM_COLORS[] = {0x8410, 0x1987, 0x43a9, 0xbd67, 0xdc26, 0xca28};
constexpr int STORM_TITLE_X = 5, STORM_TITLE_Y = 4, STORM_TITLE_W = 161, STORM_TITLE_H = 21;

bool stormMatches() {
  return settings.get(Storms) && storm.side == settings.get(StormGridSize) &&
         stormView.x == selected.x && stormView.y == selected.y && stormView.z == selected.z;
}

uint32_t stormTime() {
  return stormMatches() ? storm.firstHour + uint32_t(stormHour) * 3600U : 0;
}
#endif
struct PlaceInk { const char *name; int16_t x, y, left; bool station; };
PlaceInk placeInk[sizeof(BASE_PLACES) / sizeof(*BASE_PLACES) + 1];
unsigned placeInkCount = 0;
int nextRow = 0, nextX = 0, nextY = 0;
uint64_t totalTftUs = 0, totalPngUs = 0;
#if defined(WEATHER_MAPS_ANIM_BENCH)
uint32_t geometryTag = 0;
#endif
#if defined(WEATHER_MAPS_ANIMATION)
RadarTimes animation;
bool playing = false, drawingAnimation = false, historyRequested = false;
uint8_t animationIndex = 0;
uint32_t requestedFrame = 0, nextFrameMs = 0, lastHistoryMs = 0;
uint32_t shownUntil = 0, renderUntil = 0;
#if defined(WEATHER_MAPS_NOWCAST)
uint32_t forecastBase = 0, forecastEdition = 0, displayedEdition = 0;

uint32_t editionFor(uint32_t frame) {
  return forecastBase && frame > forecastBase ? forecastEdition : 0;
}
#endif
bool profileFrame = false;
uint32_t playbackReadUs, playbackIoUs, playbackBaseUs, playbackAlphaUs, playbackDecodeUs;
uint8_t playbackFiles, playbackFilesPeak;

void resetAnimation() {
  playing = historyRequested = false;
  animation.count = 0;
  animationIndex = 0;
  requestedFrame = nextFrameMs = lastHistoryMs = 0;
#if defined(WEATHER_MAPS_NOWCAST)
  forecastBase = forecastEdition = 0;
#endif
}
#endif

void project(uint8_t city, int z, int &x, int &y) {
  x = STATION_PIXELS[city][z - Z_MIN][0];
  y = STATION_PIXELS[city][z - Z_MIN][1];
}

void clamp(View &v) {
  const int shift = Z_MAX - v.z;
  v.x = constrain(v.x, (15920 >> shift), (19060 >> shift) - MAP_WIDTH);
  v.y = constrain(v.y, (9420 >> shift), (12380 >> shift) - MAP_HEIGHT);
}

void center() {
  int x, y;
  project(selected.city, selected.z, x, y);
  selected.x = x - MAP_WIDTH / 2;
  selected.y = y - MAP_HEIGHT / 2;
  clamp(selected);
}

void markView() {
#if defined(WEATHER_MAPS_ANIMATION)
  resetAnimation();
  shownUntil = 0;
#if defined(WEATHER_MAPS_NOWCAST)
  displayedEdition = 0;
#endif
#endif
  dirtyView = dirtyHeader = true;
  previewReady = false;
  viewChanged = millis();
  displayedFrame = 0; displayedTiles = 0;
  viewHttpStatus = 0;
#if defined(WEATHER_MAPS_STORMS)
  stormReplays = 0;
  stormFetchPending = stormRedraw = false;
#endif
  if (phase == Net) job.cancel = true;
}

void zoomAt(int step, int x, int y) {
  const int maxZoom = selected.layer == Layer::Radar ? radarProvider(selected.source).maxZoom : Z_MAX;
  const int z = constrain(int(selected.z) + step, Z_MIN, maxZoom);
  if (z == selected.z) return;
  const auto scale = [step](int pixel, int anchor) {
    pixel += anchor;
    return (step > 0 ? pixel * 2 : pixel / 2) - anchor;
  };
  selected.x = scale(selected.x, x);
  selected.y = scale(selected.y, y);
  selected.z = z;
  clamp(selected);
  markView();
}

struct GeometryHeader { uint32_t magic; uint16_t format; uint8_t zoom, stride; uint32_t count, revision, crc; };
static_assert(sizeof(GeometryHeader) == 20 && sizeof(BaseLine) == 10, "WXG1 disk layout");
constexpr uint32_t GEO_MAGIC = 0x31475857U;
constexpr char GEO_SD_PATH[] = "/wm-sd/maps/europe.wxgeo";

bool readGeometry(const char *path, uint32_t &count) {
  const int fd = ::open(path, O_RDONLY);
  if (fd < 0) return false;
  GeometryHeader h{};
  struct stat st{};
  bool ok = ::read(fd, &h, sizeof(h)) == sizeof(h) && h.magic == GEO_MAGIC &&
            h.format == 1 && h.zoom == Z_MAX && h.stride == sizeof(BaseLine) && h.revision &&
            h.count && h.count <= 2048 && !fstat(fd, &st) &&
            st.st_size == static_cast<off_t>(sizeof(h) + h.count * sizeof(BaseLine));
  if (ok) {
    geometry.reset(new (std::nothrow) BaseLine[h.count]);
    auto *bytes = reinterpret_cast<uint8_t *>(geometry.get());
    const size_t size = h.count * sizeof(BaseLine);
    ok = bytes && ::read(fd, bytes, size) == static_cast<ssize_t>(size) && esp_rom_crc32_le(0, bytes, size) == h.crc;
    for (unsigned i = 0; ok && i < h.count; ++i) {
      const auto &e = geometry[i];
      ok = e.style <= 2 && !e.reserved && e.y1 <= e.y2 && e.y2 <= 32768 && e.x1 <= 32768 && e.x2 <= 32768;
    }
  }
  ::close(fd);
  if (!ok) { geometry.reset(); return false; }
#if defined(WEATHER_MAPS_ANIM_BENCH)
  geometryTag = h.crc;
#endif
  count = h.count;
  return true;
}

void prepareGeometry(const View &view, bool keepSdMounted) {
#if defined(WEATHER_MAPS_ANIM_BENCH)
  geometryTag = 0;
#endif
  const uint32_t started = micros();
  uint32_t count = 0;
  geometryAvailable = readGeometry("/littlefs/maps/europe.wxgeo", count);
  const char *source = geometryAvailable ? "LittleFS" : "-";
  if (!geometryAvailable && mountCache()) {
    geometryAvailable = readGeometry(GEO_SD_PATH, count);
    if (geometryAvailable) source = "SD";
    if (!keepSdMounted) unmountCache();
  }
#if defined(WEATHER_MAPS_BENCH)
  if (!geometryAvailable) {
    count = sizeof(BASE_LINES) / sizeof(*BASE_LINES);
    geometry.reset(new (std::nothrow) BaseLine[count]);
    if (geometry) { memcpy(geometry.get(), BASE_LINES, sizeof(BASE_LINES)); geometryAvailable = true; source = "Flash"; }
    else count = 0;
  }
#endif
  const uint32_t readUs = micros() - started;
  geometryCount = 0;
  const int shift = Z_MAX - view.z;
  for (uint32_t i = 0; i < count; ++i) {
    auto e = geometry[i];
    e.x1 >>= shift; e.y1 >>= shift; e.x2 >>= shift; e.y2 >>= shift;
    if (e.y2 < view.y || e.y1 >= view.y + MAP_HEIGHT || min(e.x1, e.x2) >= view.x + MAP_WIDTH) continue;
    // Keep lake edges to the left: they affect whether the first pixel is inside water.
    if (e.style != 2 && max(e.x1, e.x2) < view.x) continue;
    geometry[geometryCount++] = e;
  }
  Serial.printf("[MAP] geometry source=%s edges=%u readUs=%lu prepareUs=%lu\n", source, geometryCount,
                (unsigned long)readUs, (unsigned long)(micros() - started - readUs));
}

#if defined(WEATHER_MAPS_BENCH)
void installBenchGeometry() {
  if (!mountCache()) { Serial.println("[MAP] pakiet SD: brak karty"); return; }
  mkdir("/wm-sd/maps", 0755);
  const int fd = ::open(GEO_SD_PATH, O_WRONLY | O_CREAT | O_EXCL, 0644);
  if (fd < 0) {
    Serial.println("[MAP] pakiet SD: brak zapisu lub plik juz istnieje (bez nadpisania)");
  } else {
    const GeometryHeader h{GEO_MAGIC, 1, Z_MAX, sizeof(BaseLine), sizeof(BASE_LINES) / sizeof(*BASE_LINES),
                           BASE_ASSET_REVISION, esp_rom_crc32_le(0, reinterpret_cast<const uint8_t *>(BASE_LINES), sizeof(BASE_LINES))};
    const bool saved = ::write(fd, &h, sizeof(h)) == sizeof(h) &&
                       ::write(fd, BASE_LINES, sizeof(BASE_LINES)) == sizeof(BASE_LINES) && !fsync(fd);
    const bool closed = ::close(fd) == 0;
    if (!saved || !closed) unlink(GEO_SD_PATH); // This command owns the exclusively created file.
    Serial.printf("[MAP] pakiet SD: zapis=%d bajty=%u\n", saved && closed, unsigned(sizeof(h) + sizeof(BASE_LINES)));
  }
  unmountCache();
}
#endif

void baseRow(const View &view, int screenX, int sy, uint16_t *line, int width) {
  const int y = view.y + sy, origin = view.x + screenX;
  uint8_t edges[MAP_WIDTH]{};
  bool inside = false;
  for (unsigned i = 0; i < geometryCount; ++i) {
    const auto &edge = geometry[i];
    if (edge.style != 2) continue;
    const int ay = edge.y1, by = edge.y2;
    if (y < ay || y >= by) continue;
    const int ax = edge.x1, bx = edge.x2;
    const int x = ax + ((bx - ax) * (y - ay)) / (by - ay) - origin;
    if (x < 0) inside = !inside;
    else if (x < width) edges[x] ^= 1;
  }
  for (int x = 0; x < width; ++x) { inside ^= edges[x]; line[x] = inside ? WATER : LAND; }
  for (unsigned i = 0; i < geometryCount; ++i) {
    const auto &edge = geometry[i];
    if (edge.style == 2) continue;
    const int ay = edge.y1, by = edge.y2;
    if (y < ay || y > by) continue;
    const int ax = edge.x1 - origin, bx = edge.x2 - origin;
    if (max(ax, bx) < 0 || min(ax, bx) >= width) continue;
    const int a = ay == by ? ax : ax + (bx - ax) * (y - ay) / (by - ay);
    const int b = ay == by ? bx : ax + (bx - ax) * min(y - ay + 1, by - ay) / (by - ay);
    for (int p = max(0, min(a, b)); p <= min(width - 1, max(a, b)); ++p) line[p] = edge.style ? SHORE : BORDER;
  }
}

uint16_t overlay(uint16_t bg, const uint8_t (&rgba)[4]) {
  if (!rgba[3]) return bg;
  const unsigned a = rgba[3];
  const auto mix = [a](unsigned f, unsigned b) { return (a * f + (255 - a) * b + 127) / 255; };
  return (mix(rgba[0] >> 3, bg >> 11) << 11) | (mix(rgba[1] >> 2, (bg >> 5) & 63) << 5) |
         mix(rgba[2] >> 3, bg & 31);
}

const MapGlyph *mapGlyph(const char *&value) {
  uint16_t code = uint8_t(*value++);
  if ((code & 0xE0) == 0xC0 && (uint8_t(*value) & 0xC0) == 0x80) {
    code = ((code & 0x1F) << 6) | (uint8_t(*value++) & 0x3F);
  }
  if (code == ' ') return nullptr;
  for (const auto &glyph : MAP_GLYPHS) if (glyph.code == code) return &glyph;
  for (const auto &glyph : MAP_GLYPHS) if (glyph.code == '?') return &glyph;
  return nullptr;
}

int labelWidth(const char *label) {
  int width = 0;
  while (*label) { const auto *glyph = mapGlyph(label); width += glyph ? glyph->advance : 4; }
  return width;
}

void text(const char *label, int x, int y, uint16_t fg, bool centered, uint16_t bg = TFT_BLACK) {
  if (centered) x -= labelWidth(label) / 2;
  const uint16_t colors[4] = {bg, labelColor(fg, bg, 1), labelColor(fg, bg, 2), fg};
  lcd->startWrite();
  for (const char *p = label; *p;) {
    const auto *g = mapGlyph(p);
    if (!g) { x += 4; continue; }
    const auto *pixels = MAP_GLYPH_ALPHA + g->offset;
    for (unsigned row = 0; row < g->h; ++row) {
      unsigned start = 0, previous = 0;
      for (unsigned col = 0; col <= g->w; ++col) {
        const unsigned bit = row * g->w + col;
        const unsigned alpha = col == g->w ? 0 : glyphAlpha(pixels, bit);
        if (alpha != previous) {
          if (previous) lcd->drawFastHLine(x + g->dx + start, y + MAP_FONT_ASCENT - g->dy + row, col - start, colors[previous]);
          start = col; previous = alpha;
        }
      }
    }
    x += g->advance;
  }
  lcd->endWrite();
}

void placeTextRow(const char *label, int x, int row, uint16_t fg, uint16_t *line, int width) {
  const uint16_t colors[4] = {LAND, labelColor(fg, LAND, 1), labelColor(fg, LAND, 2), fg};
  while (*label) {
    const auto *g = mapGlyph(label);
    if (g) paintGlyphRow(line, width, x + g->dx, row - MAP_FONT_ASCENT + g->dy, *g, MAP_GLYPH_ALPHA, colors);
    x += g ? g->advance : 4;
  }
}

void annotateRow(int x, int y, uint16_t *line, int width) {
#if defined(WEATHER_MAPS_BENCH) || defined(WEATHER_MAPS_ANIMATION)
  const uint32_t started = micros();
#endif
  for (unsigned i = 0; i < placeInkCount; ++i) {
    const auto &place = placeInk[i];
    const int dy = y - place.y;
    if (dy < -10 || dy > 18) continue;
    const uint16_t color = place.station ? TFT_YELLOW : ICE;
    if (abs(dy) <= (place.station ? 5 : 2)) {
      const int cx = place.x - x;
      for (int dx = max(-5, -cx); dx <= min(5, width - 1 - cx); ++dx) {
        const int distance = dx * dx + dy * dy;
        if (distance <= 5 || (place.station && distance >= 20 && distance <= 29)) line[cx + dx] = color;
      }
    }
    if (place.name) placeTextRow(place.name, place.left - x, dy + (place.station ? 6 : 5), color, line, width);
  }
  if (!geometryAvailable && y >= 6 && y < 28)
    placeTextRow("Brak podk\u0142adu mapy", 8 - x, y - 6, TFT_YELLOW, line, width);
#if defined(WEATHER_MAPS_ANIMATION)
  if (profileFrame) playbackBaseUs += micros() - started;
#endif
#if defined(WEATHER_MAPS_BENCH)
  labelsUs += micros() - started;
#endif
}

void pushMapRow(int x, int y, int width, uint16_t *pixels) {
  const bool swap = lcd->getSwapBytes();
  lcd->setSwapBytes(true);  // Row buffer holds native ESP32 uint16_t RGB565.
  lcd->pushImage(x, y, width, 1, pixels);
  lcd->setSwapBytes(swap);
}

void pushBackgroundRow(const View &view, int x, int y, int width, uint16_t *pixels) {
  baseRow(view, x, y, pixels, width);
#if defined(WEATHER_MAPS_STORMS)
  const bool showStorms = view.layer == Layer::Storms && settings.get(Storms);
  if (showStorms) {
    const uint8_t side = storm.side;
    const auto *levels = stormRowLevels ? stormRowLevels + (y * side / MAP_HEIGHT) * side : nullptr;
    for (int i = 0; i < width; ++i) {
      if (pixels[i] == BORDER || pixels[i] == SHORE) continue;
      const auto level = levels ? levels[(x + i) * side / MAP_WIDTH] : 0;
      if (!level && ((x + i + y) & 7) >= 2) continue;
      pixels[i] = ((pixels[i] & 0xf7de) >> 1) + ((STORM_COLORS[level] & 0xf7de) >> 1);
    }
  }
#endif
  annotateRow(x, y, pixels, width);
#if defined(WEATHER_MAPS_STORMS)
  if (showStorms && y >= STORM_TITLE_Y && y < STORM_TITLE_Y + STORM_TITLE_H) {
    // The title is painted with the controls, never erased by a map row.
    const int left = min(width, STORM_TITLE_X - x), right = max(0, STORM_TITLE_X + STORM_TITLE_W - x);
    if (left > 0) pushMapRow(x, MAP_TOP + y, left, pixels);
    if (right < width) pushMapRow(x + right, MAP_TOP + y, width - right, pixels + right);
    return;
  }
#endif
  pushMapRow(x, MAP_TOP + y, width, pixels);
}

struct Rows {
  Rows(const View &v, int left, int top) : view(v), x(left), y(top) {}
  const View &view;
  int x, y;
  uint16_t count = 0;
  uint64_t tftUs = 0;
#if defined(WEATHER_MAPS_ANIM_BENCH)
  bool sinkOk = true;
#endif
};
int mapRow(PNGDRAW *row) {
  auto &work = *static_cast<Rows *>(row->pUser);
  if (row->iWidth != 256 || row->y != work.count || !supported(*row)) return 0;
  ++work.count;
  const int sy = work.y + row->y;
  if (sy < 0 || sy >= MAP_HEIGHT) return 1;
  const int x = max(0, work.x), right = min(MAP_WIDTH, work.x + 256);
  if (x >= right) return 1;
  uint16_t pixels[256];
#if defined(WEATHER_MAPS_ANIMATION)
  uint32_t prof = profileFrame ? micros() : 0;
#endif
#if defined(WEATHER_MAPS_BENCH)
  uint32_t then = micros();
#endif
  baseRow(work.view, x, sy, pixels, right - x);
#if defined(WEATHER_MAPS_ANIMATION)
  if (profileFrame) { const auto done = micros(); playbackBaseUs += done - prof; prof = done; }
#endif
#if defined(WEATHER_MAPS_BENCH)
  rowBaseUs += micros() - then;
  then = micros();
#endif
  for (int i = x; i < right; ++i) {
    uint8_t fg[4];
    rgba(*row, i - work.x, fg);
    pixels[i - x] = overlay(pixels[i - x], fg);
  }
#if defined(WEATHER_MAPS_ANIMATION)
  if (profileFrame) playbackAlphaUs += micros() - prof;
#endif
#if defined(WEATHER_MAPS_BENCH)
  blendUs += micros() - then;
#endif
  annotateRow(x, sy, pixels, right - x);
#if defined(WEATHER_MAPS_ANIM_BENCH)
  if (AnimBench::mode() == AnimBench::Prepare) {
    work.sinkOk = AnimBench::writeRow(x, sy, pixels, right - x);
    return work.sinkOk;
  }
#endif
  const uint64_t start = esp_timer_get_time();
  pushMapRow(x, MAP_TOP + sy, right - x, pixels);
  work.tftUs += esp_timer_get_time() - start;
  if ((work.count & 31) == 0) yield();
  return 1;
}

void *openPng(const char *key, int32_t *size) {
  uint32_t length;
  const auto &tile = *reinterpret_cast<const TileKey *>(key);
#if defined(WEATHER_MAPS_ANIMATION)
  uint32_t expiry = 0;
#endif
#if defined(WEATHER_MAPS_ANIM_BENCH)
  const bool bench = AnimBench::mode() != AnimBench::Off;
  const auto fd = bench ? AnimBench::openPng(tile.frame, length) : openTile(tile, length, &expiry);
#elif defined(WEATHER_MAPS_ANIMATION)
  const auto fd = openTile(tile, length, &expiry);
#else
  const auto fd = openTile(tile, length);
#endif
  if (fd < 0) return nullptr;
#if defined(WEATHER_MAPS_ANIMATION)
  if (tile.layer == Layer::Radar && expiry) {
    if (expiry <= uint32_t(time(nullptr))) { ::close(fd); return nullptr; }
    renderUntil = min(renderUntil, expiry);
  }
  if (profileFrame) { ++playbackFiles; playbackFilesPeak = max(playbackFilesPeak, playbackFiles); }
#endif
#if defined(WEATHER_MAPS_BENCH)
  ++openPngFiles;
#endif
  *size = length;
  return reinterpret_cast<void *>(intptr_t(fd + 1));
}

int rawFd(void *handle) { return int(reinterpret_cast<intptr_t>(handle)) - 1; }
void closePng(void *handle) {
  if (!handle) return;
  if (::close(rawFd(handle)) == 0) {
#if defined(WEATHER_MAPS_ANIMATION)
    if (profileFrame && playbackFiles) --playbackFiles;
#endif
#if defined(WEATHER_MAPS_BENCH)
    --openPngFiles;
#endif
  }
}
int32_t readPng(PNGFILE *file, uint8_t *out, int32_t len) {
  if (!file->fHandle || len < 0 || file->iPos >= file->iSize) return 0;
#if defined(WEATHER_MAPS_BENCH) || defined(WEATHER_MAPS_ANIM_BENCH) || defined(WEATHER_MAPS_ANIMATION)
  const uint32_t started = micros();
#endif
  const int count = ::read(rawFd(file->fHandle), out, min(len, file->iSize - file->iPos));
#if defined(WEATHER_MAPS_ANIMATION)
  if (profileFrame) { const auto elapsed = micros() - started; playbackReadUs += elapsed; playbackIoUs += elapsed; }
#endif
#if defined(WEATHER_MAPS_BENCH)
  readUs += micros() - started;
#endif
#if defined(WEATHER_MAPS_ANIM_BENCH)
  if (AnimBench::mode() == AnimBench::Png) AnimBench::countPngRead(micros() - started);
#endif
  if (count > 0) file->iPos += count;
  return max(0, count);
}
int32_t seekPng(PNGFILE *file, int32_t pos) {
  if (!file->fHandle || pos < 0 || pos > file->iSize) return -1;
#if defined(WEATHER_MAPS_ANIMATION)
  const uint32_t began = profileFrame ? micros() : 0;
#endif
  if (lseek(rawFd(file->fHandle), pos + CACHE_HEADER, SEEK_SET) < 0) return -1;
#if defined(WEATHER_MAPS_ANIMATION)
  if (profileFrame) playbackIoUs += micros() - began;
#endif
  file->iPos = pos;
  return pos;
}

std::unique_ptr<PNG> makeDecoder() {
  const auto memory = diagnosticMemory();
  if (memory.largestInternal < sizeof(PNG) || memory.free < sizeof(PNG) + 16384U) return nullptr;
  return std::unique_ptr<PNG>(new (std::nothrow) PNG());
}

bool renderTile(TileKey &key) {
  const uint64_t start = esp_timer_get_time();
  bool inRam = job.ram && key.x == job.ramKey.x && key.y == job.ramKey.y && key.frame == job.ramKey.frame;
  const int opened = inRam ? decoder->openRAM(job.ram, job.ramSize, mapRow) : job.sd ?
      decoder->open(reinterpret_cast<const char *>(&key), openPng, closePng, readPng, seekPng, mapRow) : -1;
#if defined(WEATHER_MAPS_BENCH)
  openUs += esp_timer_get_time() - start;
#endif
  if (opened != PNG_SUCCESS || decoder->getWidth() != 256 || decoder->getHeight() != 256) {
    if (job.sd || inRam) decoder->close();
    return false;
  }
#if defined(WEATHER_MAPS_LIBRE)
  if (remote && !drawingAnimation && !displayedTiles && key.source == RadarSource::LibreWxr)
    Serial.printf("[MAP] LibreWXR PNG width=256 height=256 depth=%d type=%d\n", decoder->getBpp(), decoder->getPixelType());
#endif
  Rows rows{job.view, key.x * 256 - job.view.x, key.y * 256 - job.view.y};
#if defined(WEATHER_MAPS_ANIMATION)
  if (inRam && job.view.layer == Layer::Radar) renderUntil = min(renderUntil, job.ramUntil);
  const uint32_t began = profileFrame ? micros() : 0;
  const uint32_t excludedBefore = playbackIoUs + playbackAlphaUs + playbackBaseUs;
#endif
  const int code = decoder->decode(&rows, PNG_CHECK_CRC);
#if defined(WEATHER_MAPS_ANIMATION)
  if (profileFrame) {
    const uint32_t elapsed = micros() - began;
    const uint32_t excluded = playbackIoUs + playbackAlphaUs + playbackBaseUs - excludedBefore + rows.tftUs;
    playbackDecodeUs += elapsed - min(elapsed, excluded);
  }
#endif
  decoder->close();
  totalTftUs += rows.tftUs;
  totalPngUs += esp_timer_get_time() - start;
#if defined(WEATHER_MAPS_ANIM_BENCH)
  if (AnimBench::mode() == AnimBench::Prepare) return code == PNG_SUCCESS && rows.count == 256 && rows.sinkOk;
#endif
  if (code != PNG_SUCCESS || rows.count != 256) {
    // Hide a partially decoded overlay, retaining the geographically correct background.
    const int x = max(0, rows.x), width = min(MAP_WIDTH, rows.x + 256) - x;
    for (int y = max(0, rows.y); y < min(MAP_HEIGHT, rows.y + 256); ++y) {
      uint16_t pixels[256];
      pushBackgroundRow(job.view, x, y, width, pixels);
    }
    return false;
  }
  return true;
}

void preparePlaces(const View &view) {
  placeInkCount = 0;
  const int shift = Z_MAX - view.z;
  int cityX, cityY;
  project(view.city, view.z, cityX, cityY);
  cityX -= view.x; cityY -= view.y;
  struct Label { int16_t left, right, y; };
  Label used[sizeof(BASE_PLACES) / sizeof(*BASE_PLACES) + 1];
  unsigned usedCount = 0;
  const bool showCity = cityX >= 6 && cityX < MAP_WIDTH - 6 && cityY >= 6 && cityY < MAP_HEIGHT - 6;
  const auto *cityName = STATION_NAMES[view.city];
  const int cityWidth = labelWidth(cityName);
  const int cityLabel = cityX + 8 + cityWidth < MAP_WIDTH ? cityX + 8 : cityX - 8 - cityWidth;
  if (showCity) used[usedCount++] = {int16_t(min(cityLabel, cityX - 6)),
                                   int16_t(max(cityLabel + cityWidth, cityX + 6)), int16_t(cityY)};
  for (const auto &place : BASE_PLACES) {
    const int x = (place.x >> shift) - view.x, y = (place.y >> shift) - view.y;
    if (x < 4 || x >= MAP_WIDTH - 4 || y < 5 || y >= MAP_HEIGHT - 5 ||
        (showCity && abs(x - cityX) < 7 && abs(y - cityY) < 7)) continue;
    auto &ink = placeInk[placeInkCount++];
    ink = {nullptr, int16_t(x), int16_t(y), 0, false};
    if (y >= MAP_HEIGHT - 14) continue;
    const int width = labelWidth(place.name);
    for (int left : {x + 5, x - 5 - width}) {
      bool free = left >= 2 && left + width < MAP_WIDTH - 2;
      for (unsigned i = 0; free && i < usedCount; ++i) {
        const auto &label = used[i];
        free = abs(y - label.y) >= 18 || left > label.right + 3 || left + width + 3 < label.left;
      }
      if (!free) continue;
      ink.name = place.name;
      ink.left = left;
      used[usedCount++] = {int16_t(left), int16_t(left + width), int16_t(y)};
      break;
    }
  }
  if (showCity) {
    placeInk[placeInkCount++] = {cityY < MAP_HEIGHT - 14 ? cityName : nullptr, int16_t(cityX), int16_t(cityY),
                                 int16_t(cityLabel), true};
  }
}

struct Button { int16_t x, y, w; const char *label; char action; };
constexpr Button BUTTONS[] = {{6, 6, 63, "Wróć", 'x'}, {86, 6, 75, "-", '-'}, {174, 6, 75, "+", '+'},
                              {4, 42, 100, "CHMURY", 'c'}, {110, 42, 100, "RADAR", 'r'}, {216, 42, 100, "BURZE", 'b'},
                              {4, BAR + 5, 150, "Wycentruj", 'g'}, {163, BAR + 5, 153, "Odśwież", 'f'}};
#if defined(WEATHER_MAPS_LIBRE)
Button radarButton(Button button) {
  if (selected.layer == Layer::Radar && (button.action == 'g' || button.action == 'f')) {
    button.x = button.action == 'g' ? 4 : 110;
    button.w = 100;
  }
  return button;
}

Button sourceButton() { return {216, BAR + 5, 100, radarProvider(selected.source).name, 'e'}; }

void changeRadarSource() {
  settings.cycle(Source);
  selected.source = RadarSource(settings.get(Source));
  manualRefresh = false;
  markView();
  Serial.printf("[MAP] source=%s RAM\n", radarProvider(selected.source).name);
}
#endif

void paintButton(const Button &btn, bool active) {
  const uint16_t bg = active ? 0x23ed : 0x18e3;
  lcd->fillRoundRect(btn.x, btn.y, btn.w, 28, 4, bg);
  lcd->drawRoundRect(btn.x, btn.y, btn.w, 28, 4, active ? TFT_CYAN : 0x5acb);
  text(btn.label, btn.x + btn.w / 2, btn.y + 4, TFT_WHITE, true, bg);
}

#if defined(WEATHER_MAPS_STORMS)
constexpr Button STORM_HOUR[] = {{4, BAR + 34, 96, "-1 godz.", 'u'}, {220, BAR + 34, 96, "+1 godz.", 'i'}};

void stormFooter() {
  lcd->fillRect(0, STORM_STATUS_Y, MAP_WIDTH, 480 - STORM_STATUS_Y, TFT_BLACK);
  if (!settings.get(Storms)) {
    text("Burze wyłączone w ustawieniach", 8, BAR + 49, TFT_YELLOW, false);
    return;
  }
  for (const auto &btn : STORM_HOUR) paintButton(btn, false);
  const time_t stamp = stormTime();
  const auto now = uint32_t(time(nullptr));
  const bool expired = stamp && uint64_t(storm.firstHour) + STORM_HOURS * 3600U <= now;
  const char *status = viewHttpStatus == 429 ? "Limit API" : stormOffline ? "Offline" :
                       phase == Net && !job.cancel ? "Pobieranie" : stormFetchPending ? "Oczekiwanie" : "Brak danych";
  char caption[17];
  tm localClock{};
  const bool valid = stamp && !expired && localtime_r(&stamp, &localClock);
  if (valid) {
    const auto expiry = storm.freshUntil ? storm.freshUntil : storm.fetched + STORM_FRESH_SECONDS;
    strftime(caption, sizeof(caption), now >= expiry || now >= uint32_t(stamp) + 3600U ?
             "%H:%M stare" : "%d.%m %H:%M", &localClock);
  }
  text(valid ? caption : status, 160, BAR + 39, valid ? TFT_CYAN : TFT_YELLOW, true);
  constexpr const char *legend[] = {"Niski", "Słaby", "Umiark.", "Wysoki", "B. wys.", "Brak"};
  for (int i = 0; i < 6; ++i) {
    const int x = 4 + 52 * i;
    lcd->fillRect(x, BAR + 63, 50, 4, STORM_COLORS[(i + 1) % 6]);
    text(legend[i], x + 24, BAR + 66, ICE, true);
  }
  text("Open-Meteo / DWD ICON-EU / NE", 5, BAR + 82, ICE, false);
  text("Prognoza modelowa - nie ostrzeżenie", 5, BAR + 98, 0xff4d, false);
}
#endif

#if defined(WEATHER_MAPS_ANIMATION)
constexpr Button ANIMATION_BUTTONS[] = {{4, BAR + 36, 64, "", '['}, {73, BAR + 36, 106, "Start", 'P'},
                                        {184, BAR + 36, 64, "", ']'}, {253, BAR + 36, 63, "1x", 'S'}};

bool hasAnimation() {
#if defined(WEATHER_MAPS_LIBRE) && !defined(WEATHER_MAPS_LIBRE_HISTORY)
  if (selected.source == RadarSource::LibreWxr) return false;
#endif
  return selected.layer == Layer::Radar;
}

void animationControls() {
  for (const auto &btn : ANIMATION_BUTTONS) {
    const uint16_t bg = 0x18e3;
    lcd->fillRoundRect(btn.x, btn.y, btn.w, 27, 4, bg);
    lcd->drawRoundRect(btn.x, btn.y, btn.w, 27, 4, 0x5acb);
    if (btn.action == '[' || btn.action == ']') {
      const int x = btn.x + btn.w / 2, y = btn.y + 13, dx = btn.action == '[' ? -6 : 6;
      lcd->fillTriangle(x + dx, y, x - dx, y - 6, x - dx, y + 6, TFT_WHITE);
      continue;
    }
    const char *label = btn.action == 'P' && playing ? "Pauza" : btn.action == 'S' ?
                        (settings.get(Interval) == 1000 ? "1 s" : settings.get(Interval) == 500 ? "500" : "750") : btn.label;
    text(label, btn.x + btn.w / 2, btn.y + 3, TFT_WHITE, true, bg);
  }
}
#endif

int statusTop() {
#if defined(WEATHER_MAPS_STORMS)
  if (selected.layer == Layer::Storms) return STORM_STATUS_Y;
#endif
#if defined(WEATHER_MAPS_ANIMATION)
  if (hasAnimation()) return RADAR_STATUS_Y;
#endif
  return MAP_STATUS_Y;
}

void header() {
  lcd->fillRect(0, 0, MAP_WIDTH, MAP_TOP, TFT_BLACK);
  // Clear the gaps between controls as well as their rounded bounds.
  lcd->fillRect(0, BAR, MAP_WIDTH, statusTop() - BAR, TFT_BLACK);
  for (auto btn : BUTTONS) {
#if defined(WEATHER_MAPS_LIBRE)
    btn = radarButton(btn);
#endif
    paintButton(btn, btn.action == "crb"[unsigned(selected.layer)]);
  }
#if defined(WEATHER_MAPS_LIBRE)
  if (selected.layer == Layer::Radar) paintButton(sourceButton(), true);
#endif
  char zoom[10];
  snprintf(zoom, sizeof(zoom), "Z%u", selected.z);
  text(zoom, 278, 10, TFT_CYAN, true);
#if defined(WEATHER_MAPS_ANIMATION)
  if (hasAnimation()) animationControls();
#endif
#if defined(WEATHER_MAPS_STORMS)
  if (selected.layer == Layer::Storms && settings.get(Storms)) {
    constexpr uint16_t bg = 0x1126;
    lcd->fillRect(STORM_TITLE_X, MAP_TOP + STORM_TITLE_Y, STORM_TITLE_W, STORM_TITLE_H, bg);
    text("Potencjał modelowy", STORM_TITLE_X + 6, MAP_TOP + STORM_TITLE_Y + 1, TFT_WHITE, false, bg);
  }
#endif
  dirtyHeader = false;
}

void footer() {
  footerMinute = millis() / 60000;
#if defined(WEATHER_MAPS_STORMS)
  if (selected.layer == Layer::Storms) { stormFooter(); return; }
#endif
  const bool radar = selected.layer == Layer::Radar;
#if defined(WEATHER_MAPS_ANIMATION)
  const bool timeline = hasAnimation();
#else
  constexpr bool timeline = false;
#endif
  const int clearY = statusTop();
  lcd->fillRect(0, clearY, MAP_WIDTH, 480 - clearY, TFT_BLACK);
  if (selected.layer == Layer::Storms) {
    text("Burze: w przygotowaniu", 8, BAR + 49, TFT_WHITE, false);
    return;
  }
  char line[65];
  if (localPreview) {
    strcpy(line, "Podkład lokalny (UART)");
  } else if (phase == Net && !pendingTest && !job.cancel) {
#if defined(WEATHER_MAPS_ANIMATION)
    if (job.history) snprintf(line, sizeof(line), "Historia: %u/%u", unsigned(job.progress.load()), unsigned(job.historyTotal.load()));
    else
#endif
      snprintf(line, sizeof(line), "Pobieranie: %u/%u", unsigned(job.progress.load()), totalTiles);
  } else if (!timeline && phase == Draw) {
    snprintf(line, sizeof(line), "Rysowanie: %u/%u", displayedTiles, totalTiles);
  } else if (viewHttpStatus) {
    snprintf(line, sizeof(line), "%s (%u)", viewHttpStatus == 429 ? "Limit zapytań" : "Odmowa dostępu", viewHttpStatus);
#if defined(WEATHER_MAPS_ANIMATION)
  } else if (timeline && animation.count) {
    unsigned pos = 0;
    for (unsigned i = 0; i < animation.count; ++i) if (animation.items[i] == displayedFrame) pos = i + 1;
#if defined(WEATHER_MAPS_FORECAST_UI)
    constexpr int start = 195, width = 117, y = BAR + 69;
    unsigned past = animation.count;
    while (past && editionFor(animation.items[past - 1])) --past;
    const int boundary = width * past / animation.count;
    lcd->fillRect(start, y, width, 5, TFT_ORANGE);
    if (past) lcd->fillRect(start, y, boundary, 5, 0x051f);
    if (past && past < animation.count) lcd->drawFastVLine(start + boundary, y - 2, 9, TFT_WHITE);
    if (pos) lcd->fillRect(start + width * (2 * pos - 1) / (2 * animation.count) - 1, y - 3, 3, 11, TFT_WHITE);
#endif
#if defined(WEATHER_MAPS_NOWCAST)
    if (displayedEdition && displayedFrame > forecastBase)
      snprintf(line, sizeof(line), "Prog. +%lu min od obs.", (unsigned long)((displayedFrame - forecastBase) / 60));
    else
#endif
    snprintf(line, sizeof(line), "Klatka: %u/%u", pos, animation.count);
#if !defined(WEATHER_MAPS_FORECAST_UI)
    lcd->fillRect(178, BAR + 69, 132, 4, 0x5acb);
    if (pos) lcd->fillRect(178, BAR + 69, 132 * pos / animation.count, 4, TFT_CYAN);
#endif
#endif
  } else if (!previewReady || !displayedTiles) {
    strcpy(line, "Brak danych pogodowych");
  } else {
    const auto now = time(nullptr);
    const bool stale = !timeline && hasValidTime() && now > time_t(displayedFrame) + (radar ? 900 : 1200);
    snprintf(line, sizeof(line), "%s%s%u/%u", stale ? "Nieaktualne " : "", sdUsed ? "SD " : "RAM ", displayedTiles, totalTiles);
  }
  text(line, 8, BAR + (timeline ? 64 : 42),
#if defined(WEATHER_MAPS_NOWCAST)
       displayedEdition ? TFT_ORANGE :
#endif
       TFT_YELLOW, false);
  strcpy(line, "Czas danych: brak");
  if (displayedFrame) {
    const time_t stamp = displayedFrame;
    tm localClock{};
    if (localtime_r(&stamp, &localClock)) {
      strftime(line, sizeof(line),
#if defined(WEATHER_MAPS_NOWCAST)
               displayedEdition ? "Ważna: %d.%m %H:%M" :
#endif
               radar ? (selected.source == RadarSource::LibreWxr ? "Obserw.: %d.%m %H:%M" : "Radar: %d.%m %H:%M") :
                       "Okno pobr.: %d.%m %H:%M", &localClock);
    }
  }
  text(line, 8, BAR + (timeline ? 80 : 61), TFT_WHITE, false);
#if defined(WEATHER_MAPS_CONFIG)
  if (radar && radarProvider(selected.source).palette == RADAR_MAX_STORM) {
    constexpr uint16_t shades[] = {mapRgb565(0x2da146), mapRgb565(0xe4d244), mapRgb565(0xf88830),
                                   mapRgb565(0xd73741), mapRgb565(0xe56eac)};
    const int left = timeline ? 195 : 8;
    for (unsigned i = 0; i < sizeof(shades) / sizeof(*shades); ++i)
      lcd->fillRect(left + 8 * i, BAR + 83, 7, 12, shades[i]);
    text("Siła opadu", left + 42, BAR + 80, ICE, false);
  } else
#endif
  {
    lcd->fillRect(timeline ? 205 : 8, BAR + 83, 12, 12, radar ? 0x051f : 0x8c92);
    lcd->fillRect(timeline ? 219 : 22, BAR + 83, 12, 12, radar ? 0xafdf : 0xffff);
    text(timeline ? "Siła opadu" : radar ? "Słaby / silny opad" : "Mniej / więcej chmur", timeline ? 234 : 40, BAR + 80, ICE, false);
  }
  text(
#if defined(WEATHER_MAPS_NOWCAST)
       displayedEdition ? "LibreWXR / OPERA, DMI, DWD, ECMWF / NE" :
#endif
       radar ? radarProvider(selected.source).credit : "OpenWeather / Natural Earth", 8, BAR + 98, ICE, false);
}

void release() {
  decoder.reset();
  geometry.reset(); geometryCount = 0;
  delete[] job.ram;
  job.ram = nullptr; job.ramSize = 0;
}

void cleanup() {
#if defined(WEATHER_MAPS_ANIM_BENCH)
  AnimBench::stop();
#endif
  release(); unmountCache(); drawingBase = false; phase = Idle;
#if defined(WEATHER_MAPS_ANIMATION)
  drawingAnimation = false;
  profileFrame = false;
#endif
}

#if defined(WEATHER_MAPS_BENCH)
struct BenchRows { uint32_t hash = 2166136261U; int count = 0; };
int benchRow(PNGDRAW *row) {
  auto &b = *static_cast<BenchRows *>(row->pUser);
  if (row->iWidth != 256 || row->y != b.count || !supported(*row)) return 0;
  for (int x = 0; x < 256; ++x) {
    uint8_t p[4]; rgba(*row, x, p);
    const bool odd = ((x / 32 + row->y / 32) & 1);
    const auto mix = [&](int fg, int bg) { return (p[3] * fg + (255 - p[3]) * bg + 127) / 255; };
    const uint16_t color = (mix(p[0], odd ? 80 : 15) >> 3) << 11 |
                           (mix(p[1], odd ? 104 : 40) >> 2) << 5 | (mix(p[2], odd ? 120 : 72) >> 3);
    b.hash = (b.hash ^ (color & 255U)) * 16777619U;
    b.hash = (b.hash ^ (color >> 8)) * 16777619U;
  }
  ++b.count;
  return 1;
}

void bench100() {
  diagnosticsPrintMemory("map-cycles", "before");
  const uint32_t started = millis();
  unsigned pass = 0;
  for (unsigned i = 0; i < 100; ++i) {
    const bool one = (i & 1) == 0;
    const auto *src = one ? DIAG_PNG_INDEXED_1 : DIAG_PNG_INDEXED_2;
    const size_t size = one ? sizeof(DIAG_PNG_INDEXED_1) : sizeof(DIAG_PNG_INDEXED_2);
    auto dec = makeDecoder();
    if (!dec) break;
    PngCheck integrity;
    BenchRows rows;
    if (integrity.feed(src, size) && integrity.complete() &&
        dec->openFLASH(const_cast<uint8_t *>(src), size, benchRow) == PNG_SUCCESS &&
        dec->decode(&rows, PNG_CHECK_CRC) == PNG_SUCCESS && rows.count == 256 &&
        rows.hash == (one ? DIAG_EXPECTED_RGB565_HASH_1 : DIAG_EXPECTED_RGB565_HASH)) ++pass;
    dec->close();
    dec.reset();
    if ((i + 1) % 20 == 0) diagnosticsPrintMemory("map-cycles", "released", i + 1);
    delay(1);
  }
  diagnosticsPrintMemory("map-cycles", "after", millis() - started);
  Serial.printf("[MAP] indexed alpha: %u/100 pass (1-bit and 2-bit)\n", pass);
}
#endif

void worker(void *test) {
#if defined(WEATHER_MAPS_STORMS)
  if (job.view.layer == Layer::Storms) fetchStorms(job);
  else
#endif
#if defined(WEATHER_MAPS_ANIMATION)
  if (job.history) fetchHistory(job);
  else
#endif
#if defined(WEATHER_MAPS_BENCH)
  if (test) {
    if (test == &job) benchKeepAlive(job.cancel);
    else benchSd4k();
  } else
#endif
    fetchViewport(job);
  job.readyMs = millis();
  phase.store(Ready);
  vTaskDelete(nullptr);
}

bool startWorker(char test) {
#if defined(WEATHER_MAPS_ANIMATION)
  job.history = test == 'H';
  job.historyLimit = settings.get(selected.source == RadarSource::LibreWxr ? LibreHistory : RainHistory);
  job.historyTotal = 0;
  job.retryDelay = 0;
  job.ramUntil = 0;
#if defined(WEATHER_MAPS_NOWCAST)
  job.forecastLimit = settings.get(LibreForecast);
  job.frameEdition = 0;
#endif
#endif
  job.cancel = false;
  job.progress = 0;
  job.readyTiles = 0; job.frame = 0; job.sd = false;
  job.httpStatus = 0;
  job.force = !test && manualRefresh;
#if defined(WEATHER_MAPS_BENCH)
  job.cacheOnly = offlineBench || stressLeft;
#endif
  if (!test) manualRefresh = false;
  job.view = selected;
#if defined(WEATHER_MAPS_STORMS)
  job.stormSide = settings.get(StormGridSize);
  job.stormOffline = stormOffline;
#endif
  phase = Net;
  diagnosticsPrintMemory("maps", "before-worker");
  void *arg = test == 'k' ? static_cast<void *>(&job) : test == 'v' ? static_cast<void *>(&selected) : nullptr;
  const unsigned stackBytes =
#if defined(WEATHER_MAPS_STORMS)
      selected.layer == Layer::Storms ? 14336 :
#endif
      10240;
  if (xTaskCreate(worker, "maps-io", stackBytes, arg, 1, nullptr) == pdPASS) return true;
  phase = Idle;
  Serial.println("[MAP] no heap for worker");
  return false;
}

int xLast() { return (job.view.x + MAP_WIDTH - 1) / 256; }
int yLast() { return (job.view.y + MAP_HEIGHT - 1) / 256; }

#if defined(WEATHER_MAPS_STORMS)
void startStormDraw() {
  job.view = selected;
  if (!geometry) { prepareGeometry(selected, false); preparePlaces(selected); }
  stormRowLevels = stormMatches() && uint64_t(storm.firstHour) + STORM_HOURS * 3600U > uint32_t(time(nullptr)) ?
      storm.levels[stormHour] : nullptr;
  nextRow = 0;
  frameDrawStart = millis();
  drawingBase = true;
  phase = Draw;
}
#endif

#if defined(WEATHER_MAPS_ANIMATION)
void startAnimationFrame(uint32_t frame) {
  if (!decoder) {
    frameDrawStart = millis();
    if (!mountCache()) { playing = false; return; }
    decoder = makeDecoder();
    if (!decoder) { playing = false; cleanup(); return; }
    prepareGeometry(selected, true);
  } else frameDrawStart = millis();
  job.view = selected;
  job.frame = frame;
  job.sd = true;
  sdUsed = true;
  nextX = selected.x / 256;
  nextY = selected.y / 256;
  displayedTiles = 0;
  totalTftUs = totalPngUs = 0;
  drawingAnimation = true;
  renderUntil = frame + RADAR_HISTORY_SECONDS;
#if defined(WEATHER_MAPS_NOWCAST)
  job.frameEdition = editionFor(frame);
  if (job.frameEdition) renderUntil = frame;
#endif
  profileFrame = remote && frame > RADAR_HISTORY_SECONDS;
  playbackReadUs = playbackIoUs = playbackBaseUs = playbackAlphaUs = playbackDecodeUs = 0;
  playbackFiles = playbackFilesPeak = 0;
  phase = Draw;
}

void animationTick() {
  if (selected.layer != Layer::Radar) return;
  if (historyRequested || (playing && millis() - lastHistoryMs >= 600000U)) {
    lastHistoryMs = millis();
    historyRequested = false;
    release();
    if (startWorker('H')) footer();
    else { playing = false; animationControls(); }
    return;
  }
  if (!requestedFrame && (!playing || int32_t(millis() - nextFrameMs) < 0)) return;
  const auto now = hasValidTime() ? uint32_t(time(nullptr)) : 0;
#if defined(WEATHER_MAPS_NOWCAST)
  uint8_t kept = 0, previous = UINT8_MAX;
  bool requestedValid = false;
  for (uint8_t i = 0; now && i < animation.count; ++i) {
    const auto frame = animation.items[i];
    if (animation.expiry[i] <= now ||
        !(editionFor(frame) ? forecastTimeValid(frame, forecastBase, now) : radarTimeValid(frame, now))) continue;
    if (i == animationIndex) previous = kept;
    requestedValid |= frame == requestedFrame;
    animation.items[kept] = frame;
    animation.expiry[kept++] = animation.expiry[i];
  }
  animation.count = kept;
  animationIndex = previous != UINT8_MAX ? previous : kept ? kept - 1 : 0;
  if (!requestedValid) requestedFrame = 0;
#else
  unsigned expired = 0;
  while (now && expired < animation.count && !radarTimeValid(animation.items[expired], now)) ++expired;
  if (expired) {
    animation.count -= expired;
    memmove(animation.items, animation.items + expired, animation.count * sizeof(*animation.items));
    animationIndex = animationIndex >= expired ? animationIndex - expired : 0;
    if (requestedFrame && !radarTimeValid(requestedFrame, now)) requestedFrame = 0;
  }
#endif
  if (animation.count < 2 && !requestedFrame) { playing = false; release(); animationControls(); return; }
  if (!requestedFrame) animationIndex = (animationIndex + 1) % animation.count;
  const uint32_t frame = requestedFrame ? requestedFrame : animation.items[animationIndex];
  requestedFrame = 0;
  startAnimationFrame(frame);
}
#endif

#if defined(WEATHER_MAPS_ANIM_BENCH)
void benchmarkTick() {
  if (AnimBench::mode() == AnimBench::Rgb) {
    const int result = AnimBench::rgbStep(*lcd, MAP_TOP);
    if (result < 0) { Serial.println("[ANIM] RGB read failed"); cleanup(); }
    else if (result > 0) {
      AnimBench::endRgbFrame();
      if (AnimBench::mode() == AnimBench::Off) {
        cleanup();
        displayedFrame = displayedTiles = 0;
        footer();
        diagnosticsPrintMemory("animation", "released");
      }
    }
  } else {
    if (AnimBench::mode() == AnimBench::Prepare && !AnimBench::startWrite()) { cleanup(); return; }
    startAnimationFrame(AnimBench::frame());
    if (phase != Draw) cleanup();
  }
}
#endif
}

void setup(TFT_eSPI &display) {
  lcd = &display;
  Serial.println(COMMANDS);
}

#if defined(WEATHER_MAPS_CONFIG)
void describeOption(Option option, char *line, size_t size) {
  const unsigned value = settings.get(option), initial = settings.defaults(option);
  if (option == Source) {
    snprintf(line, size, "Dostawca: %s (%s)", radarProvider(RadarSource(value)).name,
             radarProvider(RadarSource(initial)).name);
  } else if (option == Storms) {
    snprintf(line, size, "%s (włączone)", value ? "Włączone" : "Wyłączone");
  } else if (option == StormGridSize) {
    snprintf(line, size, "Siatka: %ux%u (%ux%u)", value, value, initial, initial);
  } else {
    const char *label = option == RainHistory ? "Historia RainViewer" : option == LibreHistory ? "Historia LibreWXR" :
                        option == LibreForecast ? "Prognoza LibreWXR" : "Interwał";
    snprintf(line, size, "%s: %u %s (%u)", label, value, option == Interval ? "ms" : "kl.", initial);
  }
}

void cycleOption(Option option) { settings.cycle(option); }
void resetOptions() { settings = {}; }
#endif

void open(uint8_t city, bool uart) {
  visible = true; remote = uart;
  manualRefresh = false;
  localPreview = false;
#if defined(WEATHER_MAPS_STORMS)
  stormHour = 0;
#endif
  selected = {0, 0, 6, Layer::Clouds, city, RadarSource(settings.get(Source))};
  center(); markView();
}

void close() {
  visible = remote = dirtyView = false;
  job.cancel = true;
#if defined(WEATHER_MAPS_ANIMATION)
  resetAnimation();
#endif
#if defined(WEATHER_MAPS_BENCH)
  stressLeft = 0;
#endif
  if (phase == Idle || phase == Draw) cleanup();
}

void paint() { if (visible) { lcd->fillScreen(TFT_BLACK); dirtyHeader = true; markView(); } }

bool blocksNetwork() {
#if defined(WEATHER_MAPS_ANIM_BENCH)
  if (AnimBench::mode() != AnimBench::Off) return true;
#endif
#if defined(WEATHER_MAPS_ANIMATION)
  if (visible && (playing || historyRequested || requestedFrame)) return true;
#endif
  return phase != Idle || (visible && dirtyView);
}
bool uartMode() { return visible && remote; }
uint8_t city() { return selected.city; }

void tick(bool otaBusy) {
  if (otaBusy) {
    job.cancel = true;
#if defined(WEATHER_MAPS_ANIM_BENCH)
    if (AnimBench::mode() != AnimBench::Off) cleanup();
#endif
#if defined(WEATHER_MAPS_ANIMATION)
    if (phase == Idle) release();
    resetAnimation();
#endif
    if (phase == Ready || phase == Draw) {
#if defined(WEATHER_MAPS_BENCH)
      pendingTest = 0;
#endif
      cleanup();
    }
    return;
  }
  if (phase == Ready) {
    if (pendingTest || !visible || dirtyView) {
#if defined(WEATHER_MAPS_BENCH)
      pendingTest = 0;
#endif
      cleanup();
    }
    else {
#if defined(WEATHER_MAPS_STORMS)
      if (job.view.layer == Layer::Storms) {
        viewHttpStatus = job.httpStatus;
        if (job.storm.side) {
          storm = job.storm;
          stormView = job.view;
          const uint32_t t = time(nullptr);
          const unsigned current = t > storm.firstHour ? (t - storm.firstHour) / 3600U : 0;
          stormHour = min<unsigned>(max<unsigned>(stormHour, current), STORM_HOURS - 1);
        }
        stormRedraw = true;
        phase = Idle;
        footer();
        return;
      }
#endif
#if defined(WEATHER_MAPS_ANIMATION)
      if (job.history) {
#if defined(WEATHER_MAPS_NOWCAST)
        if (displayedEdition && displayedEdition != job.forecastEdition) {
          displayedEdition = 0;
          shownUntil = displayedFrame = displayedTiles = 0;
          lcd->fillRect(0, MAP_TOP, MAP_WIDTH, MAP_HEIGHT, LAND);
        }
        if (job.timeline.count || job.view.source == RadarSource::LibreWxr) {
          forecastBase = job.forecastBase;
          forecastEdition = job.forecastEdition;
          animation.count = 0;
        }
#endif
        if (job.timeline.count) {
          animation = job.timeline;
          animationIndex = animation.count - 1;
#if defined(WEATHER_MAPS_NOWCAST)
          while (animationIndex && editionFor(animation.items[animationIndex])) --animationIndex;
#endif
          for (unsigned i = 0; i < animation.count; ++i)
            if (animation.items[i] == displayedFrame) animationIndex = i;
          if (animation.items[animationIndex] != displayedFrame || displayedTiles != totalTiles)
            requestedFrame = animation.items[animationIndex];
        }
        if (animation.count < 2) playing = false;
        viewHttpStatus = job.httpStatus;
        phase = Idle;
        nextFrameMs = millis();
        animationControls();
        footer();
        return;
      }
#endif
      Serial.printf("[MAP] handoffMs=%lu tiles=%u/%u bytesRam=%u sd=%d\n",
                    (unsigned long)(millis() - job.readyMs), job.readyTiles, job.total, unsigned(job.ramSize), job.sd);
      phase = Draw;
      diagnosticsPrintMemory("maps", "before-decoder");
      decoder = job.frame && job.readyTiles ? makeDecoder() : nullptr;
#if defined(WEATHER_MAPS_ANIMATION)
      renderUntil = job.view.layer == Layer::Radar ? job.frame + RADAR_HISTORY_SECONDS : UINT32_MAX;
#endif
      if (decoder) prepareGeometry(job.view, job.sd);
      if (decoder) diagnosticsPrintMemory("maps", "decoder-allocated");
      nextX = job.view.x / 256; nextY = job.view.y / 256;
      displayedTiles = 0; sdUsed = job.sd; frameDrawStart = millis();
      viewHttpStatus = job.httpStatus;
      totalTftUs = totalPngUs = 0;
#if defined(WEATHER_MAPS_BENCH)
      rowBaseUs = blendUs = openUs = readUs = labelsUs = 0;
#endif
      shownProgress = UINT8_MAX;
    }
  }
  if (!visible) return;
#if defined(WEATHER_MAPS_ANIMATION)
  if (shownUntil && shownUntil <= uint32_t(time(nullptr))) {
    Serial.printf("[MAP] frame=%lu removed=expired-display\n", (unsigned long)displayedFrame);
    shownUntil = displayedFrame = displayedTiles = 0;
#if defined(WEATHER_MAPS_NOWCAST)
    displayedEdition = 0;
#endif
    lcd->fillRect(0, MAP_TOP, MAP_WIDTH, MAP_HEIGHT, LAND);
    if (phase == Draw && !drawingBase) {
      if (drawingAnimation && renderUntil > uint32_t(time(nullptr))) requestedFrame = job.frame;
      cleanup();
    }
    footer();
  }
#endif
#if defined(WEATHER_MAPS_ANIM_BENCH)
  if (dirtyView && AnimBench::mode() != AnimBench::Off) cleanup();
#endif
  if (dirtyHeader) {
    if (dirtyView) lcd->fillRect(0, MAP_TOP, MAP_WIDTH, MAP_HEIGHT, LAND);
    header(); footer();
  }
  if (phase == Draw) {
    if (dirtyView) { cleanup(); return; }
    if (drawingBase && nextRow < MAP_HEIGHT) {
      uint16_t pixels[MAP_WIDTH];
      const int end = min(MAP_HEIGHT, nextRow + 24);
      for (; nextRow < end; ++nextRow) {
        pushBackgroundRow(job.view, 0, nextRow, MAP_WIDTH, pixels);
      }
      return;
    }
    if (drawingBase) {
#if defined(WEATHER_MAPS_STORMS)
      if (selected.layer == Layer::Storms) {
        if (remote) Serial.printf("[STORM] draw grid=%u valid=%lu ms=%lu restart=%u\n", settings.get(StormGridSize),
                                  (unsigned long)stormTime(), (unsigned long)(millis() - frameDrawStart), stormReplays);
        drawingBase = false;
        phase = Idle;
        if (stormReplays) --stormReplays;
        else footer();
        return;
      }
#endif
      Serial.printf("[MAP] basemap z=%u ms=%lu local=%d\n", job.view.z,
                    (unsigned long)(millis() - frameDrawStart), localPreview);
      drawingBase = false;
      geometry.reset(); geometryCount = 0;
      phase = Idle;
      if (!localPreview) startWorker(0);
      else previewReady = true;
      footer();
      return;
    }
    if (decoder && nextY <= yLast()) {
      auto key = viewKey(job.view, job.frame
#if defined(WEATHER_MAPS_NOWCAST)
                         , job.frameEdition
#endif
      );
      key.x = nextX; key.y = nextY;
      if (renderTile(key)) ++displayedTiles;
      if (++nextX > xLast()) { nextX = job.view.x / 256; ++nextY; }
      // The completed frame updates the footer once, not once per tile.
      return;
    }
#if defined(WEATHER_MAPS_ANIM_BENCH)
    if (AnimBench::mode() != AnimBench::Off) {
      const bool ok = AnimBench::endPngFrame(displayedTiles == totalTiles, (millis() - frameDrawStart) * 1000, totalTftUs);
      drawingAnimation = false;
      phase = Idle;
      if (!ok) { Serial.println("[ANIM] incomplete frame"); cleanup(); }
      else if (AnimBench::mode() == AnimBench::Rgb) release();
      return;
    }
#endif
    displayedFrame = displayedTiles ? job.frame : 0;
    previewReady = true;
#if defined(WEATHER_MAPS_ANIMATION)
    shownUntil = displayedFrame && selected.layer == Layer::Radar ? renderUntil : 0;
    const bool late = shownUntil && shownUntil <= uint32_t(time(nullptr));
    if (late || ((drawingAnimation
#if defined(WEATHER_MAPS_LIBRE)
                  || (displayedTiles && selected.layer == Layer::Radar)
#endif
                  ) && displayedTiles != totalTiles)) {
      Serial.printf("[MAP] frame=%lu rejected=%s-draw\n", (unsigned long)job.frame, late ? "expiry" : "incomplete");
      lcd->fillRect(0, MAP_TOP, MAP_WIDTH, MAP_HEIGHT, LAND);
      shownUntil = displayedFrame = displayedTiles = 0;
    }
#if defined(WEATHER_MAPS_NOWCAST)
    displayedEdition = displayedFrame ? job.frameEdition : 0;
#endif
    if (drawingAnimation) {
      drawingAnimation = false;
      if (displayedTiles != totalTiles) {
#if defined(WEATHER_MAPS_NOWCAST)
        for (unsigned i = 0; i < animation.count; ++i) if (animation.items[i] == job.frame) animation.expiry[i] = 0;
#else
        resetAnimation();
#endif
        viewHttpStatus = 0;
      }
      footer();
      if (profileFrame) {
        const auto mem = diagnosticMemory();
        Serial.printf("[PLAY] frame=%lu tiles=%u/%u start=%lu ms=%lu set=%u sdUs=%lu pngUs=%lu alphaUs=%lu tftUs=%lu heapMin=%lu blocks=%lu files=%u/%u source=%s kind=%s\n",
                      (unsigned long)displayedFrame, displayedTiles, totalTiles, (unsigned long)frameDrawStart,
                      (unsigned long)(millis() - frameDrawStart), settings.get(Interval), (unsigned long)playbackReadUs,
                      (unsigned long)playbackDecodeUs, (unsigned long)playbackAlphaUs, (unsigned long)totalTftUs,
                      (unsigned long)mem.minimum, (unsigned long)mem.largestInternal, playbackFiles, playbackFilesPeak,
                      radarProvider(selected.source).name,
#if defined(WEATHER_MAPS_NOWCAST)
                      displayedEdition ? "forecast" :
#endif
                      "observation");
      }
      profileFrame = false;
      if (!playing) { release(); unmountCache(); animationControls(); }
      phase = Idle;
      nextFrameMs = frameDrawStart + settings.get(Interval);
      return;
    }
#endif
    release();
    diagnosticsPrintMemory("maps", "buffers-released", millis() - frameDrawStart);
    phase = Idle;
    Serial.printf("[MAP] viewport tiles=%u/%u fetchMs=%lu renderMs=%lu tileDecodeDrawUs=%llu tileTftUs=%llu\n",
                  displayedTiles, totalTiles, (unsigned long)job.elapsedMs, (unsigned long)(millis() - frameDrawStart),
                  (unsigned long long)totalPngUs, (unsigned long long)totalTftUs);
    footer();
#if defined(WEATHER_MAPS_BENCH)
    Serial.printf("[MAP] render breakdown us: open=%lu read=%lu base=%lu alpha=%lu labels=%lu pngFiles=%u\n",
                  (unsigned long)openUs, (unsigned long)readUs, (unsigned long)rowBaseUs,
                  (unsigned long)blendUs, (unsigned long)labelsUs, openPngFiles);
    if (stressLeft) {
      if (displayedTiles == totalTiles && sdUsed && !openPngFiles) { ++stressPass; --stressLeft; }
      else stressLeft = 0;
      if (stressPass % 10 == 0 || !stressLeft) {
        Serial.printf("[MAP] cache stress %u/100 remaining=%u pngFiles=%u\n", stressPass, stressLeft, openPngFiles);
      }
      if (stressLeft) markView();
    }
#endif
  } else if (phase == Net) {
    const auto progress = job.progress.load();
    if (progress != shownProgress) { shownProgress = progress; footer(); }
  } else if (dirtyView && millis() - viewChanged > 180) {
    dirtyView = false;
#if defined(WEATHER_MAPS_ANIMATION)
    release();
#endif
    if (selected.layer == Layer::Storms) {
#if defined(WEATHER_MAPS_STORMS)
      const uint32_t stamp = time(nullptr);
      if (remote && !settings.get(Storms)) Serial.println("[STORM] disabled, no request");
      stormFetchPending = settings.get(Storms) && !localPreview && !stormOffline &&
                          (manualRefresh || !stormMatches() || storm.freshUntil <= stamp);
      if (stormMatches() && !storm.freshUntil && !stormOffline) storm = {};
      manualRefresh = false;
      if (remote && stormMatches()) Serial.printf("[STORM] RAM cache grid=%u\n", settings.get(StormGridSize));
      startStormDraw();
      footer();
#else
      lcd->fillRect(0, MAP_TOP, MAP_WIDTH, MAP_HEIGHT, LAND); footer();
#endif
    } else {
      totalTiles = ((selected.x + MAP_WIDTH - 1) / 256 - selected.x / 256 + 1) *
                   ((selected.y + MAP_HEIGHT - 1) / 256 - selected.y / 256 + 1);
      job.view = selected;
      prepareGeometry(job.view, false);
      preparePlaces(job.view);
      nextRow = 0;
      frameDrawStart = millis();
      drawingBase = true;
      phase = Draw;
      footer();
    }
  }
#if defined(WEATHER_MAPS_STORMS)
  else if (selected.layer == Layer::Storms && phase == Idle && !dirtyView) {
    if (stormReplays || stormRedraw) {
      stormRedraw = false;
      startStormDraw();
    } else if (settings.get(Storms) && stormFetchPending && (!stormNextFetch || int32_t(millis() - stormNextFetch) >= 0)) {
      stormFetchPending = false;
      stormNextFetch = millis() + 60000;
      geometry.reset(); geometryCount = 0;
      startWorker(0);
      footer();
    } else if (millis() / 60000 != footerMinute) {
      const uint32_t t = time(nullptr);
      if (stormMatches() && t >= storm.firstHour + STORM_HOURS * 3600U) {
        storm = {};
        stormRedraw = true;
      }
      footer();
    }
  }
#endif
#if defined(WEATHER_MAPS_ANIM_BENCH)
  else if (AnimBench::mode() != AnimBench::Off) benchmarkTick();
#endif
#if defined(WEATHER_MAPS_ANIMATION)
  else if (!dirtyView && (playing || historyRequested || requestedFrame)) animationTick();
#endif
  else if (phase == Idle && displayedFrame && millis() / 60000 != footerMinute) {
    footer();
  }
}

bool command(char key, uint8_t activeCities) {
  if (key == '?') Serial.println(COMMANDS);
  if (!visible) return false;
#if defined(WEATHER_MAPS_STORMS)
  if (selected.layer == Layer::Storms) {
    if (key == 'u' || key == 'i') {
      const int next = constrain(int(stormHour) + (key == 'i' ? 1 : -1), 0, int(STORM_HOURS) - 1);
      if (stormMatches() && next != stormHour) {
        stormHour = next;
        stormRedraw = true;
        footer();
      }
      return false;
    }
    if (remote && (key == '4' || key == '6' || key == '8')) {
      if (settings.get(Storms) && settings.get(StormGridSize) != key - '0') {
        while (settings.get(StormGridSize) != key - '0') settings.cycle(StormGridSize);
        stormHour = 0; markView();
      }
      return false;
    }
    if (remote && key == 'T' && phase == Idle && stormMatches() && !stormFetchPending) {
      stormReplays = 100;
      return false;
    }
    if (remote && key == 'O') { stormOffline = !stormOffline; markView(); return false; }
  }
#endif
#if defined(WEATHER_MAPS_LIBRE)
  if ((key == 'e' || key == 'E') && selected.layer == Layer::Radar) {
    changeRadarSource();
    return false;
  }
#endif
  if (key == 'x') return true;
#if defined(WEATHER_MAPS_ANIM_BENCH)
  if (key == 'B' && selected.layer == Layer::Radar) {
    if (AnimBench::mode() != AnimBench::Off) { cleanup(); markView(); }
    else if (phase == Idle && !dirtyView) {
      resetAnimation();
      release();
      if (!mountCache()) return false;
      prepareGeometry(selected, true);
      decoder = makeDecoder();
      if (!decoder || !AnimBench::start(selected, geometryTag)) { cleanup(); return false; }
      displayedFrame = displayedTiles = 0;
      lcd->fillRect(0, BAR + 64, MAP_WIDTH, 32, TFT_BLACK);
      text("Test syntetyczny A/B", 8, BAR + 64, TFT_YELLOW, false);
      diagnosticsPrintMemory("animation", "ready");
    }
    return false;
  }
  if (AnimBench::mode() != AnimBench::Off && strchr("PH[]S", key)) return false;
#endif
#if defined(WEATHER_MAPS_ANIMATION)
  if (key == 'J' && remote) {
    Serial.printf("[PLAY] probe up=%lu state=%u\n", (unsigned long)millis(), unsigned(phase.load()));
    return false;
  }
  if (strchr("PH[]S", key) && hasAnimation()) {
    if (key == 'P') {
      playing = !playing;
      if (playing && animation.count < 2) historyRequested = true;
      if (!playing) {
        historyRequested = false;
        if (phase == Net && job.history) job.cancel = true;
        if (phase == Idle) release();
      }
    } else if (key == 'H') historyRequested = true;
    else if (key == 'S') settings.cycle(Interval);
    else if (animation.count) {
      playing = false;
      animationIndex = (animationIndex + animation.count + (key == ']' ? 1 : -1)) % animation.count;
      requestedFrame = animation.items[animationIndex];
    } else historyRequested = true;
    animationControls();
    return false;
  }
#endif
#if defined(WEATHER_MAPS_BENCH)
  if (stressLeft) return false;
#endif
  switch (key) {
    case 'c': case 'r': case 'b': {
      const auto layer = key == 'c' ? Layer::Clouds : key == 'r' ? Layer::Radar : Layer::Storms;
      if (selected.layer != layer) {
#if defined(WEATHER_MAPS_STORMS)
        if (layer == Layer::Storms) stormHour = 0;
#endif
        selected.layer = layer;
        markView();
      }
      return false;
    }
    case '+': case '-': {
      zoomAt(key == '+' ? 1 : -1, MAP_WIDTH / 2, MAP_HEIGHT / 2);
      return false;
    }
    case 'w': selected.y -= 80; break;
    case 'a': selected.x -= 80; break;
    case 's': selected.y += 80; break;
    case 'd': selected.x += 80; break;
    case '1': case '2': case '3':
      if (key - '1' >= activeCities) return false;
      selected.city = key - '1'; center(); break;
    case 'g': center(); break;
    case 'l':
      if (!remote) return false;
      localPreview = !localPreview;
      break;
    case 'f':
#if defined(WEATHER_MAPS_STORMS)
      if (selected.layer == Layer::Storms && !settings.get(Storms)) return false;
#endif
      if (lastRefresh && millis() - lastRefresh < 15000) return false;
      lastRefresh = millis(); manualRefresh = true; break;
#if defined(WEATHER_MAPS_BENCH)
    case 'p':
      if (phase == Idle) installBenchGeometry();
      return false;
    case 'o': offlineBench = !offlineBench; break;
    case 'n':
      if (phase != Idle || localPreview || !sdUsed || !totalTiles || displayedTiles != totalTiles) {
        Serial.println("[MAP] cache stress: wymagany pelny widok z SD");
        return false;
      }
      stressPass = 0; stressLeft = 100;
      break;
    case 'k': case 'v':
      if (phase == Idle) { pendingTest = key; if (!startWorker(key)) pendingTest = 0; }
      return false;
    case 't':
      if (phase == Idle) bench100();
      return false;
#endif
    default: return false;
  }
  clamp(selected);
  markView();
  return false;
}

bool touch(const GestureEvent &g) {
  if (g.y >= MAP_TOP && g.y < BAR
#if !defined(WEATHER_MAPS_STORMS)
                       && selected.layer != Layer::Storms
#endif
  ) {
    if (g.kind == GestureKind::Zoom) zoomAt(g.zoom, g.x, g.y - MAP_TOP);
    if (g.kind == GestureKind::Drag && (g.dx || g.dy)) {
      selected.x -= g.dx;
      selected.y -= g.dy;
      clamp(selected);
      markView();
    }
  }
  if (g.kind != GestureKind::Tap) return false;
#if defined(WEATHER_MAPS_ANIMATION)
  if (hasAnimation()) for (const auto &btn : ANIMATION_BUTTONS) {
    const auto hit = [&](int x, int y) { return x >= btn.x && x < btn.x + btn.w && y >= btn.y && y < btn.y + 27; };
    if (hit(g.x, g.y) && hit(g.x + g.dx, g.y + g.dy)) return command(btn.action, 3);
  }
#endif
  const auto hit = [&](const Button &b, int x, int y) {
    return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + 28;
  };
#if defined(WEATHER_MAPS_STORMS)
  if (selected.layer == Layer::Storms) for (const auto &btn : STORM_HOUR)
    if (hit(btn, g.x, g.y) && hit(btn, g.x + g.dx, g.y + g.dy)) return command(btn.action, 3);
#endif
#if defined(WEATHER_MAPS_LIBRE)
  if (selected.layer == Layer::Radar) {
    const auto btn = sourceButton();
    if (hit(btn, g.x, g.y) && hit(btn, g.x + g.dx, g.y + g.dy)) return command('E', 3);
  }
#endif
  for (auto btn : BUTTONS) {
#if defined(WEATHER_MAPS_LIBRE)
    btn = radarButton(btn);
#endif
    if (hit(btn, g.x, g.y) && hit(btn, g.x + g.dx, g.y + g.dy)) return command(btn.action, 3);
  }
  return false;
}
}
#endif
