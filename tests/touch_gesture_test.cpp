#include "touch_gesture.h"
#include "weather_map_http_policy.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

int main() {
  static_assert(WeatherMaps::terminalHttp(401) && WeatherMaps::terminalHttp(403) && WeatherMaps::terminalHttp(429), "terminal responses");
  static_assert(!WeatherMaps::terminalHttp(200) && !WeatherMaps::terminalHttp(-1) && !WeatherMaps::terminalHttp(503), "normal retry policy");
  TouchGesture g;
  uint32_t t = 0;
  auto frame = [&](TouchPoint a) { return g.update(t += 10, TouchSample::Frame, &a, 1); };
  auto pair = [&](TouchPoint a, TouchPoint b) {
    const TouchPoint p[] = {a, b};
    return g.update(t += 10, TouchSample::Frame, p, 2);
  };
  auto end = [&] { return g.update(t += 10, TouchSample::Frame, nullptr, 0); };
  const TouchPoint a{100, 160, 1}, b{200, 160, 2};

  assert(frame(a).kind == GestureKind::None);
  assert(g.tracking(t));
  assert(!g.tracking(t + 200));
  const auto loneTap = end();
  assert(loneTap.kind == GestureKind::Tap && !loneTap.verifiedTap && !g.tracking(t));
  frame(a);
  frame({101, 162, a.id});
  const auto tap = end();
  assert(tap.kind == GestureKind::Tap && tap.verifiedTap && weatherCityStep(tap) == 0);

  frame(a);
  t += 160;  // A blocking draw between reads can hide motion.
  frame(a);
  assert(!end().verifiedTap);
  frame(a);
  frame(a);
  t += 160;
  assert(!end().verifiedTap);
  frame(a);
  assert(g.update(t += 650, TouchSample::Unchanged, &a, 1).kind == GestureKind::Hold);
  assert(!g.tracking(t));
  assert(g.update(t += 650, TouchSample::Unchanged, &a, 1).kind == GestureKind::None);
  assert(end().kind == GestureKind::None);

  for (auto target : {TouchPoint{25, 167, 1}, TouchPoint{245, 160, 1}, TouchPoint{131, 295, 1}}) {
    frame(a);
    assert(frame(target).kind == GestureKind::None);
    const auto drag = end();
    assert(drag.kind == GestureKind::Drag && drag.x == a.x && drag.y == a.y);
    assert(drag.dx == int(target.x) - a.x && drag.dy == int(target.y) - a.y);
    assert(!drag.verifiedTap);
    assert(weatherCityStep(drag) == (target.x == 25 ? 1 : target.x == 245 ? -1 : 0));
    assert(end().kind == GestureKind::None);
  }

  frame(a);
  frame({59, 184, a.id});
  assert(weatherCityStep(end()) == 1);  // Short, slightly diagonal.
  frame(a);
  frame({59, 190, a.id});
  assert(weatherCityStep(end()) == 0);

  frame(a);
  frame({20, 160, 1});
  pair(a, b);
  assert(pair({220, 160, 2}, {80, 160, 1}).kind == GestureKind::None); // IDs reordered.
  assert(frame(b).kind == GestureKind::None);
  assert(frame({285, 290, 2}).kind == GestureKind::None);
  const auto zoomIn = end();
  assert(zoomIn.kind == GestureKind::Zoom && zoomIn.zoom == 1 && zoomIn.x == 150 && zoomIn.y == 160);
  assert(end().kind == GestureKind::None);

  pair(a, b);
  pair({110, 160, 1}, {185, 160, 2});
  const auto zoomOut = end();
  assert(zoomOut.kind == GestureKind::Zoom && zoomOut.zoom == -1);

  pair(a, b);
  pair({90, 160, 1}, {215, 160, 2});
  pair({92, 160, 1}, {207, 160, 2}); // Still beyond the release threshold.
  assert(end().kind == GestureKind::Zoom);
  pair(a, b);
  pair({90, 160, 1}, {215, 160, 2});
  pair({96, 160, 1}, {202, 160, 2});
  assert(end().kind == GestureKind::None);
  pair(a, b);
  pair(a, {280, 160, 3});
  assert(end().kind == GestureKind::None);

  assert(touchSampleStatus(0x00) == TouchSample::Unchanged);
  assert(touchSampleStatus(0x80) == TouchSample::Frame);
  assert(touchSampleStatus(0x85) == TouchSample::Frame);
  for (auto status : {uint8_t(0x86), uint8_t(0x8f)}) {
    frame(a);
    assert(touchSampleStatus(status) == TouchSample::Error);
    assert(g.update(t += 10, touchSampleStatus(status), nullptr, 0).kind == GestureKind::None);
    assert(frame(a).kind == GestureKind::None);
    assert(end().kind == GestureKind::None);
  }
  frame(a);
  assert(g.update(t += 10, TouchSample::Frame, nullptr, 6).kind == GestureKind::None);
  assert(end().kind == GestureKind::None);
  pair(a, b);
  pair({70, 160, 1}, {220, 160, 2});
  assert(g.update(t += 10, TouchSample::Error, nullptr, 0).kind == GestureKind::None);
  assert(end().kind == GestureKind::None);
  frame(a);
  assert(end().kind == GestureKind::Tap);
  std::puts("Touch gesture sequences: PASS");
}
