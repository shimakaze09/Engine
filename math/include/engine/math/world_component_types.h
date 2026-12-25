// Declares the plain-data scene component types the runtime World stores
// and the scripting bridge carries: names, tags, lights, scripts, meshes,
// cameras and spring arms, with the ranges their values are held to. They
// live below both modules, like the transform and physics components, so
// scripting binds them without a runtime header and the World re-exports
// them unchanged.

#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "engine/core/asset_identity.h"
#include "engine/core/mesh_asset.h"
#include "engine/core/string_util.h"
#include "engine/math/camera_lens.h"
#include "engine/math/script_behaviours.h"
#include "engine/math/vec3.h"

namespace engine::math {

/// An entity's name: up to 127 bytes of UTF-8 plus the terminator, room
/// for long asset filenames and about 40 CJK characters. Names are looked
/// up by hash, so a longer one is refused, never cut.
struct NameComponent final {
  static constexpr std::size_t kMaxNameLength = 127U; // +1 for null terminator
  char name[kMaxNameLength + 1U] = {};
};

/// The gameplay tags an entity carries, as Godot's groups and Unreal's actor
/// Tags are: up to kMaxTags name tokens (core::name_token_is_valid, at most
/// kMaxTagLength characters), distinct ignoring ASCII case, in the order
/// they were given. Scripts and tools find entities by tag instead of by a
/// unique name (World::find_entities_by_tag). Tags are free-form; a project
/// list of known tags is a later layer over the same text.
struct TagSetComponent final {
  static constexpr std::size_t kMaxTags = 8U;
  static constexpr std::size_t kMaxTagLength = 31U;
  std::uint32_t count = 0U;
  char tags[kMaxTags][kMaxTagLength + 1U] = {};
};

/// True when `tags` holds `tag`, compared ignoring ASCII case.
[[nodiscard]] inline bool tag_set_has(const TagSetComponent &tags,
                                      const char *tag) noexcept {
  const std::size_t count = (tags.count < TagSetComponent::kMaxTags)
                                ? tags.count
                                : TagSetComponent::kMaxTags;
  for (std::size_t i = 0U; i < count; ++i) {
    if (core::equals_ignoring_case(tags.tags[i], tag)) {
      return true;
    }
  }
  return false;
}

/// True when every tag is a terminated name token, the count fits, and no
/// two tags are equal ignoring case: the only sets a World stores.
[[nodiscard]] inline bool
tag_set_is_valid(const TagSetComponent &tags) noexcept {
  if (tags.count > TagSetComponent::kMaxTags) {
    return false;
  }
  for (std::size_t i = 0U; i < tags.count; ++i) {
    const char *tag = tags.tags[i];
    if ((std::memchr(tag, '\0', TagSetComponent::kMaxTagLength + 1U) ==
         nullptr) ||
        !core::name_token_is_valid(tag, TagSetComponent::kMaxTagLength)) {
      return false;
    }
    for (std::size_t j = 0U; j < i; ++j) {
      if (core::equals_ignoring_case(tags.tags[j], tag)) {
        return false;
      }
    }
  }
  return true;
}

/// What adding a tag to a set did.
enum class TagSetAdd : std::uint8_t {
  Added,
  AlreadyPresent,
  InvalidTag,
  Full,
};

/// Appends `tag` unless it is already there (ignoring case), is not a name
/// token of at most kMaxTagLength characters, or the set is full; the set
/// is unchanged on anything but Added. Never truncates.
inline TagSetAdd tag_set_add(TagSetComponent *tags, const char *tag) noexcept {
  if ((tags == nullptr) ||
      !core::name_token_is_valid(tag, TagSetComponent::kMaxTagLength)) {
    return TagSetAdd::InvalidTag;
  }
  if (tag_set_has(*tags, tag)) {
    return TagSetAdd::AlreadyPresent;
  }
  if (tags->count >= TagSetComponent::kMaxTags) {
    return TagSetAdd::Full;
  }
  char *slot = tags->tags[tags->count];
  std::memset(slot, 0, TagSetComponent::kMaxTagLength + 1U);
  std::memcpy(slot, tag, std::strlen(tag));
  ++tags->count;
  return TagSetAdd::Added;
}

/// Removes `tag` (ignoring case), keeping the others in order; false when
/// the set does not hold it.
inline bool tag_set_remove(TagSetComponent *tags, const char *tag) noexcept {
  if (tags == nullptr) {
    return false;
  }
  for (std::size_t i = 0U; i < tags->count; ++i) {
    if (core::equals_ignoring_case(tags->tags[i], tag)) {
      for (std::size_t j = i + 1U; j < tags->count; ++j) {
        std::memcpy(tags->tags[j - 1U], tags->tags[j],
                    TagSetComponent::kMaxTagLength + 1U);
      }
      --tags->count;
      std::memset(tags->tags[tags->count], 0,
                  TagSetComponent::kMaxTagLength + 1U);
      return true;
    }
  }
  return false;
}

/// Enumerates light type values used by the engine.
enum class LightType : std::uint8_t { Directional = 0, Point = 1 };

/// Number of LightType values; a stored type at or past it is one this
/// build does not know, and every ingress refuses it rather than guess.
inline constexpr std::uint32_t kLightTypeCount = 2U;

/// True when `type` names a LightType this build knows.
[[nodiscard]] constexpr bool light_type_known(std::uint32_t type) noexcept {
  return type < kLightTypeCount;
}

/// The render layer a new mesh is on: bit 0.
inline constexpr std::uint32_t kRenderLayerDefault = 1U;
/// A culling mask that draws every render layer, a camera's default.
inline constexpr std::uint32_t kRenderLayersAll = 0xFFFFFFFFU;

/// Directional or point light: color, direction, and intensity.
struct LightComponent final {
  math::Vec3 color = math::Vec3(1.0F, 1.0F, 1.0F);
  math::Vec3 direction = math::Vec3(0.4F, -1.0F, 0.6F);
  float intensity = 1.0F;
  LightType type = LightType::Directional;
  /// The render layers the light reaches (Unity's Light.cullingMask,
  /// Godot's Light3D.light_cull_mask): it lights a mesh only when the
  /// mesh's layers share a bit with it. Every layer by default.
  std::uint32_t cullingMask = kRenderLayersAll;
};

/// Point light with color, intensity, and attenuation radius.
struct PointLightComponent final {
  math::Vec3 color = math::Vec3(1.0F, 1.0F, 1.0F);
  float intensity = 1.0F;
  float radius = 10.0F;
  /// Renders a cubemap depth pass for this light when set; the four
  /// nearest flagged lights cast per frame.
  bool castShadow = false;
  /// The render layers the light reaches (Unity's Light.cullingMask,
  /// Godot's Light3D.light_cull_mask): it lights a mesh only when the
  /// mesh's layers share a bit with it. Every layer by default.
  std::uint32_t cullingMask = kRenderLayersAll;
};

/// Spot light: color, direction, cone angles (radians), and radius.
struct SpotLightComponent final {
  math::Vec3 color = math::Vec3(1.0F, 1.0F, 1.0F);
  math::Vec3 direction = math::Vec3(0.0F, -1.0F, 0.0F);
  float intensity = 1.0F;
  float radius = 10.0F;
  float innerConeAngle = 0.3491F; // ~20 degrees in radians
  float outerConeAngle = 0.5236F; // ~30 degrees in radians
  /// Renders a depth pass for this light when set; the four nearest
  /// flagged lights cast per frame.
  bool castShadow = false;
  /// The render layers the light reaches (Unity's Light.cullingMask,
  /// Godot's Light3D.light_cull_mask): it lights a mesh only when the
  /// mesh's layers share a bit with it. Every layer by default.
  std::uint32_t cullingMask = kRenderLayersAll;
};

// Renderer-facing component; keep minimal to avoid bloating draw commands.
// When the material reference resolves, render prep uses that material
// asset's parameters; the inline fields below are the fallback.
// sceneCaptureSourceId names the persistent id of an entity carrying an
// enabled SceneCaptureComponent; when resolvable, that capture's output
// becomes this mesh's albedo texture (overriding any material texture).
//
// `meshRef` and `materialRef` are the authored identities: they are what a
// scene or prefab carries, and they survive the asset being renamed,
// moved or recooked. The two ids beside them are the resolution's
// result — the catalog's current answer for where those assets live — so
// they are runtime state, never serialized, and empty until the reference
// pass has run.
struct MeshComponent final {
  core::AssetRef meshRef{};
  core::AssetRef materialRef{};
  std::uint64_t meshAssetId = 0ULL;
  std::uint64_t materialAssetId = 0ULL;
  math::Vec3 albedo = math::Vec3(1.0F, 1.0F, 1.0F);
  float roughness = 0.5F;
  float metallic = 0.0F;
  float opacity = 1.0F;
  std::uint32_t sceneCaptureSourceId = 0U;
  /// The render layers the mesh is on, one bit each: a view draws it only
  /// when the view's culling mask shares a bit with it (Unity's layer
  /// against Camera.cullingMask, Godot's VisualInstance3D.layers). Zero
  /// puts it on none, so no camera draws it.
  std::uint32_t layers = kRenderLayerDefault;
  /// Whether the mesh casts shadows (Unity's Cast Shadows, Unreal's Cast
  /// Shadow). Off, it is in no shadow map and still lit and shadowed.
  bool castShadows = true;
  /// Whether shadows fall on the mesh (Unity's Receive Shadows, Godot's
  /// per-material shadow receiving). Off, no shadow map darkens it, and it
  /// still casts its own.
  bool receiveShadows = true;
};

// The materials of a mesh's sections past the first: entry k - 1 is
// material slot k's (core::MeshAssetSection::materialSlot), and slot 0 is
// the MeshComponent's own material. A separate component, so only an
// entity whose mesh has several sections pays for its slots. `materialRefs`
// are the authored identities; `materialAssetIds` beside them are what the
// reference pass resolved each to, runtime state never serialized. A slot
// with no material, or one that is not loaded, draws with slot 0's.
struct MaterialSlotsComponent final {
  static constexpr std::size_t kSlots = core::kMaxMeshSections - 1U;

  core::AssetRef materialRefs[kSlots] = {};
  std::uint64_t materialAssetIds[kSlots] = {};
};

/// First-class authored camera. Pose is never stored here: it
/// comes from the entity's world transform (looks along the rotated -Z
/// axis, up is the rotated +Y axis, matching SceneCaptureComponent's
/// convention) so authoring a camera never duplicates Transform state.
/// update_persistent_cameras publishes the derived pose into the owning
/// World's CameraManager priority stack every frame, so an authored camera
/// participates in the same priority/blend/shake model Lua-pushed and
/// spring-arm cameras already use -- it is not a second camera stack.
/// `projection` selects the render path's real projection: the
/// flush, render-prep culling, cascaded shadows, and lighting all honor
/// Orthographic (half-height `orthographicSize`), while the sky pass keeps
/// perspective directional sampling — parallel rays would all sample one
/// sky direction.
/// When the owning entity also carries a SpringArmComponent, the spring arm
/// supplies position/target (its collision-aware boom) and this component
/// only contributes fovRadians/near/far/priority/blendSpeed/active -- the
/// standard authored third-person rig.
struct CameraComponent final {
  std::uint32_t projection = 0U; // CameraProjection::Perspective
  float fovRadians = 1.0471975512F; // 60 degrees; used when Perspective
  float orthographicSize = 5.0F;    // half-height, world units; Orthographic
  float nearPlane = 0.1F;
  float farPlane = 100.0F;
  float priority = 0.0F;
  /// How much of the view CameraManager gives this camera each second once
  /// it is the preferred one: at 1 a hand-over to it takes a second. 0 cuts
  /// to it at once.
  float blendSpeed = 5.0F;
  bool active = true;
  /// The render layers the camera draws: a mesh shows only when its layers
  /// share a bit with this mask (Unity's Camera.cullingMask, Godot's
  /// Camera3D.cull_mask). Hidden meshes cast no shadow in its view.
  std::uint32_t cullingMask = kRenderLayersAll;
  /// The render layers the camera draws over its finished image instead,
  /// after the display transform, so their surfaces show their authored
  /// colour exactly (a UI plane, a mask, a colour key), as Unity's Render
  /// Objects after post-processing do. A mesh on one of them is in no other
  /// pass of the view: not lit, not shadowed, not in the captures. None by
  /// default.
  std::uint32_t overlayMask = 0U;
  /// The Post Profile that finishes this camera's image; nil finishes it
  /// with the project's r_tonemap_operator and r_exposure and no grade.
  core::AssetRef postProfileRef{};
};

namespace detail {

/// `value`, or 0 in place of a finite one below it.
[[nodiscard]] inline float raised_to_zero(float value) noexcept {
  return (std::isfinite(value) && (value < 0.0F)) ? 0.0F : value;
}

} // namespace detail

/// What `camera` takes its picture with.
[[nodiscard]] inline CameraLens
lens_of(const CameraComponent &camera) noexcept {
  return {camera.projection, camera.fovRadians, camera.orthographicSize,
          camera.nearPlane, camera.farPlane};
}

/// True when the game can show `camera`: a valid lens (camera_lens_is_valid),
/// a finite priority, and a finite blend speed of 0 or more.
[[nodiscard]] inline bool
camera_is_valid(const CameraComponent &camera) noexcept {
  return camera_lens_is_valid(lens_of(camera)) &&
         std::isfinite(camera.priority) && std::isfinite(camera.blendSpeed) &&
         (camera.blendSpeed >= 0.0F);
}

/// `camera` with what the game could not show it with brought to the nearest
/// it can (nearest_valid_lens; a negative blend speed to 0). What has no
/// nearest stays for camera_is_valid to refuse.
[[nodiscard]] inline CameraComponent
nearest_valid_camera(CameraComponent camera) noexcept {
  const CameraLens lens = nearest_valid_lens(lens_of(camera));
  camera.fovRadians = lens.fovRadians;
  camera.orthographicSize = lens.orthographicSize;
  camera.nearPlane = lens.nearPlane;
  camera.farPlane = lens.farPlane;
  camera.blendSpeed = detail::raised_to_zero(camera.blendSpeed);
  return camera;
}

/// SpringArmComponent::currentLength of an arm that stands nowhere yet.
inline constexpr float kSpringArmNotPlaced = -1.0F;

/// Spring arm component: drives a third-person camera boom that shortens on
/// collision and smoothly interpolates length. All but currentLength is
/// authored; that is what the last update left, never serialized.
struct SpringArmComponent final {
  float armLength = 5.0F; ///< Desired arm length (world units).
  /// Interpolated length after collision (world units). Negative until the
  /// arm's first update, and again while its Camera is off: the next update
  /// stands it at once at the length it comes to rest at.
  float currentLength = kSpringArmNotPlaced;
  math::Vec3 offset =
      math::Vec3(0.0F, 1.0F, 0.0F); ///< Entity-local pivot offset (scaled and
                                    ///< rotated into world space).
  /// How fast the arm stretches back to its length, as the rate per second
  /// of an exponential approach. At 0 it does not lag: it is back at once.
  float lagSpeed = 8.0F;
  float collisionRadius = 0.25F; ///< Sphere sweep radius.
  bool collisionEnabled = true;  ///< Sweep-clamp the arm against colliders.
};

/// True when every authored value of `arm` is finite, its lag speed and
/// collision radius 0 or more.
[[nodiscard]] inline bool
spring_arm_is_valid(const SpringArmComponent &arm) noexcept {
  return std::isfinite(arm.armLength) && std::isfinite(arm.offset.x) &&
         std::isfinite(arm.offset.y) && std::isfinite(arm.offset.z) &&
         std::isfinite(arm.lagSpeed) && (arm.lagSpeed >= 0.0F) &&
         std::isfinite(arm.collisionRadius) && (arm.collisionRadius >= 0.0F);
}

/// `arm` with a negative lag speed or collision radius at 0. What is not
/// finite stays for spring_arm_is_valid to refuse.
[[nodiscard]] inline SpringArmComponent
nearest_valid_spring_arm(SpringArmComponent arm) noexcept {
  arm.lagSpeed = detail::raised_to_zero(arm.lagSpeed);
  arm.collisionRadius = detail::raised_to_zero(arm.collisionRadius);
  return arm;
}

/// Character controller (Unity's CharacterController, Godot's
/// CharacterBody3D): its entity's own Capsule Collider, moved by a script's
/// displacement through runtime::move_character, which slides it along what
/// it meets, climbs steps and keeps it off steep slopes. It is not a
/// rigid body: gravity, jumping and speed are the script's. Only the three
/// settings are authored; the rest is what the last move found, never
/// serialized.
struct CharacterControllerComponent final {
  /// The steepest slope walked on, in degrees, from 0 to 89.
  float slopeLimit = 45.0F;
  /// The highest step climbed without jumping, in metres, from 0 to 10.
  float stepOffset = 0.3F;
  /// The gap kept between the capsule and what it touches, in metres, from
  /// 0.001 to 1.
  float skinWidth = 0.02F;
  /// Whether the last move ended on walkable ground.
  bool grounded = false;
  /// What the last move touched: physics::kCharacterCollided* bits.
  std::uint32_t collisionFlags = 0U;
};

/// True when every setting is finite and in its range.
inline bool
character_controller_is_valid(const CharacterControllerComponent &c) noexcept {
  return (c.slopeLimit >= 0.0F) && (c.slopeLimit <= 89.0F) &&
         (c.stepOffset >= 0.0F) && (c.stepOffset <= 10.0F) &&
         (c.skinWidth >= 0.001F) && (c.skinWidth <= 1.0F);
}

/// Navigation agent (Unity's NavMeshAgent, Godot's NavigationAgent3D): its
/// entity walks a path on the scene's navigation meshes to a destination a
/// script sets, one fixed step at a time, through its Character Controller
/// when it has one. Only the movement settings are authored; the
/// destination, the path and the speed reached are runtime state the frame
/// pipeline holds (runtime/nav_agent.h), never serialized.
struct NavAgentComponent final {
  /// The top speed, in metres per second, from 0.01 to 100.
  float speed = 3.5F;
  /// How fast it speeds up and brakes, in metres per second squared, from
  /// 0.01 to 1000.
  float acceleration = 8.0F;
  /// How fast it turns to face where it walks, in degrees per second, from
  /// 0 to 3600; 0 leaves its facing alone.
  float angularSpeed = 360.0F;
  /// How close to the destination counts as arrived, in metres, from 0 to
  /// 10.
  float stoppingDistance = 0.1F;
  /// The height of the entity's origin above the surface it walks, in
  /// metres, from -10 to 10: half a capsule's height for a character whose
  /// origin is the capsule's centre.
  float baseOffset = 0.0F;
};

/// True when every setting is finite and in its range.
inline bool nav_agent_is_valid(const NavAgentComponent &c) noexcept {
  return (c.speed >= 0.01F) && (c.speed <= 100.0F) &&
         (c.acceleration >= 0.01F) && (c.acceleration <= 1000.0F) &&
         (c.angularSpeed >= 0.0F) && (c.angularSpeed <= 3600.0F) &&
         (c.stoppingDistance >= 0.0F) && (c.stoppingDistance <= 10.0F) &&
         (c.baseOffset >= -10.0F) && (c.baseOffset <= 10.0F);
}

/// Mixer buses an AudioSource can play into: audio::AudioBus's Master (0),
/// Music (1) and Sfx (2), which this layer cannot name. A stored bus at or
/// past this count is one this build does not know, and is refused.
inline constexpr std::uint32_t kAudioSourceBusCount = 3U;

/// An authored sound emitter (Unity's AudioSource, Godot's
/// AudioStreamPlayer3D): the sound it plays and how. The voice playing it
/// is runtime state the frame pipeline holds
/// (engine/runtime/audio_sources.h), never serialized.
struct AudioSourceComponent final {
  /// The Sound asset it plays.
  core::AssetRef soundRef{};
  /// The bus it mixes into: 0 Master, 1 Music, 2 Sfx.
  std::uint32_t bus = 2U;
  /// Gain, from 0 to 4.
  float volume = 1.0F;
  /// Playback rate, from 0.1 to 4.
  float pitch = 1.0F;
  /// Distance within which a spatial source plays at full volume, in
  /// metres, from 0.01 to 1000: audio's kDefaultMinAudibleDistance.
  float minDistance = 8.0F;
  /// How fast a spatial source falls off past minDistance, from 0 to 10;
  /// 1 is the physical inverse law.
  float rolloff = 1.0F;
  /// A disabled source is silent and starts nothing.
  bool enabled = true;
  /// Whether play starts it.
  bool playOnStart = true;
  bool loop = false;
  /// Whether it plays at its entity's position, else flat (2D).
  bool spatial = true;
};

/// True when every setting is in its range and the bus is one this build
/// knows. NaN fails every comparison, so it is refused too.
inline bool audio_source_is_valid(const AudioSourceComponent &c) noexcept {
  return (c.bus < kAudioSourceBusCount) && (c.volume >= 0.0F) &&
         (c.volume <= 4.0F) && (c.pitch >= 0.1F) && (c.pitch <= 4.0F) &&
         (c.minDistance >= 0.01F) && (c.minDistance <= 1000.0F) &&
         (c.rolloff >= 0.0F) && (c.rolloff <= 10.0F);
}

/// What a script, an agent or the editor asks of a playing AudioSource
/// (engine/runtime/audio_sources.h). Scripts and the console pass these
/// values, so a new one is appended, never inserted.
enum class AudioSourceCommand : std::uint8_t {
  Play,   ///< Start the sound from its beginning, replacing what played.
  Stop,   ///< Silence it until the next Play.
  Pause,  ///< Hold it where it is.
  Resume, ///< Continue a paused sound.
};
/// How many AudioSourceCommand values this build knows.
inline constexpr std::uint32_t kAudioSourceCommandCount = 4U;

/// An authored particle emitter (Unity's Particle System component,
/// Unreal's Niagara component): the Particle System asset it plays and
/// how. Its particles are runtime state the frame pipeline holds
/// (engine/runtime/particle_emitters.h), never serialized.
struct ParticleEmitterComponent final {
  /// The Particle System asset it plays; nil emits nothing.
  core::AssetRef systemRef{};
  /// The seed of its random stream; 0 derives one from the entity, so two
  /// emitters of one asset differ.
  std::uint32_t seed = 0U;
  /// A disabled emitter shows nothing and emits nothing.
  bool enabled = true;
  /// Whether play starts it.
  bool playOnStart = true;
  /// Whether its particles stay where they were spawned as it moves,
  /// rather than moving with it.
  bool worldSpace = true;
};

/// What a script or agent asks of a ParticleEmitter.
enum class ParticleEmitterCommand : std::uint8_t {
  Play,  ///< Start the emission cycle again from its beginning.
  Stop,  ///< Stop emitting; living particles live out their lives.
  Clear, ///< Remove every living particle.
};

/// How many ParticleEmitterCommand values this build knows.
inline constexpr std::uint32_t kParticleEmitterCommandCount = 3U;

} // namespace engine::math
