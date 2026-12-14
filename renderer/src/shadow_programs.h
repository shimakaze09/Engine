// Declares the shadows row's setup, reload and release, which the frame
// pass set runs on the row's state (shadow_programs_state.h).

#pragma once

#include "shadow_programs_state.h"

#include "engine/renderer/render_device.h"

namespace engine::renderer {

/// Loads the cascade/spot depth program, the point program, the skinned
/// variant (where the device uploads mat4 arrays) and the MASKED variant
/// of each that came up. Every family is soft: one whose program does not
/// load or lacks a required parameter is logged as a Warning and stays
/// unavailable while the rest draw, so this returns false only without a
/// device.
bool init_shadow_programs(ShadowPrograms &programs,
                          const RenderDevice *dev) noexcept;

/// After a shader reload: re-reads every program from its handle, which a
/// reload replaces, and its parameters, recomputing each family's
/// availability and logging each that is lost or restored. True with a
/// device: a lost family stops drawing without stopping the row.
bool resolve_shadow_programs(ShadowPrograms &programs,
                             const RenderDevice *dev) noexcept;

/// Destroys every program.
void release_shadow_programs(ShadowPrograms &programs,
                             const RenderDevice *dev) noexcept;

} // namespace engine::renderer
