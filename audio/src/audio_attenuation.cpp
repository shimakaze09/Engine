// Implements the inverse-distance attenuation model audio.h declares
// (distance_gain and its inverse, distance_at_gain): the numbers the mixer
// is configured with, as pure functions a caller can ask without a sound.

#include "engine/audio/audio.h"

#include <cmath>
#include <limits>

namespace engine::audio {

float distance_gain(float distance, const PlayParams &params) noexcept {
  if (!std::isfinite(distance) || (distance <= params.minDistance)) {
    return 1.0F;
  }
  if (!std::isfinite(params.minDistance) || (params.minDistance <= 0.0F) ||
      !std::isfinite(params.rolloff) || (params.rolloff < 0.0F)) {
    return 1.0F;
  }
  return params.minDistance /
         (params.minDistance +
          (params.rolloff * (distance - params.minDistance)));
}

float distance_at_gain(float gain, const PlayParams &params) noexcept {
  constexpr float kNever = std::numeric_limits<float>::infinity();
  if (!std::isfinite(params.minDistance) || (params.minDistance <= 0.0F) ||
      !std::isfinite(params.rolloff) || (params.rolloff <= 0.0F) ||
      !(gain > 0.0F)) {
    return kNever;
  }
  if (gain >= 1.0F) {
    return params.minDistance;
  }
  // gain = m / (m + r (d - m))  =>  d = m + (m / gain - m) / r.
  return params.minDistance +
         (((params.minDistance / gain) - params.minDistance) / params.rolloff);
}

} // namespace engine::audio
