// Declares shading programs' own parameters: a program registers the
// values and textures it reads beyond the physically based set, and a
// material carries a parameter block of values for them, which the
// forward flush uploads, by the program's declaration, to that program's
// draws only. As in Unity's material properties, Unreal's material
// parameters and Godot's ShaderMaterial uniforms, the parameter interface
// belongs to the program, not to the fixed Material struct.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "engine/math/vec4.h"
#include "engine/renderer/texture_loader.h"

namespace engine::renderer {

/// The kind of value one program parameter holds.
enum class ProgramParameterType : std::uint8_t {
  Float,
  Vec2,
  Vec3,
  Vec4,
  /// A 2-D texture, sampled on one of the material texture units.
  Texture,
};

/// How many programs can declare parameters: every id a draw key can name
/// (kMaxShadingPrograms, which a static_assert holds this to).
inline constexpr std::size_t kMaxParameterPrograms = 128U;

/// How many parameters one program declares, textures included.
inline constexpr std::size_t kMaxProgramParameters = 16U;
/// How many of those may be textures: the forward pass's material units
/// 0-4, which a program with parameters takes in declaration order. The
/// rest of the sixteen sampler units hold the frame's shadows, lights and
/// environment, so a program has no more.
inline constexpr std::size_t kMaxProgramTextures = 5U;
/// The sampler units a program's Texture parameters take, one each in
/// declaration order from `first`, `count` of them at most.
struct ProgramTextureUnits final {
  std::uint8_t first = 0U;
  std::uint8_t count = static_cast<std::uint8_t>(kMaxProgramTextures);
};

/// The units an authored surface's textures take: 5 and 6, the two the
/// forward pass it is wrapped by (pbr.fs.sc) leaves free, since its own
/// material samplers hold 0 to 4 and the frame's shadows and environment
/// 7 to 15. The surface cook gives each declared texture its unit from
/// these and refuses a surface that declares more.
inline constexpr ProgramTextureUnits kAuthoredSurfaceTextureUnits{5U, 2U};

/// The longest parameter name, the uniform's name in the program's
/// shaders, terminator included.
inline constexpr std::size_t kProgramParameterNameCapacity = 32U;

/// One parameter a program declares. `defaultValue` is what a material
/// with no value for it uploads: the first component for a Float, the
/// first two for a Vec2, and so on; unused for a Texture, whose default is
/// the renderer's white fallback.
struct ProgramParameter final {
  const char *name = nullptr;
  ProgramParameterType type = ProgramParameterType::Float;
  math::Vec4 defaultValue = math::Vec4(0.0F, 0.0F, 0.0F, 0.0F);
};

/// Why a program's parameters were or were not registered.
enum class ProgramParametersResult : std::uint8_t {
  Registered,
  /// The program id is past what a draw key can name.
  NotAddressable,
  /// More than kMaxProgramParameters parameters.
  TooManyParameters,
  /// More textures than the program's ProgramTextureUnits hold.
  TooManyTextures,
  /// A name that is null, empty or does not fit kProgramParameterName-
  /// Capacity whole.
  BadName,
  /// Two parameters with one name.
  DuplicateName,
};

/// Programs' declarations and materials' blocks (defined below).
struct ProgramParameterStore;

/// Registers in `store` the parameters program `programId` declares, in
/// place of any it declared before, its textures on `units`. Each refusal logs
/// an Error naming the program and the offending parameter, and leaves the
/// program's earlier declaration as it was. The flush resolves each name
/// against the program's own uniforms when it next draws the program. Main
/// thread; allocates nothing.
ProgramParametersResult
register_program_parameters(ProgramParameterStore &store,
                            std::uint8_t programId,
                            std::span<const ProgramParameter> parameters,
                            ProgramTextureUnits units = {}) noexcept;

/// How many parameters program `programId` declares; 0 for one with none.
std::size_t program_parameter_count(const ProgramParameterStore &store,
                                    std::uint8_t programId) noexcept;

/// One material's values for its program's parameters: `values[i]` for
/// the program's i-th parameter, the texture in `.texture` for a Texture
/// parameter. A slot set to nothing (`isSet` false) uploads the
/// parameter's default.
struct MaterialParameterValue final {
  math::Vec4 value = math::Vec4(0.0F, 0.0F, 0.0F, 0.0F);
  TextureHandle texture = kInvalidTextureHandle;
  bool isSet = false;
};

/// A material's parameter block: the program it was written against and
/// a value per parameter that program declares.
struct MaterialParameters final {
  std::uint8_t programId = 0U;
  std::array<MaterialParameterValue, kMaxProgramParameters> values{};
};

/// A handle to a parameter block the renderer holds; Material carries one.
/// Zero is no block: the material's program draws with its defaults.
struct MaterialParametersHandle final {
  std::uint32_t value = 0U;
  friend bool operator==(MaterialParametersHandle,
                         MaterialParametersHandle) noexcept = default;
};

/// How many parameter blocks the renderer holds at once.
inline constexpr std::size_t kMaxMaterialParameterBlocks = 1024U;

/// Makes a block for program `programId`, every value unset; a zero
/// handle, with an Error, when all kMaxMaterialParameterBlocks are held.
/// Main thread; allocates nothing.
MaterialParametersHandle
create_material_parameters(ProgramParameterStore &store,
                           std::uint8_t programId) noexcept;

/// Sets `name` in `block` to `value` (a Vec4 carrying the parameter's
/// components first) or, for a Texture parameter, to `texture`. False,
/// with the block unchanged, for a stale handle or a name the block's
/// program does not declare. Main thread.
bool set_material_parameter(ProgramParameterStore &store,
                            MaterialParametersHandle block, const char *name,
                            math::Vec4 value,
                            TextureHandle texture = kInvalidTextureHandle) noexcept;

/// The block behind `handle`, or null for a zero or stale handle. Render
/// thread reads it while drawing; it is not copied per draw.
const MaterialParameters *
material_parameters(const ProgramParameterStore &store,
                    MaterialParametersHandle handle) noexcept;

/// Frees `block`; its handle and any copy of it go stale. A zero or stale
/// handle is ignored. Main thread.
void release_material_parameters(ProgramParameterStore &store,
                                 MaterialParametersHandle block) noexcept;

/// One declared parameter as the store keeps it.
struct ProgramParameterDeclaration final {
  std::array<char, kProgramParameterNameCapacity> name{};
  ProgramParameterType type = ProgramParameterType::Float;
  math::Vec4 defaultValue = math::Vec4(0.0F, 0.0F, 0.0F, 0.0F);
  /// The material texture unit a Texture parameter samples on.
  std::uint8_t textureUnit = 0U;
};

/// What one program declares.
struct ProgramParameterLayout final {
  std::size_t count = 0U;
  std::array<ProgramParameterDeclaration, kMaxProgramParameters> parameters{};
};

/// `layout`'s declaration named `name`, or null for a null name or one it
/// does not declare. Cannot fail; allocates nothing.
const ProgramParameterDeclaration *
find_program_parameter(const ProgramParameterLayout &layout,
                       const char *name) noexcept;

/// One parameter block and the generation its handles carry.
struct MaterialParameterSlot final {
  MaterialParameters block{};
  std::uint16_t generation = 0U;
  bool used = false;
};

/// Programs' declarations and materials' blocks: the renderer context
/// holds the one the flush reads.
struct ProgramParameterStore final {
  std::array<ProgramParameterLayout, kMaxParameterPrograms> layouts =
      std::array<ProgramParameterLayout, kMaxParameterPrograms>();
  std::array<MaterialParameterSlot, kMaxMaterialParameterBlocks> blocks =
      std::array<MaterialParameterSlot, kMaxMaterialParameterBlocks>();
  /// Bumped by every registration, so materials bound against the old
  /// declarations bind again (bind_material_parameters).
  std::uint32_t declarationGeneration = 0U;
};

/// The renderer context's store, which the forward flush reads. Main
/// thread.
ProgramParameterStore &program_parameter_store() noexcept;

} // namespace engine::renderer
