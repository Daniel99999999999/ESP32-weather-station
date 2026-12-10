#pragma once

#include <stdint.h>

struct TouchPoint {
  uint16_t x, y;
  uint8_t id;
};

enum class TouchSample : uint8_t { Unchanged, Frame, Error };
constexpr uint8_t TOUCH_MAX_POINTS = 5;

constexpr TouchSample touchSampleStatus(uint8_t status) {
  return !(status & 0x80) ? TouchSample::Unchanged :
         (status & 0x0f) <= TOUCH_MAX_POINTS ? TouchSample::Frame : TouchSample::Error;
}

enum class GestureKind : uint8_t { None, Tap, Hold, Drag, Zoom };

struct GestureEvent {
  GestureKind kind;
  uint16_t x, y;
  int16_t dx, dy;
  int8_t zoom;
  bool verifiedTap;
};

// Negative displacement advances the city; diagonal movement is not a swipe.
int8_t weatherCityStep(const GestureEvent &event);

class TouchGesture {
public:
  GestureEvent update(uint32_t now, TouchSample sample, const TouchPoint *points, uint8_t count);
  bool tracking(uint32_t now) const;
  void reset() { state_ = Idle; }
private:
  enum State : uint8_t { Idle, Press, Drag, Held, Pinch, PinchTail, Canceled } state_ = Idle;
  uint32_t started_ = 0, distance_ = 0, lastPosition_ = 0;
  uint16_t x_ = 0, y_ = 0;
  int16_t dx_ = 0, dy_ = 0;
  uint8_t first_ = 0, second_ = 0;
  int8_t zoom_ = 0;
  bool sampledTwice_ = false, missedSamples_ = false;
};
