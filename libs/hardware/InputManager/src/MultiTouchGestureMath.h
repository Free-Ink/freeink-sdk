#pragma once

#include <cmath>
#include <cstdint>

namespace freeink::input_detail {

struct GesturePoint {
  int32_t x;
  int32_t y;
};

struct RotationResult {
  float degrees = 0.0f;
  uint16_t centerX = 0;
  uint16_t centerY = 0;
};

struct PinchResult {
  float scale = 1.0f;
  uint16_t centerX = 0;
  uint16_t centerY = 0;
};

inline int64_t separationSquared(const GesturePoint& first, const GesturePoint& second) {
  const int64_t dx = static_cast<int64_t>(second.x) - first.x;
  const int64_t dy = static_cast<int64_t>(second.y) - first.y;
  return dx * dx + dy * dy;
}

inline bool hasRotationScale(const GesturePoint& startFirst, const GesturePoint& startSecond,
                             const GesturePoint& currentFirst, const GesturePoint& currentSecond) {
  constexpr int64_t scalePercentSq = 100LL * 100LL;
  constexpr int64_t minScalePercentSq = 80LL * 80LL;
  constexpr int64_t maxScalePercentSq = 120LL * 120LL;
  const int64_t startSeparationSq = separationSquared(startFirst, startSecond);
  const int64_t currentSeparationSq = separationSquared(currentFirst, currentSecond);
  return currentSeparationSq * scalePercentSq >= startSeparationSq * minScalePercentSq &&
         currentSeparationSq * scalePercentSq <= startSeparationSq * maxScalePercentSq;
}

// A large spacing change only looks like a pinch while the axis stays nearly
// straight (~14 degrees). Use dot/cross here to avoid trigonometry per sample.
inline bool looksLikeMetalioScaleChange(const GesturePoint& startFirst, const GesturePoint& startSecond,
                                        const GesturePoint& currentFirst, const GesturePoint& currentSecond) {
  if (hasRotationScale(startFirst, startSecond, currentFirst, currentSecond)) return false;
  const int64_t sx = static_cast<int64_t>(startSecond.x) - startFirst.x;
  const int64_t sy = static_cast<int64_t>(startSecond.y) - startFirst.y;
  const int64_t cx = static_cast<int64_t>(currentSecond.x) - currentFirst.x;
  const int64_t cy = static_cast<int64_t>(currentSecond.y) - currentFirst.y;
  const int64_t cross = sx * cy - sy * cx;
  const int64_t dot = sx * cx + sy * cy;
  return dot >= 0 && (cross < 0 ? -cross : cross) * 4 <= dot;
}

template <bool metalio = false>
inline bool classifyRotation(const GesturePoint& startFirst, const GesturePoint& startSecond,
                             const GesturePoint& endFirst, const GesturePoint& endSecond, RotationResult& result) {
  constexpr int64_t minSeparationPxSq = 60LL * 60LL;
  constexpr float minRotationDegrees = 20.0f;
  constexpr double radiansToDegrees = 57.295779513082320876;

  const int64_t startDx = static_cast<int64_t>(startSecond.x) - startFirst.x;
  const int64_t startDy = static_cast<int64_t>(startSecond.y) - startFirst.y;
  const int64_t endDx = static_cast<int64_t>(endSecond.x) - endFirst.x;
  const int64_t endDy = static_cast<int64_t>(endSecond.y) - endFirst.y;
  const int64_t startSeparationSq = separationSquared(startFirst, startSecond);
  const int64_t endSeparationSq = separationSquared(endFirst, endSecond);

  if (startSeparationSq < minSeparationPxSq || endSeparationSq < minSeparationPxSq) return false;
  const bool insideOriginalScale = hasRotationScale(startFirst, startSecond, endFirst, endSecond);
  if constexpr (!metalio) {
    if (!insideOriginalScale) return false;
  }

  // Panel coordinates use a downward-positive Y axis, so a positive cross
  // product is a clockwise visual rotation.
  const int64_t cross = startDx * endDy - startDy * endDx;
  const int64_t dot = startDx * endDx + startDy * endDy;
  const float degrees =
      static_cast<float>(std::atan2(static_cast<double>(cross), static_cast<double>(dot)) * radiansToDegrees);
  const float absDegrees = std::fabs(degrees);
  if constexpr (metalio) {
    if (absDegrees < 17.0f) return false;  // Keep clear of pinch's 15-degree ceiling.
    if (absDegrees < minRotationDegrees || !insideOriginalScale) {
      // For a mixed gesture, angular travel must clearly outweigh spacing
      // change. Keep an absolute cap so a large pinch can't count as a twist.
      constexpr int64_t percentSq = 100LL * 100LL;
      if (endSeparationSq * percentSq < startSeparationSq * 70 * 70 ||
          endSeparationSq * percentSq > startSeparationSq * 130 * 130) {
        return false;
      }
      const double scale = std::sqrt(static_cast<double>(endSeparationSq) / startSeparationSq);
      if (absDegrees < 1.5 * std::fabs(scale - 1.0) * radiansToDegrees) return false;

      // Smaller twists must also be local. A gentle one-finger pivot fits,
      // but a page/brightness swipe with a little angle drift shouldn't turn.
      const int64_t centerDx = static_cast<int64_t>(endFirst.x) + endSecond.x - startFirst.x - startSecond.x;
      const int64_t centerDy = static_cast<int64_t>(endFirst.y) + endSecond.y - startFirst.y - startSecond.y;
      if (centerDx * centerDx + centerDy * centerDy > startSeparationSq) return false;
    }
  } else if (absDegrees < minRotationDegrees) {
    return false;
  }

  result.degrees = degrees;
  result.centerX =
      static_cast<uint16_t>((static_cast<int64_t>(startFirst.x) + startSecond.x + endFirst.x + endSecond.x) / 4);
  result.centerY =
      static_cast<uint16_t>((static_cast<int64_t>(startFirst.y) + startSecond.y + endFirst.y + endSecond.y) / 4);
  return true;
}

inline bool classifyPinch(const GesturePoint& startFirst, const GesturePoint& startSecond, const GesturePoint& endFirst,
                          const GesturePoint& endSecond, PinchResult& result) {
  constexpr int64_t minSeparationPxSq = 60LL * 60LL;
  constexpr int64_t scalePercentSq = 100LL * 100LL;
  constexpr int64_t minPinchPercentSq = 80LL * 80LL;
  constexpr int64_t maxPinchPercentSq = 120LL * 120LL;
  constexpr float maxRotationDegrees = 15.0f;
  constexpr double radiansToDegrees = 57.295779513082320876;

  const int64_t startDx = static_cast<int64_t>(startSecond.x) - startFirst.x;
  const int64_t startDy = static_cast<int64_t>(startSecond.y) - startFirst.y;
  const int64_t endDx = static_cast<int64_t>(endSecond.x) - endFirst.x;
  const int64_t endDy = static_cast<int64_t>(endSecond.y) - endFirst.y;
  const int64_t startSeparationSq = separationSquared(startFirst, startSecond);
  const int64_t endSeparationSq = separationSquared(endFirst, endSecond);

  if (startSeparationSq < minSeparationPxSq || endSeparationSq < minSeparationPxSq) return false;

  const bool pinchedIn = endSeparationSq * scalePercentSq <= startSeparationSq * minPinchPercentSq;
  const bool pinchedOut = endSeparationSq * scalePercentSq >= startSeparationSq * maxPinchPercentSq;
  if (!pinchedIn && !pinchedOut) return false;

  const int64_t cross = startDx * endDy - startDy * endDx;
  const int64_t dot = startDx * endDx + startDy * endDy;
  const float degrees =
      static_cast<float>(std::atan2(static_cast<double>(cross), static_cast<double>(dot)) * radiansToDegrees);
  if (std::fabs(degrees) > maxRotationDegrees) return false;

  result.scale =
      static_cast<float>(std::sqrt(static_cast<double>(endSeparationSq) / static_cast<double>(startSeparationSq)));
  result.centerX =
      static_cast<uint16_t>((static_cast<int64_t>(startFirst.x) + startSecond.x + endFirst.x + endSecond.x) / 4);
  result.centerY =
      static_cast<uint16_t>((static_cast<int64_t>(startFirst.y) + startSecond.y + endFirst.y + endSecond.y) / 4);
  return true;
}

}  // namespace freeink::input_detail
