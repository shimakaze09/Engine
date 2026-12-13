// Declares the forward flush's upload of a draw's material parameter
// block through the declaration of the program its key names
// (program_parameters.h).

#pragma once

#include <array>
#include <cstddef>
#include <span>

#include "engine/renderer/program_parameters.h"
#include "engine/renderer/render_device.h"

namespace engine::renderer {

struct BackendState;
struct DrawCommand;

/// The device tokens of one program's declared parameters, resolved when
/// a pass first draws the program; `programId` names which program they
/// were resolved for, kMaxParameterPrograms for none yet.
struct ProgramParameterTokens final {
  std::size_t programId = kMaxParameterPrograms;
  DeviceProgramHandle program{};
  std::array<ShaderParam, kMaxProgramParameters> tokens{};
};

/// Uploads `command`'s parameter block from the renderer context's store
/// (program_parameter_store) through the declaration of the program its
/// key names: each declared value (the
/// block's, else the default) and each declared texture on its material
/// unit (the block's, else the backend's fallback). A program that
/// declares nothing uploads nothing. Tokens are resolved into `cache`
/// once per program a pass draws. A program's textures take the material
/// units after the physically based maps, so the pass's record of what
/// those units hold, `boundAlbedo` (unit 0) and `boundSlots` (1-4), is
/// cleared when any is bound. Render thread; allocates nothing.
void upload_program_parameters(const RenderDevice *dev,
                               const BackendState &backend,
                               const DrawCommand &command,
                               ProgramParameterTokens *cache,
                               DeviceTextureHandle *boundAlbedo,
                               std::span<DeviceTextureHandle> boundSlots) noexcept;

} // namespace engine::renderer
