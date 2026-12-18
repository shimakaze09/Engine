// Declares how many GPU programs the renderer holds, from the one budget
// every program table is sized by: the engine's own programs plus each of
// kMaxShadingPrograms shading programs in all the variants a draw can need.
// The shader system's table and the device's program table hold this many,
// and the build gives bgfx room for two unshared shaders per program, so a
// program the published limit admits is never refused by a table under it.

#pragma once

#include <cstddef>

#include "engine/renderer/material.h"

namespace engine::renderer {

/// Programs the engine loads for itself (passes, lighting, environment,
/// post, the compute culling and depth pyramid), with headroom: a booted
/// renderer holds 66 on Direct3D 11.
/// engine_integration_shader_program_budget_gpu counts what a booted
/// renderer actually holds against it.
inline constexpr std::size_t kMaxEnginePrograms = 96U;

/// Programs one shading program can need: its forward program, the
/// instanced sibling, and the skinned variant.
inline constexpr std::size_t kProgramsPerShadingProgram = 3U;

/// Every program the renderer can hold at once.
inline constexpr std::size_t kMaxPrograms =
    kMaxEnginePrograms + (kMaxShadingPrograms * kProgramsPerShadingProgram);

/// Shaders bgfx is built to hold (BGFX_CONFIG_MAX_SHADERS, set in the top
/// CMakeLists.txt): two per program, in case no two programs share one.
inline constexpr std::size_t kMaxDeviceShaders = 1024U;

static_assert(kMaxPrograms * 2U <= kMaxDeviceShaders,
              "every program's two shaders must fit bgfx's shader table");

} // namespace engine::renderer
