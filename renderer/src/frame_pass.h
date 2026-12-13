// Declares the frame's pass records: each pass of a view's flush as a row
// naming the frame resources it reads and writes, an optional test of
// whether it runs for this view, and its body. The view flush runs the
// engine's table in order, and backend initialization checks the table:
// a pass that reads what no earlier pass writes is reported by name. This
// is the thin record of Frostbite's frame graph and Unreal's RDG that the
// renderer's own passes keep their imperative bodies inside; adding a
// pass is one row, and a test can build a table of its own.

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace engine::renderer {

struct FrameFlushContext;

/// What a view's passes hand one another through the frame. A pass that
/// reads one relies on an earlier pass having written it this frame.
enum class FrameResource : std::uint8_t {
  /// The cascade, spot and point shadow maps.
  ShadowMaps,
  /// The G-buffer the deferred path writes and its lighting reads.
  GBuffer,
  /// The scene target's colour: the lit opaque surfaces, the sky, then
  /// what draws over them.
  SceneColor,
  /// The depth of every surface the frame drew (current_scene_depth).
  SceneDepth,
  /// What the post chain reads: the scene colour, or its temporal,
  /// depth-of-field and motion-blur resolve (FrameFlushContext::postInput).
  PostInput,
  /// The finished view: its final target, or the back buffer for the
  /// Game view.
  FinalColor,
  Count,
};

/// A set of frame resources, one bit per FrameResource.
using FrameResourceSet = std::uint32_t;

static_assert(static_cast<std::size_t>(FrameResource::Count) <= 32U,
              "FrameResourceSet holds one bit per frame resource");

/// The set holding only `resource`.
constexpr FrameResourceSet frame_resource_bit(FrameResource resource) noexcept {
  return FrameResourceSet{1U} << static_cast<std::uint32_t>(resource);
}

/// The name a report gives `resource`; "unknown" past the enumeration.
const char *frame_resource_name(FrameResource resource) noexcept;

/// One pass of a view's flush.
struct FramePass final {
  /// Named in reports; static storage.
  const char *name = nullptr;
  FrameResourceSet reads = 0U;
  FrameResourceSet writes = 0U;
  /// Whether the pass runs for this view this frame; null runs it always.
  bool (*enabled)(const FrameFlushContext &ctx) noexcept = nullptr;
  /// The pass's body. Render thread.
  void (*run)(FrameFlushContext &ctx) noexcept = nullptr;
};

/// Checks `passes` in order and logs an Error for each resource a pass
/// reads that no earlier pass writes, naming the pass and the resource,
/// and for a pass with no body. A pass that runs only under a condition
/// still counts as writing: two alternatives, such as the deferred and
/// the forward path, each satisfy what follows them. Returns how many
/// problems it reported; 0 for a table that is sound. Pure but for the
/// log; allocates nothing.
std::size_t validate_frame_passes(std::span<const FramePass> passes) noexcept;

/// Runs each pass of `passes` whose enabled test passes, in order.
/// Render thread.
void run_frame_passes(std::span<const FramePass> passes,
                      FrameFlushContext &ctx) noexcept;

/// The engine's view flush, in order: shadows, scene captures, the
/// deferred or forward path, particles, the debug overlay, the scene
/// resolve and the post chain.
std::span<const FramePass> engine_frame_passes() noexcept;

} // namespace engine::renderer
