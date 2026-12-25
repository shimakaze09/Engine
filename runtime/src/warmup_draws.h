// Declares WarmupDraws, the draw lists the pipeline warm-up gives the
// renderer's Warmup view. The passes draw an object either alone or, with
// others like it, in one instanced draw, which is a pipeline of its own, so
// every kind of draw goes in as one draw alone and two that batch.

#pragma once

#include <array>
#include <cstddef>

#include "draw_kind_scan.h"
#include "engine/renderer/command_buffer_builder.h"
#include "engine/renderer/mesh_loader.h"

namespace engine::runtime {

/// The draws of up to kMaxKinds kinds, in fixed storage, ordered as the
/// flush wants them. Main thread.
class WarmupDraws final {
public:
  static constexpr std::size_t kMaxKinds = 4U;
  static constexpr std::size_t kDrawsPerKind = 3U;

  /// Empties both lists.
  void clear() noexcept;
  /// Adds the draws of `sample`'s kind, `mesh` being the mesh it names: its
  /// box scaled to a metre across at the world's origin, mirrored for a
  /// mirrored kind, moved a little since the frame before, so the velocity
  /// pass draws it. A posed kind takes skin palette 0. False, adding nothing,
  /// once kMaxKinds are in.
  bool add(const DrawKindSample &sample,
           const renderer::GpuMesh &mesh) noexcept;

  /// The kinds added since the last clear.
  std::size_t kinds() const noexcept {
    return (m_scene.count + m_overlay.count) / kDrawsPerKind;
  }
  /// The draws for the view's scene passes, opaque before blended and each
  /// shading program's together.
  renderer::CommandBufferView scene() const noexcept { return m_scene.view(); }
  /// The draws for its overlay pass, for the flush's auxiliary list.
  renderer::CommandBufferView overlay() const noexcept {
    return m_overlay.view();
  }

private:
  static constexpr std::size_t kMaxDraws = kMaxKinds * kDrawsPerKind;
  /// One list, kept in the order of its draws' sort keys.
  struct List final {
    std::array<renderer::DrawCommand, kMaxDraws> draws =
        std::array<renderer::DrawCommand, kMaxDraws>();
    std::size_t count = 0U;

    /// Inserts one kind's draws: `alone`, then `paired` twice.
    void insert(const renderer::DrawCommand &alone,
                const renderer::DrawCommand &paired) noexcept;
    renderer::CommandBufferView view() const noexcept;
  };

  List m_scene{};
  List m_overlay{};
};

} // namespace engine::runtime
