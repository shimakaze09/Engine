// Declares the forward programs' setup, reload and release, which the
// frame pass set runs on the forward path row's state
// (forward_programs_state.h), the shading-program registration, and how
// the other rows that draw forward find the programs.

#pragma once

#include "forward_programs_state.h"

#include "engine/renderer/material.h"
#include "engine/renderer/render_device.h"

#include <cstdint>

namespace engine::renderer {

struct BackendState;

/// The frame pass table's row these programs are the state of, and what a
/// report that they did not load calls them.
inline constexpr const char *kForwardPathRow = "forward path";

/// The vertex stage every forward program draws with, in the engine's
/// shader root.
inline constexpr const char *kForwardVertexShader = "pbr.vert";

/// What a registration did, so a caller that cannot draw the program it
/// asked for learns which of the two reasons applied rather than reading
/// a bare false.
enum class ShadingProgramRegistration : std::uint8_t {
  /// The id now names this program. A registration for an id that
  /// already holds one replaces it, which is how a reauthored program
  /// takes over its own id.
  Registered,
  /// The id is past what a draw key can name, so no draw could ever
  /// select it.
  NotAddressable,
  /// The program did not load. Its id stays unregistered and draws
  /// naming it fall back, rather than the id being claimed by an entry
  /// that holds nothing.
  ProgramUnavailable,
};

/// Points `programId` at `handle`, which is the only way a program
/// becomes drawable: a forward draw resolves its run's id through this
/// table and binds the physically-based program for an id nothing
/// registered.
ShadingProgramRegistration
register_shading_program(ForwardPrograms &programs, std::uint8_t programId,
                         ShaderProgramHandle handle) noexcept;

/// Points `programId`'s skinned sibling at `handle`: the program a draw
/// of that id binds for a skinned mesh with a palette. Same refusals as
/// register_shading_program; an id left without one draws its skinned
/// meshes in bind pose.
ShadingProgramRegistration
register_skinned_shading_program(ForwardPrograms &programs,
                                 std::uint8_t programId,
                                 ShaderProgramHandle handle) noexcept;

/// The program id `surface`'s authored program draws through, claimed the
/// first time it is asked for, when its program and skinned sibling load
/// from the cooked fragment variants beside `surfacePath` with the
/// forward vertex stage; every later call for the surface answers the
/// same id. An id whose program did not load stays the surface's and
/// reports loaded false, and a later call loads it once a cook has
/// finished since the last try (its index, which the cook writes after
/// every binary, has moved), so a surface cooked after a material named
/// it draws without a restart. A
/// loaded program follows its recook through the shader system's own
/// reload. `*outNewCook` is whether the id's program is loaded on a cook
/// no earlier call saw it on, so the caller registers the parameters
/// that cook declares. {0, false}, logged once, when every id past the
/// presets is claimed. Main thread.
AcquiredProgram acquire_authored_shading_program(ForwardPrograms &programs,
                                                 std::uint64_t surface,
                                                 const char *surfacePath,
                                                 bool *outNewCook) noexcept;

/// Loads the physically-based program (its PBR_FULL variant where the
/// device has the samplers its shadow and IBL sampling needs), resolves
/// its parameters, registers it and each shading model's program, and
/// loads the INSTANCED and skinned siblings. False, logged as an Error,
/// when the physically-based program or one of its required parameters
/// is missing: the forward path row is required
/// (FramePassLifecycle::required), so the backend fails with it. A
/// shading model's program or a sibling that does not load is logged and
/// drawn around.
bool init_forward_programs(ForwardPrograms &programs,
                           const RenderDevice *dev) noexcept;

/// After a shader reload: re-reads every program from its handle, which
/// a reload replaces, and the physically-based program's parameters;
/// false when that program or a required parameter is gone.
bool resolve_forward_programs(ForwardPrograms &programs,
                              const RenderDevice *dev) noexcept;

/// Destroys every program.
void release_forward_programs(ForwardPrograms &programs,
                              const RenderDevice *dev) noexcept;

/// The forward programs, which the forward path row owns, for the other
/// rows that draw forward (the forward-over pass, the scene captures);
/// null before the frame pass set is built or while they are unavailable.
/// Cannot fail.
const ForwardPrograms *
engine_forward_programs(const BackendState &backend) noexcept;

/// The same, for registering a program into them.
ForwardPrograms *engine_forward_programs(BackendState &backend) noexcept;

} // namespace engine::renderer
