// Implements the forward flush's upload of a draw's material parameter
// block through its program's declaration (program_parameter_upload.h).

#include "program_parameter_upload.h"

#include "command_buffer_context.h"

#include "engine/renderer/command_buffer_builder.h"
#include "engine/renderer/material.h"
#include "engine/renderer/texture_loader.h"

namespace engine::renderer {

static_assert(kMaxParameterPrograms == kMaxShadingPrograms,
              "every program a draw key can name can declare parameters");

namespace {

/// Uploads one declared value through `token`.
void upload_value(const RenderDevice *dev, ShaderParam token,
                  ProgramParameterType type, const math::Vec4 &value) noexcept {
  switch (type) {
  case ProgramParameterType::Float:
    dev->set_param_f32(token, value.x);
    break;
  case ProgramParameterType::Vec2:
    dev->set_param_vec2(token, &value.x);
    break;
  case ProgramParameterType::Vec3:
    dev->set_param_vec3(token, &value.x);
    break;
  case ProgramParameterType::Vec4:
    dev->set_param_vec4(token, &value.x);
    break;
  case ProgramParameterType::Texture:
  default:
    break;
  }
}

/// Binds declared texture `declared` on its unit: the block's texture when
/// it is set and resident, else `fallback`.
void bind_declared_texture(const RenderDevice *dev,
                           const ProgramParameterDeclaration &declared,
                           ShaderParam token, const MaterialParameterValue *set,
                           DeviceTextureHandle fallback) noexcept {
  const DeviceTextureHandle bound = (set != nullptr)
                                        ? texture_device_handle(set->texture)
                                        : kInvalidDeviceTexture;
  dev->bind_texture_slot(declared.textureUnit,
                         (bound != kInvalidDeviceTexture) ? bound : fallback);
  if (token.valid()) {
    dev->set_param_i32(token, declared.textureUnit);
  }
}

} // namespace

ProgramParameterStore &program_parameter_store() noexcept {
  return renderer_context().programParameters;
}

void upload_program_parameters(const RenderDevice *dev,
                               const BackendState &backend,
                               const DrawCommand &command,
                               ProgramParameterTokens *cache,
                               DeviceTextureHandle *boundAlbedo,
                               std::span<DeviceTextureHandle> boundSlots) noexcept {
  const ProgramParameterStore &store = program_parameter_store();
  const std::uint8_t programId = draw_key_shading_model(command.sortKey);
  if ((dev == nullptr) || (cache == nullptr) ||
      (program_parameter_count(store, programId) == 0U)) {
    return;
  }
  const ProgramParameterLayout &layout = store.layouts[programId];
  // An unregistered program draws as physically based, which reads none
  // of these.
  const DeviceProgramHandle program = backend.shadingPrograms[programId];
  if (program == kInvalidDeviceProgram) {
    return;
  }
  if ((cache->programId != programId) || (cache->program != program)) {
    cache->programId = programId;
    cache->program = program;
    for (std::size_t i = 0U; i < layout.count; ++i) {
      cache->tokens[i] =
          dev->shader_param(program, layout.parameters[i].name.data());
    }
  }
  const MaterialParameters *block =
      material_parameters(store, command.material.parameters);
  // A block written against another program has no values for this one.
  if ((block != nullptr) && (block->programId != programId)) {
    block = nullptr;
  }
  for (std::size_t i = 0U; i < layout.count; ++i) {
    const ProgramParameterDeclaration &declared = layout.parameters[i];
    const MaterialParameterValue *set =
        ((block != nullptr) && block->values[i].isSet) ? &block->values[i]
                                                        : nullptr;
    if (declared.type == ProgramParameterType::Texture) {
      bind_declared_texture(dev, declared, cache->tokens[i], set,
                            backend.fallbackTexture2D);
      if (boundAlbedo != nullptr) {
        *boundAlbedo = DeviceTextureHandle{};
      }
      for (DeviceTextureHandle &slot : boundSlots) {
        slot = DeviceTextureHandle{};
      }
    } else if (cache->tokens[i].valid()) {
      upload_value(dev, cache->tokens[i], declared.type,
                   (set != nullptr) ? set->value : declared.defaultValue);
    }
  }
}

} // namespace engine::renderer
