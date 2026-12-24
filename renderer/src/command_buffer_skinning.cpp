// Implements the renderer's per-frame skin-palette store: bone palettes
// submitted by render prep, clamped to the fixed slot and joint budgets,
// and consumed by the skinned draw paths of every view flushed.

#include "engine/renderer/command_buffer.h"

#include <cstddef>

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "engine/core/logging.h"

namespace engine::renderer {

namespace {
constexpr const char *kSkinningLogChannel = "renderer";
} // namespace

void set_skin_palettes(const SkinPalette *palettes,
                       std::size_t count) noexcept {
  RendererContext &context = renderer_context();
  if ((palettes == nullptr) && (count > 0U)) {
    core::log_message(core::LogLevel::Error, kSkinningLogChannel,
                      "skin palette array is null");
    context.skinPaletteCount = 0U;
    return;
  }

  if (count > kMaxSkinPalettes) {
    core::log_message(core::LogLevel::Warning, kSkinningLogChannel,
                      "skin palettes exceed slot count; extra palettes "
                      "dropped");
    count = kMaxSkinPalettes;
  }

  for (std::size_t i = 0U; i < count; ++i) {
    context.skinPalettes[i] = palettes[i];
    if (context.skinPalettes[i].jointCount > kMaxSkinPaletteJoints) {
      context.skinPalettes[i].jointCount =
          static_cast<std::uint32_t>(kMaxSkinPaletteJoints);
    }
  }
  context.skinPaletteCount = count;
}

std::size_t skin_palette_count() noexcept {
  return renderer_context().skinPaletteCount;
}

bool upload_bone_palette(const RenderDevice *dev, std::uint32_t paletteIndex,
                         ShaderParam bonesParam,
                         std::uint32_t *lastUploaded) noexcept {
  const RendererContext &context = renderer_context();
  if (!bonesParam.valid() || (dev == nullptr) ||
      (dev->set_param_mat4_array == nullptr) || (lastUploaded == nullptr) ||
      (paletteIndex >= context.skinPaletteCount)) {
    return false;
  }

  const SkinPalette &palette = context.skinPalettes[paletteIndex];
  if (palette.jointCount == 0U) {
    return false;
  }
  // Plain-array palettes are per-program uniform state, so the caller
  // passes its program's cache slot; the set applies to the currently
  // bound (skinned) program.
  if (*lastUploaded == paletteIndex) {
    return true;
  }
  *lastUploaded = paletteIndex;

  dev->set_param_mat4_array(
      bonesParam, &palette.joints[0].columns[0].x,
      static_cast<std::int32_t>(palette.jointCount));
  return true;
}

} // namespace engine::renderer
