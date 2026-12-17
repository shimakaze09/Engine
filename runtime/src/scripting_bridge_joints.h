// Declares the joint and sleep half of the scripting bridge: the
// PhysicsServices operations scripting's joint bindings call, which add,
// limit and remove joints between live entities and wake or query bodies.

#pragma once

#include "engine/scripting/runtime_services.h"

namespace engine::runtime {

/// Binds every joint and sleep operation of `services` by member name. An
/// operation on an entity that is not alive in its World fails: a joint
/// operation returns 0, the bridge's one failure id, and a query false.
void bind_scripting_joint_services(scripting::RuntimeServices &services) noexcept;

} // namespace engine::runtime
