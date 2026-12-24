// Declares StartupHold, which keeps a player's first scene from being seen,
// heard or simulated until it can be drawn as it will look. Shown at once, a
// game would open on a scene whose meshes appear one after another, and
// would stall wherever the driver has yet to compile a pipeline.

#pragma once

#include <cstdint>

namespace engine::runtime {

/// What one held frame ended with.
struct StartupFrame final {
  /// Whether part of the scene is still to come.
  bool loading = false;
  /// Whether the device has the pipelines the scene draws with, and how many
  /// kinds of draw are known to wait for theirs (pipeline_warmup.h).
  bool drawsReady = false;
  std::uint32_t kindsWaiting = 0U;
  /// Wall-clock seconds since the frame before it began.
  double seconds = 0.0;
};

/// The hold of one run, which holds at most once. Main thread; cannot fail
/// and allocates nothing.
class StartupHold final {
public:
  /// How long a scene is held back at most, in seconds, unless a run asks
  /// for another limit (app.startup_hold): a game that shows late and
  /// unfinished still beats one that never shows.
  static constexpr float kDefaultMaxSeconds = 10.0F;

  /// Holds from here on, for `maxSeconds` at most.
  void begin(double maxSeconds) noexcept {
    m_holds = true;
    m_maxSeconds = maxSeconds;
  }
  /// Whether the scene is held back now.
  bool holds() const noexcept { return m_holds; }
  /// The frames held, which nobody saw.
  std::uint32_t frames() const noexcept { return m_frames; }

  /// Takes what a frame ended with, once at the end of each. True when the
  /// hold ends with that frame: nothing was left to come, or its time is up,
  /// and then the log warns of what is missing. False while it goes on, and
  /// for every frame outside a hold.
  bool end_frame(const StartupFrame &frame) noexcept;

private:
  bool m_holds = false;
  std::uint32_t m_frames = 0U;
  double m_seconds = 0.0;
  double m_maxSeconds = 0.0;
};

} // namespace engine::runtime
