// Declares the frame's pass records: each pass of a view's flush as a row
// naming the frame resources it reads and writes, an optional test of
// whether it runs for this view, and its body. The view flush runs the
// engine's table in order, and backend initialization checks the table:
// a pass that reads what no earlier pass writes is reported by name. A
// pass may own state across frames (its programs, buffers and scratch):
// its lifecycle names the state's type, and a FramePassSet places it in
// one fixed block when the table is first used, builds it, rebuilds its
// programs after a shader reload and releases it, so a pass is one row
// and one file and needs no member on the backend. A pass no view can be
// finished without is marked required, and whoever builds the set asks
// whether it holds one unavailable. This is the thin record
// of Frostbite's frame graph and Unreal's RDG that the renderer's own
// passes keep their imperative bodies inside; a test can build a table of
// its own.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <new>
#include <span>

#include "engine/math/vec2.h"
#include "engine/renderer/frame_resource_lifetime.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/render_view.h"

namespace engine::renderer {

struct BackendState;
struct FrameFlushContext;

/// What a view's passes hand one another through the frame. A pass that
/// reads one relies on an earlier pass having written it this frame.
enum class FrameResource : std::uint8_t {
  /// The cascade, spot and point shadow maps.
  ShadowMaps,
  /// The G-buffer the G-buffer pass writes and the deferred lighting
  /// reads.
  GBuffer,
  /// Each pixel's ambient occlusion, which the SSAO pass estimates from
  /// the G-buffer and the deferred lighting darkens ambient light by
  /// (FrameFlushContext::ambientOcclusion).
  AmbientOcclusion,
  /// The scene target's colour: the lit opaque surfaces, the sky, then
  /// what draws over them.
  SceneColor,
  /// The depth of every surface the frame drew (current_scene_depth).
  SceneDepth,
  /// The view's motion this frame: its velocity target, where a pass that
  /// reads it runs, and the camera's reprojection (FrameFlushContext::
  /// motion).
  Velocity,
  /// What the post chain reads: the scene colour, or its temporal,
  /// depth-of-field and motion-blur resolve (FrameFlushContext::postInput).
  PostInput,
  /// The bright part of the post input, blurred down a mip chain and back
  /// up, for the tonemap to composite (FrameFlushContext::bloom).
  Bloom,
  /// The view's exposure adapted to its average luminance, for the tonemap
  /// to apply (FrameFlushContext::exposure).
  Exposure,
  /// The finished view: its final target, or its scene colour once the
  /// FXAA pass draws it there (RenderViewResources::fxaaApplied), which
  /// the Game view's present draws onto the back buffer.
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

/// How a pass builds, rebuilds and releases the state it owns across
/// frames. Each entry is given the state's storage; make_frame_pass_
/// lifecycle fills them from typed functions.
struct FramePassLifecycle final {
  /// Bytes and alignment of the state; 0 bytes owns none.
  std::size_t stateBytes = 0U;
  std::size_t stateAlign = 1U;
  /// Constructs the state in its storage and builds its programs and
  /// resources; false leaves the pass unavailable, and it does not run.
  /// Cold, render thread; may allocate.
  bool (*init)(void *state, const RenderDevice *dev) noexcept = nullptr;
  /// After a shader reload: resolves the programs again; false makes the
  /// pass unavailable until a later reload brings it back.
  bool (*resolve)(void *state, const RenderDevice *dev) noexcept = nullptr;
  /// Releases what init built and destroys the state.
  void (*release)(void *state, const RenderDevice *dev) noexcept = nullptr;
  /// Bytes and alignment of the state the pass keeps for each render view
  /// (its targets sized to that view); 0 bytes keeps none.
  std::size_t viewStateBytes = 0U;
  std::size_t viewStateAlign = 1U;
  /// Constructs one view's state, value-initialized; it builds no device
  /// resources, which the pass makes when it first draws for the view.
  void (*initView)(void *viewState) noexcept = nullptr;
  /// Releases one view's device resources and destroys its state.
  void (*releaseView)(void *viewState,
                      const RenderDevice *dev) noexcept = nullptr;
  /// No view can be finished without the pass: whoever builds the set
  /// asks frame_pass_set_missing_required, and a reload that loses the
  /// pass is logged as an Error.
  bool required = false;
};

/// One pass of a view's flush.
struct FramePass final {
  /// Named in reports; static storage.
  const char *name = nullptr;
  FrameResourceSet reads = 0U;
  FrameResourceSet writes = 0U;
  /// Whether the pass runs for this view this frame; null runs it always.
  bool (*enabled)(const FrameFlushContext &ctx) noexcept = nullptr;
  /// The pass's body; a pass that owns state finds it in ctx.passState,
  /// and its state for the view being drawn in ctx.passViewState
  /// (frame_pass_state). Render thread.
  void (*run)(FrameFlushContext &ctx) noexcept = nullptr;
  /// The state the pass owns; none by default.
  FramePassLifecycle lifecycle{};
};

/// A lifecycle for state of type `State` from typed functions: `Init`
/// runs on a value-initialized State, `Resolve` after each shader reload
/// and `Release` before the State is destroyed.
template <typename State, bool (*Init)(State &, const RenderDevice *) noexcept,
          bool (*Resolve)(State &, const RenderDevice *) noexcept,
          void (*Release)(State &, const RenderDevice *) noexcept>
constexpr FramePassLifecycle make_frame_pass_lifecycle() noexcept {
  return FramePassLifecycle{
      sizeof(State), alignof(State),
      [](void *state, const RenderDevice *dev) noexcept {
        return Init(*::new (state) State{}, dev);
      },
      [](void *state, const RenderDevice *dev) noexcept {
        return Resolve(*std::launder(static_cast<State *>(state)), dev);
      },
      [](void *state, const RenderDevice *dev) noexcept {
        State *typed = std::launder(static_cast<State *>(state));
        Release(*typed, dev);
        typed->~State();
      }};
}

/// `lifecycle` with a state of type `ViewState` for each render view,
/// value-initialized with the set and handed to `ReleaseView` before it is
/// destroyed.
template <typename ViewState,
          void (*ReleaseView)(ViewState &, const RenderDevice *) noexcept>
constexpr FramePassLifecycle
with_frame_pass_view_state(FramePassLifecycle lifecycle) noexcept {
  lifecycle.viewStateBytes = sizeof(ViewState);
  lifecycle.viewStateAlign = alignof(ViewState);
  lifecycle.initView = [](void *state) noexcept {
    static_cast<void>(::new (state) ViewState{});
  };
  lifecycle.releaseView = [](void *state, const RenderDevice *dev) noexcept {
    ViewState *typed = std::launder(static_cast<ViewState *>(state));
    ReleaseView(*typed, dev);
    typed->~ViewState();
  };
  return lifecycle;
}

/// `lifecycle` for a pass no view can be finished without
/// (FramePassLifecycle::required).
constexpr FramePassLifecycle
required_frame_pass(FramePassLifecycle lifecycle) noexcept {
  lifecycle.required = true;
  return lifecycle;
}

/// The state a running pass owns, as the State its lifecycle placed:
/// `passState` is FrameFlushContext::passState.
template <typename State> State &frame_pass_state(void *passState) noexcept {
  return *std::launder(static_cast<State *>(passState));
}

/// Passes one set holds; the engine's table and anything a test adds.
inline constexpr std::size_t kMaxFramePasses = 32U;
/// Bytes of state all of one set's passes own together, preallocated with
/// the set so a frame allocates nothing. The forward programs, with their
/// per-shading-program tables, are about 5.4 KB of it; the rest leaves a
/// pass added after the engine's room for its own.
inline constexpr std::size_t kFramePassStateBytes = 10240U;
/// Bytes of state all of one set's passes keep for one render view.
inline constexpr std::size_t kFramePassViewStateBytes = 1024U;
/// The strictest alignment a pass's state may ask for: a 128-bit vector's.
/// Fixed rather than std::max_align_t's, which is 8 on Apple's arm64.
inline constexpr std::size_t kFramePassStateAlign = 16U;

/// A pass table with the state its passes own. Initialized once, before
/// the table's first use; a table it refuses leaves it uninitialized.
struct FramePassSet final {
  std::span<const FramePass> passes{};
  bool initialized = false;
  /// Its last init refused the table; a caller does not try it again.
  bool refused = false;
  /// Where each pass's state starts in `storage`, and its state for a
  /// view in that view's `viewStorage`; valid for passes that own them.
  std::array<std::uint16_t, kMaxFramePasses> offsets =
      std::array<std::uint16_t, kMaxFramePasses>();
  std::array<std::uint16_t, kMaxFramePasses> viewOffsets =
      std::array<std::uint16_t, kMaxFramePasses>();
  /// Whether each pass may run: its init, then its last resolve, held.
  std::array<bool, kMaxFramePasses> available =
      std::array<bool, kMaxFramePasses>();
  /// Each frame resource's lifetime in `passes`, by FrameResource.
  std::array<FrameResourceLifetime,
             static_cast<std::size_t>(FrameResource::Count)>
      lifetimes = std::array<FrameResourceLifetime,
                             static_cast<std::size_t>(FrameResource::Count)>();
  alignas(kFramePassStateAlign)
      std::array<std::byte, kFramePassStateBytes> storage =
          std::array<std::byte, kFramePassStateBytes>();
  alignas(kFramePassStateAlign)
      std::array<std::array<std::byte, kFramePassViewStateBytes>,
                 kMaxRenderViews> viewStorage =
          std::array<std::array<std::byte, kFramePassViewStateBytes>,
                     kMaxRenderViews>();
};

/// The lifetime of `resource` in `set`'s table; unused before the set is
/// initialized, so a target sized from it then shares with nothing.
inline FrameResourceLifetime
frame_pass_set_lifetime(const FramePassSet &set,
                        FrameResource resource) noexcept {
  return set.initialized ? set.lifetimes[static_cast<std::size_t>(resource)]
                         : FrameResourceLifetime{};
}

/// The storage of pass `index`'s state in `set`; null for a pass that
/// owns none. Valid once `set` is initialized.
inline void *frame_pass_set_state(FramePassSet &set,
                                  std::size_t index) noexcept {
  return (set.passes[index].lifecycle.stateBytes > 0U)
             ? static_cast<void *>(set.storage.data() + set.offsets[index])
             : nullptr;
}

/// The storage of pass `index`'s state for render view `view` in `set`;
/// null for a pass that keeps none or a view past kMaxRenderViews. Valid
/// once `set` is initialized.
inline void *frame_pass_set_view_state(FramePassSet &set, std::size_t index,
                                       std::size_t view) noexcept {
  return ((set.passes[index].lifecycle.viewStateBytes > 0U) &&
          (view < kMaxRenderViews))
             ? static_cast<void *>(set.viewStorage[view].data() +
                                   set.viewOffsets[index])
             : nullptr;
}

/// Checks `passes` in order and logs an Error for each resource a pass
/// reads that no earlier pass writes, naming the pass and the resource,
/// and for a pass with no body. A pass that runs only under a condition
/// still counts as writing: two alternatives, such as the deferred and
/// the forward path, each satisfy what follows them. Returns how many
/// problems it reported; 0 for a table that is sound. Pure but for the
/// log; allocates nothing.
std::size_t validate_frame_passes(std::span<const FramePass> passes) noexcept;

/// The frame resources whose contents must outlast the view's passes:
/// its image, which the editor overlay shows and a screenshot reads after
/// the flush (the scene colour once FXAA draws there, else the final
/// colour), and the shadow maps, which the shadow cache keeps for later
/// frames.
inline constexpr FrameResourceSet kFrameResourcesOutlivingPasses =
    frame_resource_bit(FrameResource::ShadowMaps) |
    frame_resource_bit(FrameResource::SceneColor) |
    frame_resource_bit(FrameResource::FinalColor);

/// The lifetime (FrameResourceLifetime) of `resource` in
/// `passes`: from the first row that writes or reads it to the last, or
/// through the end of the flush for kFrameResourcesOutlivingPasses (`last`
/// is then the row count); unused for a resource no row names. A row that
/// runs only under a condition counts, as in validate_frame_passes. Pure;
/// allocates nothing.
FrameResourceLifetime frame_resource_lifetime(std::span<const FramePass> passes,
                                              FrameResource resource) noexcept;

/// Whether no row of `passes` needs `a` and `b` at once, so one target's
/// memory can hold both: their lifetimes do not overlap, or one is never
/// used. Pure; allocates nothing.
bool frame_resources_disjoint(std::span<const FramePass> passes,
                              FrameResource a, FrameResource b) noexcept;

/// Runs each pass of `passes` whose enabled test passes, in order, for a
/// table whose passes own no state, as run_frame_pass_set runs a set's;
/// at most kMaxFramePasses of them. Render thread.
void run_frame_passes(std::span<const FramePass> passes,
                      FrameFlushContext &ctx) noexcept;

/// Checks `passes` (validate_frame_passes, at most kMaxFramePasses, their
/// states fitting kFramePassStateBytes and their view states
/// kFramePassViewStateBytes), places each pass's state and its state for
/// each render view in `set`, and initializes them. False, logged and with
/// `set` left uninitialized and marked refused, when the table is refused; a
/// pass whose init fails is logged and left unavailable while the rest run.
/// `set` must be released first if it was initialized. Cold, render thread.
bool init_frame_pass_set(FramePassSet &set, std::span<const FramePass> passes,
                         const RenderDevice *dev) noexcept;

/// Initializes `set` with `passes` unless it is initialized or refused
/// them already: once per backend, before its first view draws. True when
/// `set` is initialized, now or before; false when it is refused.
bool prepare_frame_pass_set(FramePassSet &set,
                            std::span<const FramePass> passes,
                            const RenderDevice *dev) noexcept;

/// The name of the first required pass (FramePassLifecycle::required)
/// that `set` holds unavailable, its state not built or lost on a reload;
/// null when there is none or `set` is not initialized. Cannot fail.
const char *frame_pass_set_missing_required(const FramePassSet &set) noexcept;

/// After a shader reload: resolves each owning pass's state again,
/// logging a pass that becomes unavailable or available. Nothing for an
/// uninitialized set.
void resolve_frame_pass_set(FramePassSet &set,
                            const RenderDevice *dev) noexcept;

/// Releases every pass's state, and its state for every view, and leaves
/// `set` uninitialized.
void release_frame_pass_set(FramePassSet &set,
                            const RenderDevice *dev) noexcept;

/// Runs the set's available passes whose enabled test passes, in order,
/// each with its state in ctx.passState, its state for the view being
/// drawn (ctx.backend.currentView) in ctx.passViewState, and in
/// ctx.readLater what the passes that will run after it read. Every
/// enabled test is asked before the first pass runs, with its pass's
/// states in place. Render thread; allocates nothing.
void run_frame_pass_set(FramePassSet &set, FrameFlushContext &ctx) noexcept;

/// The engine's view flush, in order: shadows, scene captures, the
/// deferred or forward path, the sky, what draws forward over them,
/// particles, the debug overlay, the velocity and temporal AA, the post
/// passes and the present.
std::span<const FramePass> engine_frame_passes() noexcept;

/// Whether the deferred path can draw: its G-buffer row (gbuffer_pass.h)
/// and its lighting row (deferred_lighting_pass.h) both have their
/// programs. The frame setup asks it before choosing the deferred path,
/// which without either would light a G-buffer nothing drew, or draw one
/// nothing lights. False before the set is built. Cannot fail.
bool engine_deferred_available(const BackendState &backend) noexcept;

/// The sub-pixel jitter the current view's (backend.currentView)
/// projection takes this frame: the temporal AA row's (taa_pass.h), read
/// from the state backend.framePasses keeps for it, while that row will
/// resolve the view; zero before the set is built or while it will not.
/// The frame setup asks it before any pass runs. Cannot fail.
math::Vec2 engine_view_jitter(BackendState &backend, int width,
                              int height) noexcept;

} // namespace engine::renderer
