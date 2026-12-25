// Declares the shadows row's setup, reload and release, which the frame
// pass set runs on the row's state (shadow_programs_state.h).

#pragma once

#include "shadow_programs_state.h"

#include "engine/renderer/render_device.h"

namespace engine::renderer {

/// Loads both families of programs: the cascade and spot maps' and the point
/// maps'. Each is soft: one whose plain program does not load or lacks a
/// required parameter is logged as a Warning and stays unavailable while the
/// other draws, and a kind of caster whose program is missing is logged with
/// what becomes of such casters. Returns false only without a device.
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
