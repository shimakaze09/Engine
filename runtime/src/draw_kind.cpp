// Implements the packing of a draw's kind declared in draw_kind.h.

#include "draw_kind.h"

#include <limits>

#include "engine/renderer/texture_handle.h"

namespace engine::runtime {

namespace {

/// The program id takes the low bits, as many as a draw key gives it, and
/// each property of draw_kind one of the bits above them.
constexpr unsigned int kProgramBits = 7U;
constexpr unsigned int kProperties = 9U;
static_assert((std::size_t{1} << kProgramBits) == renderer::kMaxShadingPrograms,
              "a kind holds every program id");
static_assert((std::size_t{1} << (kProgramBits + kProperties)) ==
                  kDrawKindCount,
              "a kind holds its program id and its properties");
static_assert((kDrawKindCount - 1U) <= std::numeric_limits<DrawKind>::max(),
              "a DrawKind holds every kind");

/// Whether the passes discard fragments of `material` against its opacity
/// texture, which takes other programs than a whole surface does.
bool is_cut_out(const renderer::Material &material) noexcept {
  return (material.alphaMode == renderer::AlphaMode::Mask) &&
         (material.opacityTexture != renderer::kInvalidTextureHandle);
}

} // namespace

DrawKind draw_kind(const renderer::Material &material,
                   const renderer::GpuMesh &mesh, DrawUse use) noexcept {
  const bool properties[kProperties] = {
      renderer::material_is_transparent(material),
      is_cut_out(material),
      mesh.hasUV1,
      mesh.hasColor,
      mesh.hasSkin,
      mesh.indexCount > 0U,
      mesh.hasSkin && use.posed,
      use.overlay,
      use.mirrored};
  std::uint32_t kind = renderer::material_program_id(material);
  unsigned int bit = kProgramBits;
  for (const bool property : properties) {
    kind |= std::uint32_t{property} << bit;
    ++bit;
  }
  return static_cast<DrawKind>(kind);
}

} // namespace engine::runtime
