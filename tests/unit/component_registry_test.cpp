// Cross-validates every persistent-component registry row through the
// production serializers (audit N-16): each component type round-trips a
// non-default value through save_scene/load_scene (staged world + commit
// copy + count invariant included) and save_prefab/instantiate_prefab, and
// the reloaded component is compared field-by-field against the original.
// The rows expand from ENGINE_PERSISTENT_COMPONENT_TABLE, so adding a
// registry row without a make_test_value/components_equal overload here
// fails to compile. Serialized floats round-trip exactly (%.9g), so every
// comparison is exact.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#include "component_registry.h"
#include "engine/core/asset_identity.h"
#include "engine/runtime/prefab_serializer.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"

using namespace engine::runtime;

namespace {

constexpr const char *kPrefabPath = "component_registry_prefab_temp.json";
constexpr PersistentId kParentPersistentId = 7001U;
constexpr PersistentId kSubjectPersistentId = 7002U;
constexpr std::size_t kSceneBufferSize = 64U * 1024U;

/// Authored mesh and material identities for the MeshComponent row. The
/// resolved ids beside them are runtime state the serializers never write,
/// so only the references take part in the round trip.
constexpr engine::core::AssetRef kRegistryMeshRef{
    engine::core::AssetGuid{0x0123456789abcdefULL, 0xfedcba9876543210ULL}, 0U};
constexpr engine::core::AssetRef kRegistryMaterialRef{
    engine::core::AssetGuid{0x1122334455667788ULL, 0x99aabbccddeeff00ULL},
    0x4dULL};
/// Authored environment identity for the SkyLightComponent row.
constexpr engine::core::AssetRef kRegistryEnvironmentRef{
    engine::core::AssetGuid{0x0a1b2c3d4e5f6071ULL, 0x8192a3b4c5d6e7f8ULL}, 0U};

void remove_prefab_file() noexcept {
  static_cast<void>(std::remove(kPrefabPath));
}

/// Writes raw prefab JSON for the legacy/compatibility cases.
bool write_prefab_text(const char *text) noexcept {
  if (text == nullptr) {
    return false;
  }

  FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, kPrefabPath, "wb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(kPrefabPath, "wb");
#endif
  if (file == nullptr) {
    return false;
  }

  const std::size_t size = std::strlen(text);
  const std::size_t written = std::fwrite(text, 1U, size, file);
  std::fclose(file);
  return written == size;
}

/// Exact Vec3 comparison (serialized floats round-trip exactly).
bool vec3_equal(const engine::math::Vec3 &a,
                const engine::math::Vec3 &b) noexcept {
  return (a.x == b.x) && (a.y == b.y) && (a.z == b.z);
}

/// Exact Quat comparison (serialized floats round-trip exactly).
bool quat_equal(const engine::math::Quat &a,
                const engine::math::Quat &b) noexcept {
  return (a.x == b.x) && (a.y == b.y) && (a.z == b.z) && (a.w == b.w);
}

// --- Per-row non-default test values and persisted-field comparators -------
// One overload pair per registry row; every value differs from the field's
// default so a dropped field cannot pass unnoticed. Comparators cover
// exactly the field set the codecs persist.

void make_test_value(Transform *out) noexcept {
  out->position = engine::math::Vec3(1.5F, -2.25F, 3.75F);
  out->rotation = engine::math::Quat(0.0F, 1.0F, 0.0F, 0.0F);
  out->scale = engine::math::Vec3(2.0F, 0.5F, 1.25F);
  out->parentId = kParentPersistentId;
}

bool components_equal(const Transform &a, const Transform &b) noexcept {
  return vec3_equal(a.position, b.position) &&
         quat_equal(a.rotation, b.rotation) && vec3_equal(a.scale, b.scale) &&
         (a.parentId == b.parentId);
}

/// The value a prefab instance carries for a source `value`: identity for
/// every row except Transform and Mesh. A prefab is a single-entity template,
/// so its instance is always a root — the source parent's persistent id is
/// never written or honored, even when the target scene owns an entity under
/// that id (the scene round trip above keeps the parent link intact). A
/// mesh's capture source names an entity outside the prefab, so the
/// instance keeps none (#1544).
template <typename Component>
Component prefab_instance_value(const Component &value) noexcept {
  return value;
}

Transform prefab_instance_value(const Transform &value) noexcept {
  Transform root = value;
  root.parentId = kInvalidPersistentId;
  return root;
}

MeshComponent prefab_instance_value(const MeshComponent &value) noexcept {
  MeshComponent instance = value;
  instance.sceneCaptureSourceId = 0U;
  return instance;
}

void make_test_value(RigidBody *out) noexcept {
  out->velocity = engine::math::Vec3(1.25F, -2.5F, 3.5F);
  out->acceleration = engine::math::Vec3(0.5F, 9.75F, -1.5F);
  out->angularVelocity = engine::math::Vec3(0.25F, 0.5F, -0.75F);
  out->inverseMass = 0.5F;
  out->inverseInertia = engine::math::Vec3(0.25F, 0.5F, 0.125F);
  out->inertiaAuthored = true;
  out->sleeping = true;
  out->gravityScale = 0.25F;
}

bool components_equal(const RigidBody &a, const RigidBody &b) noexcept {
  return vec3_equal(a.velocity, b.velocity) &&
         vec3_equal(a.acceleration, b.acceleration) &&
         vec3_equal(a.angularVelocity, b.angularVelocity) &&
         (a.inverseMass == b.inverseMass) &&
         vec3_equal(a.inverseInertia, b.inverseInertia) &&
         (a.inertiaAuthored == b.inertiaAuthored) &&
         (a.sleeping == b.sleeping) && (a.gravityScale == b.gravityScale);
}

void make_test_value(Collider *out) noexcept {
  out->shape = ColliderShape::Sphere;
  out->hullSource = HullSource::None;
  out->localPosition = engine::math::Vec3(0.25F, 0.5F, -0.75F);
  out->localRotation = engine::math::Quat(0.0F, 0.0F, 1.0F, 0.0F);
  out->halfExtents = engine::math::Vec3(0.75F, 1.5F, 2.25F);
  out->restitution = 0.625F;
  out->staticFriction = 0.75F;
  out->dynamicFriction = 0.125F;
  out->density = 2.5F;
  out->collisionLayer = 3U;
  out->collisionMask = 5U;
  out->isTrigger = true;
}

bool components_equal(const Collider &a, const Collider &b) noexcept {
  return (a.shape == b.shape) && (a.hullSource == b.hullSource) &&
         vec3_equal(a.localPosition, b.localPosition) &&
         quat_equal(a.localRotation, b.localRotation) &&
         vec3_equal(a.halfExtents, b.halfExtents) &&
         (a.restitution == b.restitution) &&
         (a.staticFriction == b.staticFriction) &&
         (a.dynamicFriction == b.dynamicFriction) && (a.density == b.density) &&
         (a.collisionLayer == b.collisionLayer) &&
         (a.collisionMask == b.collisionMask) && (a.isTrigger == b.isTrigger);
}

void make_test_value(MeshComponent *out) noexcept {
  out->meshRef = kRegistryMeshRef;
  out->materialRef = kRegistryMaterialRef;
  out->albedo = engine::math::Vec3(0.25F, 0.5F, 0.75F);
  out->roughness = 0.375F;
  out->metallic = 0.625F;
  out->opacity = 0.5F;
  out->sceneCaptureSourceId = 9U;
}

bool components_equal(const MeshComponent &a, const MeshComponent &b) noexcept {
  return (a.meshRef == b.meshRef) && (a.materialRef == b.materialRef) &&
         vec3_equal(a.albedo, b.albedo) && (a.roughness == b.roughness) &&
         (a.metallic == b.metallic) && (a.opacity == b.opacity) &&
         (a.sceneCaptureSourceId == b.sceneCaptureSourceId);
}

void make_test_value(NameComponent *out) noexcept {
  std::snprintf(out->name, sizeof(out->name), "%s", "Registry \"Subject\"");
}

bool components_equal(const NameComponent &a, const NameComponent &b) noexcept {
  return std::strcmp(a.name, b.name) == 0;
}

void make_test_value(LightComponent *out) noexcept {
  out->color = engine::math::Vec3(0.75F, 0.5F, 0.25F);
  out->direction = engine::math::Vec3(1.0F, 0.25F, -0.5F);
  out->intensity = 2.5F;
  out->type = LightType::Point;
}

bool components_equal(const LightComponent &a,
                      const LightComponent &b) noexcept {
  return vec3_equal(a.color, b.color) && vec3_equal(a.direction, b.direction) &&
         (a.intensity == b.intensity) && (a.type == b.type);
}

void make_test_value(ScriptComponent *out) noexcept {
  std::snprintf(out->behaviours[0].scriptPath, sizeof(out->behaviours[0].scriptPath), "%s",
                "assets/scripts/registry_subject.lua");
}

bool components_equal(const ScriptComponent &a,
                      const ScriptComponent &b) noexcept {
  return std::strcmp(a.behaviours[0].scriptPath, b.behaviours[0].scriptPath) == 0;
}

void make_test_value(SpringArmComponent *out) noexcept {
  out->armLength = 4.5F;
  out->currentLength = 3.25F;
  out->offset = engine::math::Vec3(0.5F, 1.5F, -0.75F);
  out->lagSpeed = 7.5F;
  out->collisionRadius = 0.375F;
  out->collisionEnabled = false;
}

/// The length the source's arm had come to is run state: an arm read back
/// stands nowhere yet, whatever the source's did (#1699).
bool components_equal(const SpringArmComponent &a,
                      const SpringArmComponent &b) noexcept {
  return (a.armLength == b.armLength) &&
         (b.currentLength == engine::math::kSpringArmNotPlaced) &&
         vec3_equal(a.offset, b.offset) && (a.lagSpeed == b.lagSpeed) &&
         (a.collisionRadius == b.collisionRadius) &&
         (a.collisionEnabled == b.collisionEnabled);
}

void make_test_value(PointLightComponent *out) noexcept {
  out->color = engine::math::Vec3(0.25F, 0.5F, 0.75F);
  out->intensity = 3.5F;
  out->radius = 12.5F;
  out->castShadow = true;
}

bool components_equal(const PointLightComponent &a,
                      const PointLightComponent &b) noexcept {
  return vec3_equal(a.color, b.color) && (a.intensity == b.intensity) &&
         (a.radius == b.radius) && (a.castShadow == b.castShadow);
}

void make_test_value(SpotLightComponent *out) noexcept {
  out->color = engine::math::Vec3(0.5F, 0.25F, 0.75F);
  out->direction = engine::math::Vec3(0.25F, -0.5F, 0.75F);
  out->intensity = 4.5F;
  out->radius = 15.25F;
  out->innerConeAngle = 0.25F;
  out->outerConeAngle = 0.75F;
  out->castShadow = true;
}

bool components_equal(const SpotLightComponent &a,
                      const SpotLightComponent &b) noexcept {
  return vec3_equal(a.color, b.color) && vec3_equal(a.direction, b.direction) &&
         (a.intensity == b.intensity) && (a.radius == b.radius) &&
         (a.innerConeAngle == b.innerConeAngle) &&
         (a.outerConeAngle == b.outerConeAngle) &&
         (a.castShadow == b.castShadow);
}

void make_test_value(ReflectionProbeComponent *out) noexcept {
  out->boxExtents = engine::math::Vec3(1.5F, 2.5F, 3.5F);
  out->radius = 20.5F;
  out->intensity = 1.25F;
  out->prefilteredResolution = 64U;
  out->irradianceResolution = 16U;
  out->mipLevels = 4U;
  out->boxProjection = true;
}

bool components_equal(const ReflectionProbeComponent &a,
                      const ReflectionProbeComponent &b) noexcept {
  return vec3_equal(a.boxExtents, b.boxExtents) && (a.radius == b.radius) &&
         (a.intensity == b.intensity) &&
         (a.prefilteredResolution == b.prefilteredResolution) &&
         (a.irradianceResolution == b.irradianceResolution) &&
         (a.mipLevels == b.mipLevels) && (a.boxProjection == b.boxProjection);
}

void make_test_value(SceneCaptureComponent *out) noexcept {
  out->width = 320U;
  out->height = 240U;
  out->fovRadians = 1.25F;
  out->nearPlane = 0.25F;
  out->farPlane = 64.5F;
  out->enabled = false;
}

bool components_equal(const SceneCaptureComponent &a,
                      const SceneCaptureComponent &b) noexcept {
  return (a.width == b.width) && (a.height == b.height) &&
         (a.fovRadians == b.fovRadians) && (a.nearPlane == b.nearPlane) &&
         (a.farPlane == b.farPlane) && (a.enabled == b.enabled);
}

void make_test_value(FoliagePatchComponent *out) noexcept {
  out->meshRefs[0] = engine::core::asset_ref_primary(
      engine::core::AssetGuid{0x0a0a0a0a0a0a0a0aULL, 0x0b0b0b0b0b0b0b0bULL});
  out->meshRefs[1] = engine::core::asset_ref_primary(
      engine::core::AssetGuid{0x0c0c0c0c0c0c0c0cULL, 0x0d0d0d0d0d0d0d0dULL});
  out->instanceCount = 2U;
  out->density = 1.75F;
  out->albedo = engine::math::Vec3(0.125F, 0.75F, 0.375F);
  out->roughness = 0.25F;
  out->metallic = 0.5F;
  out->opacity = 0.75F;
  out->windStrength = 0.375F;
  out->windFrequency = 2.5F;
  out->instances[0].offset = engine::math::Vec3(-0.5F, 0.25F, 0.75F);
  out->instances[0].scale = 0.625F;
  out->instances[0].phase = 0.25F;
  out->instances[0].lodIndex = 1U;
  out->instances[1].offset = engine::math::Vec3(0.75F, -0.25F, -0.5F);
  out->instances[1].scale = 0.875F;
  out->instances[1].phase = 1.25F;
  out->instances[1].lodIndex = 2U;
}

bool components_equal(const FoliagePatchComponent &a,
                      const FoliagePatchComponent &b) noexcept {
  if ((a.instanceCount != b.instanceCount) || (a.density != b.density) ||
      !vec3_equal(a.albedo, b.albedo) || (a.roughness != b.roughness) ||
      (a.metallic != b.metallic) || (a.opacity != b.opacity) ||
      (a.windStrength != b.windStrength) ||
      (a.windFrequency != b.windFrequency)) {
    return false;
  }
  for (std::size_t i = 0U; i < FoliagePatchComponent::kMaxLods; ++i) {
    if (!(a.meshRefs[i] == b.meshRefs[i])) {
      return false;
    }
  }
  for (std::uint32_t i = 0U; i < a.instanceCount; ++i) {
    if (!vec3_equal(a.instances[i].offset, b.instances[i].offset) ||
        (a.instances[i].scale != b.instances[i].scale) ||
        (a.instances[i].phase != b.instances[i].phase) ||
        (a.instances[i].lodIndex != b.instances[i].lodIndex)) {
      return false;
    }
  }
  return true;
}

// Every authored field takes a non-default value: the round trip has to
// carry playing/playbackSpeed, not just the controller path (issue #253).
// The runtime members (slots, state, blend timers, params) are deliberately
// left at their defaults -- they are not persisted, and the comparator below
// asserts they come back that way.
void make_test_value(AnimationComponent *out) noexcept {
  std::snprintf(out->controllerPath, sizeof(out->controllerPath), "%s",
                "assets/anim/registry_controller.json");
  out->playing = false;
  out->playbackSpeed = 2.25F;
}

bool components_equal(const AnimationComponent &a,
                      const AnimationComponent &b) noexcept {
  return (std::strcmp(a.controllerPath, b.controllerPath) == 0) &&
         (a.playing == b.playing) && (a.playbackSpeed == b.playbackSpeed);
}

void make_test_value(CameraComponent *out) noexcept {
  out->projection = static_cast<std::uint32_t>(CameraProjection::Orthographic);
  out->fovRadians = 0.95F;
  out->orthographicSize = 4.25F;
  out->nearPlane = 0.15F;
  out->farPlane = 175.0F;
  out->priority = 3.5F;
  out->blendSpeed = 7.5F;
  out->active = false;
  out->postProfileRef = engine::core::AssetRef{
      engine::core::AssetGuid{0x5e2f6a7b8c9d0e1fULL, 0x2a3b4c5d6e7f8091ULL},
      0U};
}

bool components_equal(const CameraComponent &a,
                      const CameraComponent &b) noexcept {
  return (a.projection == b.projection) && (a.fovRadians == b.fovRadians) &&
         (a.orthographicSize == b.orthographicSize) &&
         (a.nearPlane == b.nearPlane) && (a.farPlane == b.farPlane) &&
         (a.priority == b.priority) && (a.blendSpeed == b.blendSpeed) &&
         (a.active == b.active) && (a.postProfileRef == b.postProfileRef);
}

void make_test_value(SkyLightComponent *out) noexcept {
  out->environmentRef = kRegistryEnvironmentRef;
}

bool components_equal(const SkyLightComponent &a,
                      const SkyLightComponent &b) noexcept {
  return a.environmentRef == b.environmentRef;
}

void make_test_value(
    engine::runtime::CharacterControllerComponent *out) noexcept {
  out->slopeLimit = 37.5F;
  out->stepOffset = 0.45F;
  out->skinWidth = 0.035F;
}

/// The authored settings only: grounded and collisionFlags are what the
/// last move found, never serialized.
bool components_equal(
    const engine::runtime::CharacterControllerComponent &a,
    const engine::runtime::CharacterControllerComponent &b) noexcept {
  return (a.slopeLimit == b.slopeLimit) && (a.stepOffset == b.stepOffset) &&
         (a.skinWidth == b.skinWidth);
}

void make_test_value(engine::runtime::NavMeshSurfaceComponent *out) noexcept {
  out->halfExtents = engine::math::Vec3(12.5F, 4.0F, 30.0F);
  out->cellSize = 0.5F;
  out->agentRadius = 0.3F;
  out->agentHeight = 1.6F;
  out->maxClimb = 0.25F;
  out->maxSlopeDegrees = 38.0F;
  std::snprintf(out->navMeshPath, sizeof(out->navMeshPath),
                "assets/levels/arena.navmesh");
}

bool components_equal(
    const engine::runtime::NavMeshSurfaceComponent &a,
    const engine::runtime::NavMeshSurfaceComponent &b) noexcept {
  return (a.halfExtents.x == b.halfExtents.x) &&
         (a.halfExtents.y == b.halfExtents.y) &&
         (a.halfExtents.z == b.halfExtents.z) && (a.cellSize == b.cellSize) &&
         (a.agentRadius == b.agentRadius) && (a.agentHeight == b.agentHeight) &&
         (a.maxClimb == b.maxClimb) &&
         (a.maxSlopeDegrees == b.maxSlopeDegrees) &&
         (std::strcmp(a.navMeshPath, b.navMeshPath) == 0);
}

void make_test_value(engine::runtime::NavAgentComponent *out) noexcept {
  out->speed = 4.25F;
  out->acceleration = 12.5F;
  out->angularSpeed = 540.0F;
  out->stoppingDistance = 0.35F;
  out->baseOffset = 0.9F;
}

bool components_equal(const engine::runtime::NavAgentComponent &a,
                      const engine::runtime::NavAgentComponent &b) noexcept {
  return (a.speed == b.speed) && (a.acceleration == b.acceleration) &&
         (a.angularSpeed == b.angularSpeed) &&
         (a.stoppingDistance == b.stoppingDistance) &&
         (a.baseOffset == b.baseOffset);
}

void make_test_value(engine::runtime::AudioSourceComponent *out) noexcept {
  out->soundRef = engine::core::AssetRef{
      engine::core::AssetGuid{0x5ead5ead5ead5eadULL, 0x0123456789abcdefULL},
      0x77ULL};
  out->bus = 1U;
  out->volume = 0.75F;
  out->pitch = 1.25F;
  out->minDistance = 3.5F;
  out->rolloff = 2.0F;
  out->enabled = false;
  out->playOnStart = false;
  out->loop = true;
  out->spatial = false;
}

bool components_equal(const engine::runtime::AudioSourceComponent &a,
                      const engine::runtime::AudioSourceComponent &b) noexcept {
  return (a.soundRef == b.soundRef) && (a.bus == b.bus) &&
         (a.volume == b.volume) && (a.pitch == b.pitch) &&
         (a.minDistance == b.minDistance) && (a.rolloff == b.rolloff) &&
         (a.enabled == b.enabled) && (a.playOnStart == b.playOnStart) &&
         (a.loop == b.loop) && (a.spatial == b.spatial);
}

void make_test_value(engine::runtime::ParticleEmitterComponent *out) noexcept {
  out->systemRef = engine::core::AssetRef{
      engine::core::AssetGuid{0x9a47c1e59a47c1e5ULL, 0x0fedcba987654321ULL},
      0x31ULL};
  out->seed = 77U;
  out->enabled = false;
  out->playOnStart = false;
  out->worldSpace = false;
}

bool components_equal(
    const engine::runtime::ParticleEmitterComponent &a,
    const engine::runtime::ParticleEmitterComponent &b) noexcept {
  return (a.systemRef == b.systemRef) && (a.seed == b.seed) &&
         (a.enabled == b.enabled) && (a.playOnStart == b.playOnStart) &&
         (a.worldSpace == b.worldSpace);
}

/// Slots 1 and 3 name materials and slot 2 names none, so the positional
/// array's empty entry is in the round trip; ids stay runtime state.
void make_test_value(engine::runtime::MaterialSlotsComponent *out) noexcept {
  out->materialRefs[0] = engine::core::AssetRef{
      engine::core::AssetGuid{0x51a75100a1b2c3d4ULL, 0x0123456789abcdefULL},
      0ULL};
  out->materialRefs[2] = engine::core::AssetRef{
      engine::core::AssetGuid{0x51a75100a1b2c3d4ULL, 0x0123456789abcdefULL},
      0x7ULL};
}

bool components_equal(
    const engine::runtime::MaterialSlotsComponent &a,
    const engine::runtime::MaterialSlotsComponent &b) noexcept {
  for (std::size_t i = 0U; i < engine::runtime::MaterialSlotsComponent::kSlots;
       ++i) {
    if (!(a.materialRefs[i] == b.materialRefs[i])) {
      return false;
    }
  }
  return true;
}

void make_test_value(engine::runtime::PostVolumeComponent *out) noexcept {
  out->profileRef = engine::core::AssetRef{
      engine::core::AssetGuid{0x9057b01a2b3c4d5eULL, 0x6f708192a3b4c5d6ULL},
      0ULL};
  out->halfExtents = engine::math::Vec3(4.0F, 2.5F, 8.0F);
  out->priority = 3.0F;
  out->blendDistance = 1.5F;
  out->weight = 0.75F;
  out->global = true;
}

bool components_equal(const engine::runtime::PostVolumeComponent &a,
                      const engine::runtime::PostVolumeComponent &b) noexcept {
  return (a.profileRef == b.profileRef) &&
         (a.halfExtents.x == b.halfExtents.x) &&
         (a.halfExtents.y == b.halfExtents.y) &&
         (a.halfExtents.z == b.halfExtents.z) && (a.priority == b.priority) &&
         (a.blendDistance == b.blendDistance) && (a.weight == b.weight) &&
         (a.global == b.global);
}

void make_test_value(engine::runtime::DecalComponent *out) noexcept {
  out->materialRef = engine::core::AssetRef{
      engine::core::AssetGuid{0xdeca1a2b3c4d5e6fULL, 0x708192a3b4c5d6e7ULL},
      0ULL};
  out->size = engine::math::Vec3(2.0F, 0.5F, 3.0F);
  out->layers = 0x5U;
  out->sortOrder = -2;
}

bool components_equal(const engine::runtime::DecalComponent &a,
                      const engine::runtime::DecalComponent &b) noexcept {
  return (a.materialRef == b.materialRef) && (a.size.x == b.size.x) &&
         (a.size.y == b.size.y) && (a.size.z == b.size.z) &&
         (a.layers == b.layers) && (a.sortOrder == b.sortOrder);
}

void make_test_value(engine::runtime::MeshScatterComponent *out) noexcept {
  out->meshRef = engine::core::AssetRef{
      engine::core::AssetGuid{0x5ca7a1b2c3d4e5f6ULL, 0x0718293a4b5c6d7eULL},
      0ULL};
  out->materialRef = engine::core::AssetRef{
      engine::core::AssetGuid{0x5ca7b1b2c3d4e5f6ULL, 0x0718293a4b5c6d7fULL},
      0ULL};
  out->count = 5000U;
  out->size = engine::math::Vec3(40.0F, 0.0F, 30.0F);
  out->seed = 77U;
  out->minScale = 0.5F;
  out->maxScale = 2.0F;
  out->randomYaw = false;
  out->layers = 0x6U;
  out->castShadows = false;
  out->receiveShadows = false;
}

bool components_equal(const engine::runtime::MeshScatterComponent &a,
                      const engine::runtime::MeshScatterComponent &b) noexcept {
  return (a.meshRef == b.meshRef) && (a.materialRef == b.materialRef) &&
         (a.count == b.count) && (a.size.x == b.size.x) &&
         (a.size.y == b.size.y) && (a.size.z == b.size.z) &&
         (a.seed == b.seed) && (a.minScale == b.minScale) &&
         (a.maxScale == b.maxScale) && (a.randomYaw == b.randomYaw) &&
         (a.layers == b.layers) && (a.castShadows == b.castShadows) &&
         (a.receiveShadows == b.receiveShadows);
}

void make_test_value(engine::runtime::FogComponent *out) noexcept {
  out->distanceMode = 1U;
  out->distanceStart = 12.5F;
  out->distanceEnd = 80.0F;
  out->distanceDensity = 0.03125F;
  out->color = engine::math::Vec3(0.25F, 0.5F, 0.75F);
  out->heightFog = true;
  out->heightBase = -2.5F;
  out->heightDensity = 0.0625F;
  out->heightFalloff = 0.125F;
}

bool components_equal(const engine::runtime::FogComponent &a,
                      const engine::runtime::FogComponent &b) noexcept {
  return (a.distanceMode == b.distanceMode) &&
         (a.distanceStart == b.distanceStart) &&
         (a.distanceEnd == b.distanceEnd) &&
         (a.distanceDensity == b.distanceDensity) && (a.color.x == b.color.x) &&
         (a.color.y == b.color.y) && (a.color.z == b.color.z) &&
         (a.heightFog == b.heightFog) && (a.heightBase == b.heightBase) &&
         (a.heightDensity == b.heightDensity) &&
         (a.heightFalloff == b.heightFalloff);
}

void make_test_value(engine::runtime::TagSetComponent *out) noexcept {
  static_cast<void>(engine::runtime::tag_set_add(out, "coin"));
  static_cast<void>(engine::runtime::tag_set_add(out, "Pickup.Gold"));
}

bool components_equal(const engine::runtime::TagSetComponent &a,
                      const engine::runtime::TagSetComponent &b) noexcept {
  if (a.count != b.count) {
    return false;
  }
  for (std::uint32_t i = 0U; i < a.count; ++i) {
    if (std::strcmp(a.tags[i], b.tags[i]) != 0) {
      return false;
    }
  }
  return true;
}

/// Every value type, including a float with an integral value that must
/// come back a float, a negative integer and a string with a quote.
void make_test_value(engine::runtime::ScriptPropertiesComponent *out) noexcept {
  using engine::runtime::ScriptPropertyType;
  using engine::runtime::ScriptPropertyValue;
  ScriptPropertyValue speed{};
  speed.type = ScriptPropertyType::Float;
  speed.floatValue = 3.0F;
  ScriptPropertyValue lives{};
  lives.type = ScriptPropertyType::Integer;
  lives.integerValue = -7;
  ScriptPropertyValue enabled{};
  enabled.type = ScriptPropertyType::Bool;
  enabled.boolValue = true;
  ScriptPropertyValue target{};
  target.type = ScriptPropertyType::String;
  std::snprintf(target.text, sizeof(target.text), "%s", "the \"Goal\"");
  ScriptPropertyValue fine{};
  fine.type = ScriptPropertyType::Float;
  fine.floatValue = 0.15F;
  static_cast<void>(
      engine::runtime::script_properties_set(out, 0U, "speed", speed));
  static_cast<void>(
      engine::runtime::script_properties_set(out, 0U, "lives", lives));
  static_cast<void>(
      engine::runtime::script_properties_set(out, 0U, "enabled", enabled));
  static_cast<void>(
      engine::runtime::script_properties_set(out, 0U, "target", target));
  static_cast<void>(engine::runtime::script_properties_set(out, 0U, "fine", fine));
}

bool components_equal(
    const engine::runtime::ScriptPropertiesComponent &a,
    const engine::runtime::ScriptPropertiesComponent &b) noexcept {
  if (a.count != b.count) {
    return false;
  }
  for (std::uint32_t i = 0U; i < a.count; ++i) {
    if ((std::strcmp(a.overrides[i].name, b.overrides[i].name) != 0) ||
        !engine::math::script_property_values_equal(a.overrides[i].value,
                                                    b.overrides[i].value)) {
      return false;
    }
  }
  return true;
}

/// Round-trips one registry row's component through both production
/// serializers and compares the reloaded value field-by-field. Returns 0 on
/// success or a stage code identifying the first failing step.
template <typename Component>
int verify_registry_round_trip(
    bool (World::*getComponent)(Entity, Component *) const noexcept,
    bool (World::*addComponent)(Entity, const Component &) noexcept) {
  remove_prefab_file();

  std::unique_ptr<World> source(new (std::nothrow) World());
  if (source == nullptr) {
    return 1;
  }
  const Entity parent =
      source->create_scene_object_with_persistent_id(kParentPersistentId);
  const Entity subject =
      source->create_scene_object_with_persistent_id(kSubjectPersistentId);
  if ((parent == kInvalidEntity) || (subject == kInvalidEntity)) {
    return 2;
  }

  Component value{};
  make_test_value(&value);
  if (!((*source).*addComponent)(subject, value)) {
    return 3;
  }

  std::unique_ptr<char[]> buffer(new (std::nothrow) char[kSceneBufferSize]);
  if (buffer == nullptr) {
    return 4;
  }
  std::size_t sceneSize = 0U;
  if (!save_scene(*source, buffer.get(), kSceneBufferSize, &sceneSize)) {
    return 5;
  }

  std::unique_ptr<World> sceneLoaded(new (std::nothrow) World());
  if ((sceneLoaded == nullptr) ||
      !load_scene(*sceneLoaded, buffer.get(), sceneSize)) {
    return 6;
  }
  const Entity sceneSubject =
      sceneLoaded->find_entity_by_persistent_id(kSubjectPersistentId);
  Component sceneValue{};
  if ((sceneSubject == kInvalidEntity) ||
      !((*sceneLoaded).*getComponent)(sceneSubject, &sceneValue)) {
    return 7;
  }
  if (!components_equal(value, sceneValue)) {
    return 8;
  }

  if (!save_prefab(*source, subject, kPrefabPath)) {
    return 9;
  }
  std::unique_ptr<World> target(new (std::nothrow) World());
  if (target == nullptr) {
    remove_prefab_file();
    return 10;
  }
  if (target->create_scene_object_with_persistent_id(kParentPersistentId) ==
      kInvalidEntity) {
    remove_prefab_file();
    return 11;
  }
  const Entity instance = instantiate_prefab(*target, kPrefabPath);
  remove_prefab_file();
  if (instance == kInvalidEntity) {
    return 12;
  }
  Component prefabValue{};
  if (!((*target).*getComponent)(instance, &prefabValue)) {
    return 13;
  }
  // The target owns the source parent's persistent id on purpose: the
  // prefab direction must still instantiate a root (see
  // prefab_instance_value).
  if (!components_equal(prefab_instance_value(value), prefabValue)) {
    return 14;
  }

  return 0;
}

/// EXPECTATION: parentId is an optional Transform field, so a prefab that
/// authors no parent still loads and reads as unparented. Absent is not
/// malformed: only a present-but-unusable parentId refuses the document.
int verify_prefab_transform_without_parent_id() {
  constexpr const char *kUnparentedPrefab =
      "{\"version\":6,\"components\":{\"Transform\":{"
      "\"position\":[1.5,2.5,3.5],\"rotation\":[0,0,0,1],"
      "\"scale\":[1,1,1]}}}";
  remove_prefab_file();
  if (!write_prefab_text(kUnparentedPrefab)) {
    return 61;
  }

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    remove_prefab_file();
    return 62;
  }
  const Entity entity = instantiate_prefab(*world, kPrefabPath);
  remove_prefab_file();
  if (entity == kInvalidEntity) {
    return 63;
  }
  Transform transform{};
  if (!world->get_transform(entity, &transform)) {
    return 64;
  }
  if ((transform.position.x != 1.5F) ||
      (transform.parentId != kInvalidPersistentId)) {
    return 65;
  }
  return 0;
}

/// EXPECTATION: the prefab reader reads a hand-authored mesh reference
/// exactly like the scene reader does, including the sub-asset form, and
/// leaves the runtime-resolved ids alone (codec parity).
int verify_prefab_mesh_reference_parity() {
  constexpr const char *kPrefab =
      "{\"version\":6,\"components\":{\"MeshComponent\":{"
      "\"mesh\":\"01234567-89ab-cdef-fedc-ba9876543210\","
      "\"material\":\"11223344-5566-7788-99aa-bbccddeeff00"
      "#000000000000004d\"}}}";
  remove_prefab_file();
  if (!write_prefab_text(kPrefab)) {
    return 71;
  }

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    remove_prefab_file();
    return 72;
  }
  const Entity entity = instantiate_prefab(*world, kPrefabPath);
  remove_prefab_file();
  if (entity == kInvalidEntity) {
    return 73;
  }
  MeshComponent mesh{};
  if (!world->get_mesh_component(entity, &mesh)) {
    return 74;
  }
  if (!(mesh.meshRef == kRegistryMeshRef) ||
      !(mesh.materialRef == kRegistryMaterialRef) ||
      (mesh.meshAssetId != 0ULL) || (mesh.materialAssetId != 0ULL)) {
    return 75;
  }
  return 0;
}

} // namespace

// Count tripwire: bumping this is an intentional act that accompanies a new
// registry row, a World::PersistentComponentTypes entry, and the test-value/
// comparator overloads above.
static_assert(engine::runtime::kPersistentComponentTypeCount == 28U,
              "new persistent component type: extend the registry table, the "
              "World type list, and this suite's overloads together");

/// Runs the per-row registry round trips and the prefab compatibility cases.
int main() {
  int rowBase = 100;
  int stage = 0;
#define ENGINE_PCR_RUN_ROW(Type, Key, GetFn, AddFn, RemoveFn)                  \
  stage = verify_registry_round_trip<Type>(&World::GetFn, &World::AddFn);      \
  if (stage != 0) {                                                            \
    std::printf("component_registry: %s round trip failed at stage %d\n",      \
                #Type, stage);                                                 \
    remove_prefab_file();                                                      \
    return rowBase + stage;                                                    \
  }                                                                            \
  rowBase += 20;
  ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_PCR_RUN_ROW)
#undef ENGINE_PCR_RUN_ROW

  int result = verify_prefab_transform_without_parent_id();
  if (result != 0) {
    return result;
  }

  result = verify_prefab_mesh_reference_parity();
  if (result != 0) {
    return result;
  }

  return 0;
}
