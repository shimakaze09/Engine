// Declares the contract between scripting and the runtime: every service
// table scripting needs, gathered into the one RuntimeServices the runtime
// fills in, and the calls that bind it and the World. Owned by scripting
// so the module describes its own needs without a runtime header. Each
// domain's table has a header of its own under services/, and a binding
// file includes only the domains it calls (tools/check_module_deps.py
// holds the list); only the binder and the runtime see this aggregate.

#pragma once

#include "engine/scripting/services/asset_services.h"
#include "engine/scripting/services/audio_services.h"
#include "engine/scripting/services/camera_services.h"
#include "engine/scripting/services/effects_services.h"
#include "engine/scripting/services/navigation_services.h"
#include "engine/scripting/services/physics_services.h"
#include "engine/scripting/services/pool_services.h"
#include "engine/scripting/services/random_services.h"
#include "engine/scripting/services/save_services.h"
#include "engine/scripting/services/timer_services.h"
#include "engine/scripting/services/world_services.h"

namespace engine::core {
class ServiceLocator;
} // namespace engine::core

namespace engine::scripting {

/// Every operation scripting reaches the runtime through, one base per
/// domain. The runtime fills it field by field; binding it hands each
/// domain's table to the binding files of that domain. Every pointer is
/// null until filled.
struct RuntimeServices final : WorldServices,
                               CameraServices,
                               RandomServices,
                               NavigationServices,
                               PhysicsServices,
                               TimerServices,
                               PoolServices,
                               AudioServices,
                               EffectsServices,
                               SaveServices,
                               AssetServices {};

/// Binds the runtime world into an explicit service locator. Binding
/// replaces any current World entry (last writer wins); passing nullptr
/// unbinds, removing the entry only while it still holds the world this
/// bridge registered so a newer provider is never clobbered.
void bind_runtime_world(runtime::World *world,
                        core::ServiceLocator &locator) noexcept;
/// Binds runtime services into an explicit service locator; same
/// last-writer-wins bind and ownership-checked unbind as bind_runtime_world.
void bind_runtime_services(const RuntimeServices *services,
                           core::ServiceLocator &locator) noexcept;

} // namespace engine::scripting
