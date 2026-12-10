// Implements the Scene view's Audio Source gizmo declared in
// editor_audio_gizmo.h.

#include "editor_audio_gizmo.h"

#include <cmath>

#include "engine/audio/audio.h"
#include "engine/core/debug_draw.h"

namespace engine::editor {

namespace {

/// The marker drawn for a flat source, as for a light without a range.
constexpr float kMarkerRadius = 0.2F;
constexpr core::DebugColor kFullVolumeColor{0.4F, 0.8F, 1.0F, 0.9F};
constexpr core::DebugColor kFalloffColor{0.4F, 0.8F, 1.0F, 0.35F};

} // namespace

AudioSourceGizmoRadii
audio_source_gizmo_radii(const runtime::AudioSourceComponent &source) noexcept {
  audio::PlayParams params{};
  params.minDistance = source.minDistance;
  params.rolloff = source.rolloff;
  const float falloff = audio::distance_at_gain(kAudioGizmoFalloffGain, params);
  return AudioSourceGizmoRadii{source.minDistance,
                               std::isfinite(falloff) ? falloff : 0.0F};
}

void draw_audio_source_gizmo(const runtime::World &world,
                             runtime::Entity entity) noexcept {
  runtime::AudioSourceComponent source{};
  if (!world.get_audio_source(entity, &source)) {
    return;
  }
  const runtime::WorldTransform *transform =
      world.get_world_transform_read_ptr(entity);
  const math::Vec3 position =
      (transform != nullptr) ? transform->position : math::Vec3();
  const core::DebugVec3 center{position.x, position.y, position.z};
  if (!source.spatial) {
    core::debug_draw_sphere(center, kMarkerRadius, kFullVolumeColor);
    return;
  }
  const AudioSourceGizmoRadii radii = audio_source_gizmo_radii(source);
  core::debug_draw_sphere(center, radii.fullVolume, kFullVolumeColor);
  if (radii.falloff > 0.0F) {
    core::debug_draw_sphere(center, radii.falloff, kFalloffColor);
  }
}

} // namespace engine::editor
