// Declares the render views a frame can draw: the Game view the pipeline
// always owns (the gameplay camera; the player's window or the editor's
// Game panel), the editor's Scene view (its own camera, size and
// overlays), and a view nobody sees, which draws a kind of thing before
// the other two have to. Each view keeps its own targets and history;
// programs, shadow atlases and environment maps are shared.

#pragma once

#include <cstddef>
#include <cstdint>

namespace engine::renderer {

/// Identifies one render view. Game is always index 0.
enum class RenderViewId : std::uint8_t {
  Game = 0,
  Scene = 1,
  /// Shown nowhere: drawn only so that the device makes the pipelines its
  /// draws need. Small, so its pixels cost next to nothing.
  Warmup = 2,
};

/// Number of views a frame can render.
inline constexpr std::size_t kMaxRenderViews = 3U;

/// The storage index of a view.
constexpr std::size_t render_view_index(RenderViewId id) noexcept {
  return static_cast<std::size_t>(id);
}

/// What the view at storage index `index` is called where its passes are
/// listed (GpuPassLabel::view); static storage.
constexpr const char *render_view_name(std::size_t index) noexcept {
  constexpr const char *kNames[] = {"game", "scene", "warm-up"};
  static_assert(sizeof(kNames) / sizeof(kNames[0]) == kMaxRenderViews);
  return (index < kMaxRenderViews) ? kNames[index] : "view";
}

} // namespace engine::renderer
