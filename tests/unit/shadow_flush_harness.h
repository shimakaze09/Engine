// The fake device, backend and draw list the shadow-flush suites drive the
// production shadow passes (flush_shadow_passes) through: a device that
// records every bound target, viewport, clear and depth draw, a backend
// whose spot, point and cascade resources report available under distinct
// fake target handles, two opaque casters over one mesh, and the link
// seams the shadow flush reaches. Link shadow_flush_harness.cpp and
// ../fake_render_device.cpp into a suite that includes it.

#pragma once

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "engine/math/mat4.h"
#include "engine/math/vec3.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shadow_map.h"
#include "shadow_programs_state.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace engine::renderer {

/// What the fake device records: every bound target in order, clears and
/// draws attributed to the target bound at the time.
struct FakeDeviceLog final {
  static constexpr std::size_t kMaxBinds = 64U;
  std::uint32_t boundTargets[kMaxBinds] = {};
  std::size_t bindCount = 0U;
  std::uint32_t currentTarget = 0U;
  std::size_t clearsOnTargets = 0U;
  std::size_t drawsOnTargets = 0U;
  std::size_t drawsOnBackBuffer = 0U;
  /// Per depth draw, in order: the target, the program and the texture on
  /// unit 0 bound when it was issued, the cull mode applied, and the last
  /// cutoff, wind and palette uploaded before it, whichever program was
  /// bound then: a device holds one value for a parameter's name.
  static constexpr std::size_t kMaxDraws = 64U;
  std::uint32_t drawTargets[kMaxDraws] = {};
  CullMode drawCulls[kMaxDraws] = {};
  std::uint32_t drawPrograms[kMaxDraws] = {};
  std::uint32_t drawMasks[kMaxDraws] = {};
  float drawCutoffs[kMaxDraws] = {};
  math::Vec3 drawWinds[kMaxDraws] = {};
  std::uint32_t drawPalettes[kMaxDraws] = {};
  std::uint32_t currentProgram = 0U;
  CullMode currentCull = CullMode::None;
  std::uint32_t unit0Texture = 0U;
  float cutoff = -1.0F;
  math::Vec3 wind = math::Vec3(-1.0F, -1.0F, -1.0F);
  std::uint32_t palette = kInvalidSkinPalette;
  /// Every viewport set while a target was bound, with that target.
  struct Viewport final {
    std::uint32_t target = 0U;
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t w = 0;
    std::int32_t h = 0;
  };
  Viewport viewports[kMaxBinds] = {};
  std::size_t viewportCount = 0U;
};

/// The fake param slots the MASKED programs' cutoff and every program's wind
/// resolve to.
inline constexpr ShaderParam kCutoffParam{40};
inline constexpr ShaderParam kWindParam{48};

extern FakeDeviceLog g_log;
/// The one mesh every caster's handle resolves to.
extern GpuMesh g_mesh;
/// Dropped operations the fake device reports; its draw adds one per draw
/// while g_dropDraws is set.
extern std::uint64_t g_droppedOperations;
extern bool g_dropDraws;
/// Whether the fake device reports the frame as one a reset applies to.
extern bool g_resetFrame;
/// Whether a mesh handle resolves to g_mesh, a skin palette uploads, and a
/// texture handle to a device texture (1000 above its id).
extern bool g_meshResolves;
extern bool g_paletteUploads;
extern bool g_texturesResolve;

DeviceDebugStats fake_debug_stats() noexcept;
bool fake_frame_applies_reset() noexcept;
/// Installs the recording device table and clears its log.
void reset_fake_device() noexcept;

inline constexpr std::uint32_t kSpotAtlasTarget = 100U;
inline constexpr std::uint32_t kCascadeAtlasTarget = 300U;
inline constexpr std::uint32_t kPointTargetBase = 200U;

/// A backend whose spot and point shadow resources report available, with
/// distinct fake target handles per slot and face; the cascade maps are
/// left uncreated, so the directional family stays off until a test
/// creates them.
extern BackendState g_backend;
/// The shadows row's programs the flush draws through: fake depth and
/// point programs, both available.
extern ShadowPrograms g_shadow;
void reset_backend() noexcept;

/// The view's two opaque casters.
extern DrawCommand g_draws[2];
/// A flush context over g_backend drawing g_draws.
FrameFlushContext make_context(const SceneLightData &lights) noexcept;

/// Whether the fake device bound `target` at any point of the flush.
bool bound(std::uint32_t target) noexcept;
/// Whether the flush drew into tile `index` of the atlas behind `target`:
/// a viewport covering exactly that tile set while the atlas was bound.
bool tile_rendered(std::uint32_t target, std::size_t index,
                   int tileResolution) noexcept;
/// A program with every uniform a caster is placed by resolved to a fake
/// param, and a MASKED one, with those of its mask as well.
ShadowCasterProgram fake_caster_program(std::uint32_t program) noexcept;
ShadowCasterProgram fake_masked_program(std::uint32_t program) noexcept;
/// A model matrix placing a caster at `position`.
math::Mat4 at(const math::Vec3 &position) noexcept;

/// Registers the shadow cvars and sets up g_mesh and g_draws as every
/// suite starts: a caster box spanning the scene, so every pass's culling
/// keeps it unless a case narrows it.
void init_shadow_flush_harness() noexcept;

/// Failed checks so far.
extern int g_failures;

} // namespace engine::renderer

#define CHECK(cond, msg)                                                       \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::fprintf(stderr, "FAIL: %s (line %d)\n", (msg), __LINE__);           \
      ++::engine::renderer::g_failures;                                        \
    }                                                                          \
  } while (false)
