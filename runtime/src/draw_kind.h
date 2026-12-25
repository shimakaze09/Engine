// Declares the kind of a draw: everything about it that decides which device
// pipelines it draws with, apart from the passes of the view it is in. Two
// draws of one kind share every pipeline, whatever their mesh, textures and
// place, so a view that has drawn one of each kind a scene holds has made
// every pipeline the scene's draws will ask it for.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/renderer/material.h"
#include "engine/renderer/mesh_loader.h"

namespace engine::runtime {

/// A draw's kind, packed below kDrawKindCount so a set of kinds is a bitset.
using DrawKind = std::uint16_t;

/// One past the largest DrawKind.
inline constexpr std::size_t kDrawKindCount = 1U << 16U;

/// How a mesh is drawn, beside the material and the mesh themselves.
struct DrawUse final {
  /// Posed by a skin palette. Read for a skinned mesh only: any other draws
  /// as it is.
  bool posed = false;
  /// On one of the camera's overlay layers, so drawn over the finished image
  /// (renderer::kPassOverlay).
  bool overlay = false;
  /// Drawn as its mesh's mirror image (renderer::DrawCommand::mirrored), so
  /// with the culling of a side the other way round.
  bool mirrored = false;
};

/// The kind a draw of `mesh` in `material` is of, used as `use` says: the
/// material's shading program, whether it blends and whether it is cut out by
/// a mask, the mesh's vertex streams and whether it has indices, without
/// which it never joins an instanced draw, and the use. Cannot fail.
DrawKind draw_kind(const renderer::Material &material,
                   const renderer::GpuMesh &mesh, DrawUse use) noexcept;

} // namespace engine::runtime
