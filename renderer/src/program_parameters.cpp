// Implements shading programs' declared parameters and materials'
// parameter blocks (program_parameters.h) over a ProgramParameterStore.

#include "engine/renderer/program_parameters.h"


#include <cstdio>
#include <cstring>

#include "engine/core/logging.h"

namespace engine::renderer {

namespace {

constexpr std::uint32_t kHandleIndexBits = 16U;
constexpr std::uint32_t kHandleIndexMask = (1U << kHandleIndexBits) - 1U;

/// Logs why program `programId`'s declaration was refused.
ProgramParametersResult refuse(ProgramParametersResult result,
                               std::uint8_t programId,
                               const char *why) noexcept {
  char message[224] = {};
  std::snprintf(message, sizeof(message),
                "shading program %u: parameters not registered: %s",
                static_cast<unsigned>(programId), why);
  core::log_message(core::LogLevel::Error, "renderer", message);
  return result;
}

/// Copies `name` whole into `out`; false for a null or empty name or one
/// that does not fit, since a cut name would bind a different uniform.
bool copy_name(const char *name,
               std::array<char, kProgramParameterNameCapacity> *out) noexcept {
  if ((name == nullptr) || (name[0] == '\0')) {
    return false;
  }
  const std::size_t length = std::strlen(name);
  if (length >= out->size()) {
    return false;
  }
  std::memcpy(out->data(), name, length + 1U);
  return true;
}

/// Why a declaration cannot be kept, or Registered with no reason.
struct LayoutFailure final {
  ProgramParametersResult result = ProgramParametersResult::Registered;
  const char *why = nullptr;
};

/// Builds `parameters` into `out`, or says why it cannot.
LayoutFailure build_layout(std::span<const ProgramParameter> parameters,
                           ProgramTextureUnits units,
                           ProgramParameterLayout *out) noexcept {
  if (parameters.size() > kMaxProgramParameters) {
    return {ProgramParametersResult::TooManyParameters,
            "more parameters than a program may declare"};
  }
  std::uint8_t textures = 0U;
  for (std::size_t i = 0U; i < parameters.size(); ++i) {
    ProgramParameterDeclaration &declared = out->parameters[i];
    if (!copy_name(parameters[i].name, &declared.name)) {
      return {ProgramParametersResult::BadName,
              "a parameter name is empty or too long"};
    }
    for (std::size_t earlier = 0U; earlier < i; ++earlier) {
      if (std::strcmp(out->parameters[earlier].name.data(),
                      declared.name.data()) == 0) {
        return {ProgramParametersResult::DuplicateName,
                "two parameters share a name"};
      }
    }
    declared.type = parameters[i].type;
    declared.defaultValue = parameters[i].defaultValue;
    if (declared.type == ProgramParameterType::Texture) {
      if (textures >= units.count) {
        return {ProgramParametersResult::TooManyTextures,
                "more textures than the program's units hold"};
      }
      declared.textureUnit = static_cast<std::uint8_t>(units.first + textures);
      ++textures;
    }
  }
  out->count = parameters.size();
  return {};
}

/// The slot `handle` names while it is live, or null.
template <typename Store>
auto *slot_of(Store &store, MaterialParametersHandle handle) noexcept {
  const std::uint32_t index = (handle.value & kHandleIndexMask);
  if ((index == 0U) || (index > kMaxMaterialParameterBlocks)) {
    return static_cast<decltype(&store.blocks[0])>(nullptr);
  }
  auto &slot = store.blocks[index - 1U];
  const auto generation =
      static_cast<std::uint16_t>(handle.value >> kHandleIndexBits);
  return (slot.used && (slot.generation == generation)) ? &slot : nullptr;
}

} // namespace

ProgramParametersResult
register_program_parameters(ProgramParameterStore &store,
                            std::uint8_t programId,
                            std::span<const ProgramParameter> parameters,
                            ProgramTextureUnits units) noexcept {
  if (programId >= kMaxParameterPrograms) {
    return refuse(ProgramParametersResult::NotAddressable, programId,
                  "the id is past what a draw key can name");
  }
  ProgramParameterLayout layout{};
  const LayoutFailure failure = build_layout(parameters, units, &layout);
  if (failure.why != nullptr) {
    return refuse(failure.result, programId, failure.why);
  }
  store.layouts[programId] = layout;
  ++store.declarationGeneration;
  return ProgramParametersResult::Registered;
}

std::size_t program_parameter_count(const ProgramParameterStore &store,
                                    std::uint8_t programId) noexcept {
  return (programId < kMaxParameterPrograms) ? store.layouts[programId].count
                                             : 0U;
}

MaterialParametersHandle
create_material_parameters(ProgramParameterStore &store,
                           std::uint8_t programId) noexcept {
  for (std::size_t i = 0U; i < store.blocks.size(); ++i) {
    MaterialParameterSlot &slot = store.blocks[i];
    if (slot.used) {
      continue;
    }
    slot.used = true;
    slot.block = MaterialParameters{};
    slot.block.programId = programId;
    return MaterialParametersHandle{
        (static_cast<std::uint32_t>(slot.generation) << kHandleIndexBits) |
        static_cast<std::uint32_t>(i + 1U)};
  }
  core::log_message(core::LogLevel::Error, "renderer",
                    "material parameter blocks: all are held; this "
                    "material draws with its program's defaults");
  return MaterialParametersHandle{};
}

bool set_material_parameter(ProgramParameterStore &store,
                            MaterialParametersHandle block, const char *name,
                            math::Vec4 value, TextureHandle texture) noexcept {
  MaterialParameterSlot *slot = slot_of(store, block);
  if ((slot == nullptr) || (name == nullptr) ||
      (slot->block.programId >= kMaxParameterPrograms)) {
    return false;
  }
  const ProgramParameterLayout &layout = store.layouts[slot->block.programId];
  const ProgramParameterDeclaration *declared =
      find_program_parameter(layout, name);
  if (declared == nullptr) {
    return false;
  }
  slot->block
      .values[static_cast<std::size_t>(declared - layout.parameters.data())] =
      MaterialParameterValue{value, texture, true};
  return true;
}

const ProgramParameterDeclaration *
find_program_parameter(const ProgramParameterLayout &layout,
                       const char *name) noexcept {
  if (name == nullptr) {
    return nullptr;
  }
  for (std::size_t i = 0U; i < layout.count; ++i) {
    if (std::strcmp(layout.parameters[i].name.data(), name) == 0) {
      return &layout.parameters[i];
    }
  }
  return nullptr;
}

const MaterialParameters *
material_parameters(const ProgramParameterStore &store,
                    MaterialParametersHandle handle) noexcept {
  const MaterialParameterSlot *slot = slot_of(store, handle);
  return (slot != nullptr) ? &slot->block : nullptr;
}

void release_material_parameters(ProgramParameterStore &store,
                                 MaterialParametersHandle block) noexcept {
  MaterialParameterSlot *slot = slot_of(store, block);
  if (slot != nullptr) {
    slot->used = false;
    ++slot->generation;
  }
}

} // namespace engine::renderer
