#include "touch_gesture.h"

namespace {
constexpr uint32_t HOLD_MS = 650;
constexpr int MOVE_PX = 12;
constexpr uint32_t TAP_MAX_SAMPLE_GAP_MS = 90;
constexpr uint32_t TRACKING_TIMEOUT_MS = 120;
constexpr int CITY_SWIPE_PX = 40;
constexpr uint32_t MIN_PINCH_SQUARED = 24 * 24;
}

int8_t weatherCityStep(const GestureEvent &event) {
  if (event.kind != GestureKind::Drag) return 0;
  const int dx = event.dx < 0 ? -int(event.dx) : event.dx;
  const int dy = event.dy < 0 ? -int(event.dy) : event.dy;
  return dx >= CITY_SWIPE_PX && dx * 2 >= dy * 3 ? (event.dx < 0 ? 1 : -1) : 0;
}

bool TouchGesture::tracking(uint32_t now) const {
  // A stale contact must not pause weather updates indefinitely.
  return (state_ == Press || state_ == Drag) && now - lastPosition_ <= TRACKING_TIMEOUT_MS;
}

GestureEvent TouchGesture::update(uint32_t now, TouchSample sample, const TouchPoint *p, uint8_t n) {
  if (sample == TouchSample::Error || n > TOUCH_MAX_POINTS) {
    state_ = Canceled;
    return {};
  }
  if (sample == TouchSample::Unchanged) {
    if (state_ != Press || now - started_ < HOLD_MS) return {};
    state_ = Held;
    return {GestureKind::Hold, x_, y_, 0, 0, 0, false};
  }
  if (!n) {
    const State ended = state_;
    reset();
    if ((ended == Pinch || ended == PinchTail) && zoom_) return {GestureKind::Zoom, x_, y_, 0, 0, zoom_, false};
    if (ended == Drag) return {GestureKind::Drag, x_, y_, dx_, dy_, 0, false};
    if (ended == Press && now - started_ < HOLD_MS) {
      // A missed swipe can look like just one point followed by release.
      const bool verified = sampledTwice_ && !missedSamples_ && now - lastPosition_ <= TAP_MAX_SAMPLE_GAP_MS;
      return {GestureKind::Tap, x_, y_, dx_, dy_, 0, verified};
    }
    return {};
  }
  if (state_ == Canceled) return {};
  if (n > 2 || (n == 2 && p[0].id == p[1].id)) {
    state_ = Canceled;
    return {};
  }
  if (state_ == PinchTail) return {};
  if (n == 2) {
    const int32_t dx = int32_t(p[0].x) - p[1].x, dy = int32_t(p[0].y) - p[1].y;
    // The driver only passes panel coordinates. Bound the calculation for synthetic input too.
    if (dx <= -4096 || dx >= 4096 || dy <= -4096 || dy >= 4096) {
      state_ = Canceled;
      return {};
    }
    const uint32_t d = dx * dx + dy * dy;
    if (state_ != Pinch) {
      if (state_ == Held) { state_ = Canceled; return {}; }
      state_ = Pinch;
      first_ = p[0].id;
      second_ = p[1].id;
      x_ = (uint32_t(p[0].x) + p[1].x) / 2;
      y_ = (uint32_t(p[0].y) + p[1].y) / 2;
      distance_ = 0;
      zoom_ = 0;
    } else if (!((first_ == p[0].id && second_ == p[1].id) || (first_ == p[1].id && second_ == p[0].id))) {
      state_ = Canceled;
      return {};
    }
    if (!distance_) {
      if (d >= MIN_PINCH_SQUARED) distance_ = d;
      return {};
    }
    // Start at +25% / -20%; cancel the pending step closer to the original span.
    if (d * 16 >= distance_ * 25) zoom_ = 1;
    else if (d * 25 <= distance_ * 16) zoom_ = -1;
    else if ((zoom_ > 0 && d * 64 < distance_ * 81) || (zoom_ < 0 && d * 81 > distance_ * 64)) zoom_ = 0;
    return {};
  }
  if (state_ == Pinch) { state_ = PinchTail; return {}; }
  if (state_ == Idle) {
    state_ = Press;
    started_ = lastPosition_ = now;
    sampledTwice_ = missedSamples_ = false;
    x_ = p[0].x;
    y_ = p[0].y;
    first_ = p[0].id;
    dx_ = dy_ = 0;
  } else if (state_ == Press || state_ == Drag) {
    if (first_ != p[0].id) { state_ = Canceled; return {}; }
    sampledTwice_ = true;
    if (now - lastPosition_ > TAP_MAX_SAMPLE_GAP_MS) missedSamples_ = true;
    lastPosition_ = now;
    dx_ = int32_t(p[0].x) - x_;
    dy_ = int32_t(p[0].y) - y_;
    if (dx_ >= MOVE_PX || dx_ <= -MOVE_PX || dy_ >= MOVE_PX || dy_ <= -MOVE_PX) state_ = Drag;
    else if (state_ == Press && now - started_ >= HOLD_MS) {
      state_ = Held;
      return {GestureKind::Hold, x_, y_, dx_, dy_, 0, false};
    }
  }
  return {};
}
