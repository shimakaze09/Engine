// Declares the Scene view's gizmo for a selected Audio Source: a spatial
// source's attenuation as two wire spheres about its entity, out to where
// it plays at full volume (its Min Distance) and out to where it has
// fallen to a tenth of that; a flat (2D) source, which distance does not
// change, as a marker.

#pragma once

#include "engine/runtime/world.h"

namespace engine::editor {

/// The share of full gain the outer sphere marks: a tenth (-20 dB), where
/// a source has faded well below what plays near it.
inline constexpr float kAudioGizmoFalloffGain = 0.1F;

/// The radii, in metres, a spatial source's gizmo draws.
struct AudioSourceGizmoRadii final {
  /// Min Distance: full gain within it.
  float fullVolume = 0.0F;
  /// Where the gain has fallen to kAudioGizmoFalloffGain, by the mixer's
  /// own model (audio::distance_at_gain); 0 when it never does (no
  /// rolloff), and the sphere is not drawn.
  float falloff = 0.0F;
};

/// The radii of `source`'s gizmo, whether or not it is spatial.
AudioSourceGizmoRadii
audio_source_gizmo_radii(const runtime::AudioSourceComponent &source) noexcept;

/// Queues, as this frame's debug shapes, the gizmo of `entity`'s Audio
/// Source about where its mesh is drawn `alpha` of the way through the last
/// fixed step; nothing when it has none.
void draw_audio_source_gizmo(const runtime::World &world,
                             runtime::Entity entity, float alpha) noexcept;

} // namespace engine::editor
