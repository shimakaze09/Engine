// Declares material types and APIs for the Engine renderer system.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/math/vec2.h"
#include "engine/math/vec3.h"
#include "engine/renderer/program_parameters.h"
#include "engine/renderer/texture_loader.h"

namespace engine::renderer {

/// Alpha handling for a draw, as glTF's alphaMode defines it. Mask is an
/// alpha-tested cutout: a fragment whose opacity-texture value is below
/// alphaCutoff is discarded, and the rest is opaque. Blend blends the
/// surface over what is behind it with alpha = opacity x the opacity
/// texture, so a soft-edged card (hair, eyelashes, foliage fringes) fades
/// out where its texture does; a Blend material with opacity 1 and no
/// texture still draws in the transparent half, sorted back to front and
/// writing no depth. An opacity below 1 makes any material transparent,
/// as it always has (see material_is_transparent).
enum class AlphaMode : std::uint8_t { Opaque = 0U, Mask = 1U, Blend = 2U };

/// How a draw's surface is lit. This is the material's own property, not a
/// global mode: an anime-styled scene puts a toon character, an unlit
/// effect quad and a physically-lit prop in one frame, so the choice
/// belongs to each material and the passes are partitioned per draw.
///
/// The values are the sort key's shader field, so a draw's shading model
/// decides which contiguous run it lands in and the flush binds one
/// program per run. Pbr is 0 so a default-constructed material keeps the
/// behavior every existing draw had.
enum class ShadingModel : std::uint8_t { Pbr = 0U, Toon = 1U, Unlit = 2U };

/// The count of shading models the engine itself ships. These are the
/// presets, and they occupy the first program ids.
inline constexpr std::size_t kShadingModelCount = 3U;

/// How many shading programs a frame can address. The draw key carries a
/// program id in seven bits (`kDrawKeyShadingModelMask`), so this is the
/// engine's published limit rather than an implementation detail, and a
/// program past it is refused at registration rather than truncated into
/// somebody else's id. The program tables under it are sized to hold every
/// one, in each variant a draw can need (renderer/src/program_capacity.h).
inline constexpr std::size_t kMaxShadingPrograms = 128U;

/// The program id a shipped shading model occupies. The presets register
/// first and keep these ids, so a document that names one by name
/// resolves to the same program on every run.
constexpr std::uint8_t shading_program_id(ShadingModel model) noexcept {
  return static_cast<std::uint8_t>(model);
}

/// Whether `value` names a shading model this build ships.
constexpr bool shading_model_is_valid(std::uint8_t value) noexcept {
  return value < static_cast<std::uint8_t>(kShadingModelCount);
}

/// Whether `id` is an addressable program id. Addressable is not the same
/// as registered: a key may name an id no program was registered for, and
/// the flush falls back rather than indexing past its table.
constexpr bool shading_program_id_is_addressable(std::uint8_t id) noexcept {
  return static_cast<std::size_t>(id) < kMaxShadingPrograms;
}

/// PBR constants for a draw (albedo, roughness, metallic, opacity) plus the
/// resolved GPU texture handles a material asset may bind. Handles are
/// resolved once at material load/refresh (never per frame, never on a hot
/// path) by resolve_material_textures; kInvalidTextureHandle means "no
/// texture for this slot" (authoring omitted it, or it failed to load and
/// the material falls back to its scalar parameters). normalTexture stays
/// reserved: tangent-space vectors are not part of the vertex format yet,
/// so no pass samples it. A texture slot a shader silently ignores is
/// never exposed.
struct Material final {
  math::Vec3 albedo = math::Vec3(1.0F, 1.0F, 1.0F);
  math::Vec3 emissive = math::Vec3(0.0F, 0.0F, 0.0F);
  float roughness = 0.5F;
  float metallic = 0.0F;
  float opacity = 1.0F;
  ShadingModel shadingModel = ShadingModel::Pbr;
  AlphaMode alphaMode = AlphaMode::Opaque;
  float alphaCutoff = 0.5F;
  math::Vec2 uvTiling = math::Vec2(1.0F, 1.0F);
  math::Vec2 uvOffset = math::Vec2(0.0F, 0.0F);

  TextureHandle albedoTexture = kInvalidTextureHandle;
  TextureHandle normalTexture = kInvalidTextureHandle; // reserved, unused
  // Packed per the glTF metallicRoughness convention: G = roughness,
  // B = metallic. One slot instead of two keeps material draws within the
  // free sampler-unit budget shared with shadows/IBL.
  TextureHandle metallicRoughnessTexture = kInvalidTextureHandle;
  TextureHandle emissiveTexture = kInvalidTextureHandle;
  TextureHandle occlusionTexture = kInvalidTextureHandle; // AO, R channel
  TextureHandle opacityTexture = kInvalidTextureHandle;   // alpha, R channel
  /// The texture slots that sample the mesh's second UV set: the
  /// MaterialTextureSlots::secondUvSet bits (asset_database.h), which
  /// resolve_material_textures copies here with the handles.
  std::uint8_t textureUvSets = 0U;

  /// Values for the parameters the material's program declares beyond
  /// this set (program_parameters.h); zero draws with the defaults.
  MaterialParametersHandle parameters{};

  /// The authored shading program the material names: the content::AssetId
  /// of a .surface asset, or 0 for none, when its shadingModel's preset
  /// shades it.
  std::uint64_t program = 0U;
  /// The program id `program` is registered under (kShadingModelCount up
  /// to kMaxShadingPrograms - 1) once resolve_material_programs has found
  /// it; 0 until then, and for good when it does not load, which leaves
  /// the material shaded by its shadingModel's preset. Runtime only.
  std::uint8_t authoredProgram = 0U;
};

/// What acquiring one authored surface's program reports.
struct AcquiredProgram final {
  /// The program id the surface is registered under, for every material
  /// naming it from now on (kShadingModelCount up to
  /// kMaxShadingPrograms - 1); 0 when no id could be claimed -- no live
  /// render backend, or every id taken -- which leaves a material to its
  /// shading model's preset, to be asked again.
  std::uint8_t programId = 0U;
  /// Whether the program behind programId loaded. A claimed id whose
  /// program did not load is still the surface's: its draws fall back to
  /// the physically-based program, said once by the flush, until it does.
  bool loaded = false;
};

/// The shading program a draw of `material` binds: its authored program
/// once registered, else its shading model's preset.
constexpr std::uint8_t material_program_id(const Material &material) noexcept {
  return (material.authoredProgram != 0U)
             ? material.authoredProgram
             : shading_program_id(material.shadingModel);
}

/// Whether a draw of `material` blends: its alpha mode is Blend, or its
/// opacity is below 1. Render prep keys the transparent half of the draw
/// list off this, and the shader variant selection follows it.
constexpr bool material_is_transparent(const Material &material) noexcept {
  return (material.alphaMode == AlphaMode::Blend) || (material.opacity < 1.0F);
}

} // namespace engine::renderer
