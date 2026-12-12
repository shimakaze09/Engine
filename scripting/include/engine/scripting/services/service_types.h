// What every scripting service table shares: the World as an opaque
// handle, and the entity and component types its operations take. A
// domain's table header includes this and nothing of another domain's.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/core/entity.h"
#include "engine/math/component_types.h"
#include "engine/math/world_component_types.h"

namespace engine::runtime {

// The World is an opaque handle on this side of the boundary: every
// operation on it goes through a domain's service table.
class World;

using engine::core::Entity;
using engine::core::kInvalidEntity;
using engine::core::kInvalidPersistentId;
using engine::core::PersistentId;
using engine::math::AudioSourceCommand;
using engine::math::CameraComponent;
using engine::math::CameraProjection;
using engine::math::CharacterControllerComponent;
using engine::math::Collider;
using engine::math::ColliderShape;
using engine::math::HullSource;
using engine::math::LightComponent;
using engine::math::LightType;
using engine::math::MeshComponent;
using engine::math::NameComponent;
using engine::math::ParticleEmitterCommand;
using engine::math::PointLightComponent;
using engine::math::RigidBody;
using engine::math::ScriptComponent;
using engine::math::SpotLightComponent;
using engine::math::SpringArmComponent;
using engine::math::TagSetComponent;
using engine::math::Transform;

} // namespace engine::runtime
