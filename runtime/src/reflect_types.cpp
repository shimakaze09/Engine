// Implements reflect types behavior for the Engine runtime world.

#include "engine/runtime/reflect_types.h"
#include "engine/core/reflect.h"
#include "engine/runtime/world_component_types.h"

namespace engine::runtime {

void ensure_runtime_reflection_registered() noexcept {
  // Intentionally empty: calling this symbol forces this translation unit
  // to link so static registration blocks execute.
}

} // namespace engine::runtime

REFLECT_TYPE(engine::runtime::Transform)
REFLECT_FIELD(position, Vec3)
REFLECT_FIELD(rotation, Quat)
REFLECT_FIELD(scale, Vec3)
REFLECT_FIELD(parentId, Uint32)
REFLECT_END()

REFLECT_TYPE(engine::runtime::RigidBody)
// Optional: written only for a Kinematic or Static body, so every scene
// and prefab saved before body types existed reads unchanged as Dynamic.
REFLECT_FIELD_OPTIONAL(bodyType, Uint32)
REFLECT_FIELD(velocity, Vec3)
REFLECT_FIELD(acceleration, Vec3)
REFLECT_FIELD(angularVelocity, Vec3)
REFLECT_FIELD(inverseMass, Float)
REFLECT_FIELD(inverseInertia, Vec3)
REFLECT_FIELD(inertiaAuthored, Bool)
REFLECT_FIELD(sleeping, Bool)
REFLECT_FIELD(gravityScale, Float)
REFLECT_END()

REFLECT_TYPE(engine::runtime::Collider)
REFLECT_FIELD(localPosition, Vec3)
REFLECT_FIELD(localRotation, Quat)
REFLECT_FIELD(halfExtents, Vec3)
REFLECT_FIELD(restitution, Float)
REFLECT_FIELD(staticFriction, Float)
REFLECT_FIELD(dynamicFriction, Float)
REFLECT_FIELD(density, Float)
REFLECT_FIELD(collisionLayer, Uint32)
REFLECT_FIELD(collisionMask, Uint32)
// Optional: written only for a trigger, so every collider saved before
// triggers existed reads unchanged as solid.
REFLECT_FIELD_OPTIONAL(isTrigger, Bool)
REFLECT_END()

REFLECT_TYPE(engine::runtime::NameComponent)
static_cast<void>(desc);
// Intentionally registers a zero-field descriptor. NameComponent::name is a
// fixed char array and is serialized/displayed manually rather than through
// REFLECT_FIELD metadata.
REFLECT_END()

REFLECT_TYPE(engine::runtime::TagSetComponent)
static_cast<void>(desc);
// Intentionally registers a zero-field descriptor: the tags are a fixed
// array of fixed char arrays, serialized and edited by hand.
REFLECT_END()

REFLECT_TYPE(engine::runtime::ScriptPropertiesComponent)
static_cast<void>(desc);
// Intentionally registers a zero-field descriptor: the overrides are a
// fixed array of named typed values, serialized and edited by hand.
REFLECT_END()

REFLECT_TYPE(engine::runtime::ScriptComponent)
static_cast<void>(desc);
// Intentionally registers a zero-field descriptor. The behaviour list is an
// array of fixed char paths and flags, serialized manually.
REFLECT_END()

REFLECT_TYPE(engine::runtime::AnimationComponent)
static_cast<void>(desc);
// Intentionally registers a zero-field descriptor. The controller path is
// a fixed char array, which reflection has no field kind for, so the whole
// authored set -- path, playing, playbackSpeed -- is serialized manually by
// write_animation_component/read_animation_component; the remaining members
// are runtime state and are never persisted.
REFLECT_END()

REFLECT_TYPE(engine::runtime::NavMeshSurfaceComponent)
static_cast<void>(desc);
// Intentionally registers a zero-field descriptor. The .navmesh path is a
// fixed char array, which reflection has no field kind for, so the whole
// component is serialized manually by write_nav_mesh_surface_component /
// read_nav_mesh_surface_component.
REFLECT_END()

// Only the authored settings: currentLength is where the last update left
// the arm, found again by the next one.
REFLECT_TYPE(engine::runtime::SpringArmComponent)
REFLECT_FIELD(armLength, Float)
REFLECT_FIELD(offset, Vec3)
REFLECT_FIELD(lagSpeed, Float)
REFLECT_FIELD(collisionRadius, Float)
REFLECT_FIELD(collisionEnabled, Bool)
REFLECT_END()

// Only the authored settings: grounded and collisionFlags are what the
// last move found, rebuilt by the next one.
REFLECT_TYPE(engine::runtime::CharacterControllerComponent)
REFLECT_FIELD(slopeLimit, Float)
REFLECT_FIELD(stepOffset, Float)
REFLECT_FIELD(skinWidth, Float)
REFLECT_END()

// Only the authored settings: the destination, the path and the speed
// reached are the frame pipeline's runtime state (runtime/nav_agent.h).
REFLECT_TYPE(engine::runtime::NavAgentComponent)
REFLECT_FIELD(speed, Float)
REFLECT_FIELD(acceleration, Float)
REFLECT_FIELD(angularSpeed, Float)
REFLECT_FIELD(stoppingDistance, Float)
REFLECT_FIELD(baseOffset, Float)
REFLECT_END()

// The settings an author tunes; the sound itself is an AssetRef, which
// TypeField::Kind cannot hold, so its codec writes it beside these
// (serialization_audio.cpp) and the editor uses its asset picker.
REFLECT_TYPE(engine::runtime::AudioSourceComponent)
REFLECT_FIELD(bus, Uint32)
REFLECT_FIELD(volume, Float)
REFLECT_FIELD(pitch, Float)
REFLECT_FIELD(minDistance, Float)
REFLECT_FIELD(rolloff, Float)
REFLECT_FIELD(enabled, Bool)
REFLECT_FIELD(playOnStart, Bool)
REFLECT_FIELD(loop, Bool)
REFLECT_FIELD(spatial, Bool)
REFLECT_END()

// The settings an author tunes; the asset is an AssetRef, which
// TypeField::Kind cannot hold, so its codec writes it beside these
// (serialization_effects.cpp) and the editor uses its asset picker.
REFLECT_TYPE(engine::runtime::ParticleEmitterComponent)
REFLECT_FIELD(seed, Uint32)
REFLECT_FIELD(enabled, Bool)
REFLECT_FIELD(playOnStart, Bool)
REFLECT_FIELD(worldSpace, Bool)
REFLECT_END()

REFLECT_TYPE(engine::runtime::PointLightComponent)
REFLECT_FIELD(color, Vec3)
REFLECT_FIELD(intensity, Float)
REFLECT_FIELD(radius, Float)
REFLECT_FIELD(castShadow, Bool)
// cullingMask is not reflected: the light codec writes it only when it
// differs from its default (write_culling_mask_component).
REFLECT_END()

REFLECT_TYPE(engine::runtime::SpotLightComponent)
REFLECT_FIELD(color, Vec3)
REFLECT_FIELD(direction, Vec3)
REFLECT_FIELD(intensity, Float)
REFLECT_FIELD(radius, Float)
REFLECT_FIELD(innerConeAngle, Float)
REFLECT_FIELD(outerConeAngle, Float)
REFLECT_FIELD(castShadow, Bool)
// cullingMask: as the point light's.
REFLECT_END()

REFLECT_TYPE(engine::runtime::ReflectionProbeComponent)
REFLECT_FIELD(boxExtents, Vec3)
REFLECT_FIELD(radius, Float)
REFLECT_FIELD(intensity, Float)
REFLECT_FIELD(prefilteredResolution, Uint32)
REFLECT_FIELD(irradianceResolution, Uint32)
REFLECT_FIELD(mipLevels, Uint32)
REFLECT_FIELD(boxProjection, Bool)
// cullingMask is not reflected: the probe codec writes it only when it
// differs from its default (write_culling_mask_component).
REFLECT_END()

REFLECT_TYPE(engine::runtime::SceneCaptureComponent)
REFLECT_FIELD(width, Uint32)
REFLECT_FIELD(height, Uint32)
REFLECT_FIELD(fovRadians, Float)
REFLECT_FIELD(nearPlane, Float)
REFLECT_FIELD(farPlane, Float)
REFLECT_FIELD(enabled, Bool)
// cullingMask is not reflected, as the probe's is not.
REFLECT_END()

// The profile is not reflected: the volume codec writes it as an AssetRef.
REFLECT_TYPE(engine::runtime::PostVolumeComponent)
REFLECT_FIELD(halfExtents, Vec3)
REFLECT_FIELD(priority, Float)
REFLECT_FIELD(blendDistance, Float)
REFLECT_FIELD(weight, Float)
REFLECT_FIELD(global, Bool)
REFLECT_END()

// The material is not reflected: the decal codec writes it as an AssetRef,
// and the layers as a mask only when it leaves one out.
REFLECT_TYPE(engine::runtime::DecalComponent)
REFLECT_FIELD(size, Vec3)
REFLECT_FIELD(sortOrder, Int32)
REFLECT_END()

// The mesh and material are not reflected: the scatter codec writes them
// as AssetRefs, and the layers only when they are not the default.
REFLECT_TYPE(engine::runtime::MeshScatterComponent)
REFLECT_FIELD(count, Uint32)
REFLECT_FIELD(size, Vec3)
REFLECT_FIELD(seed, Uint32)
REFLECT_FIELD(minScale, Float)
REFLECT_FIELD(maxScale, Float)
REFLECT_FIELD(randomYaw, Bool)
REFLECT_FIELD(castShadows, Bool)
REFLECT_FIELD(receiveShadows, Bool)
REFLECT_END()

REFLECT_TYPE(engine::runtime::FogComponent)
REFLECT_FIELD(distanceMode, Uint32)
REFLECT_FIELD(distanceStart, Float)
REFLECT_FIELD(distanceEnd, Float)
REFLECT_FIELD(distanceDensity, Float)
REFLECT_FIELD(color, Vec3)
REFLECT_FIELD(heightFog, Bool)
REFLECT_FIELD(heightBase, Float)
REFLECT_FIELD(heightDensity, Float)
REFLECT_FIELD(heightFalloff, Float)
REFLECT_END()

REFLECT_TYPE(engine::runtime::CameraComponent)
REFLECT_FIELD(projection, Uint32)
REFLECT_FIELD(fovRadians, Float)
REFLECT_FIELD(orthographicSize, Float)
REFLECT_FIELD(nearPlane, Float)
REFLECT_FIELD(farPlane, Float)
REFLECT_FIELD(priority, Float)
REFLECT_FIELD(blendSpeed, Float)
REFLECT_FIELD(active, Bool)
// cullingMask and overlayMask are not reflected: the camera codec writes
// each only when it differs from its default, which the reflected writer,
// writing every field, cannot, and the Inspector draws them as layer masks.
REFLECT_END()

REFLECT_TYPE(engine::runtime::FoliagePatchComponent)
static_cast<void>(desc);
// Fixed instance and LOD arrays are edited/serialized manually.
REFLECT_END()

REFLECT_TYPE(engine::runtime::MaterialSlotsComponent)
static_cast<void>(desc);
// The slots are an array of asset references, serialized and edited by
// hand.
REFLECT_END()

REFLECT_TYPE(engine::runtime::SkyLightComponent)
static_cast<void>(desc);
// Intentionally registers a zero-field descriptor: the environment is an
// AssetRef with a 64-bit runtime id beside it, which TypeField::Kind cannot
// hold, so the codec is hand-written and the editor uses its asset picker.
REFLECT_END()

REFLECT_TYPE(engine::runtime::MeshComponent)
static_cast<void>(desc);
// Intentionally registers a zero-field descriptor: the asset-id
// fields are 64-bit and TypeField::Kind has no Uint64 case, and albedo/
// roughness/metallic/opacity/sceneCaptureSourceId/layers/castShadows/
// receiveShadows are edited through the editor's typed pickers and rows
// rather than the generic field loop.
REFLECT_END()

REFLECT_TYPE(engine::runtime::LightComponent)
REFLECT_FIELD(color, Vec3)
REFLECT_FIELD(direction, Vec3)
REFLECT_FIELD(intensity, Float)
// `type` (LightType) is not reflected: Kind has no enum case, so the editor
// draws it with a small dedicated combo box ahead of the generic fields.
// cullingMask is written by the light codec only when it leaves out a
// layer, and edited with a layer mask field.
REFLECT_END()
