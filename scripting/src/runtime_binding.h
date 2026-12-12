// Declares private runtime binding state used by the scripting module: the
// bound World, the services aggregate, and each domain's table within it.
// The domain tables are only declared here, so a binding file calls a
// domain only once it includes that domain's header under services/.

#pragma once

namespace engine::runtime {
class World;
} // namespace engine::runtime

namespace engine::core {
class ServiceLocator;
} // namespace engine::core

namespace engine::scripting {

struct RuntimeServices;
struct WorldServices;
struct CameraServices;
struct RandomServices;
struct NavigationServices;
struct PhysicsServices;
struct TimerServices;
struct PoolServices;
struct AudioServices;
struct EffectsServices;
struct SaveServices;
struct AssetServices;

/// Tracks runtime pointers mirrored into service locators for Lua callbacks.
struct ScriptingRuntimeBinding final {
  runtime::World *world = nullptr;
  const RuntimeServices *services = nullptr;
  /// The domain tables inside `services`: all set together when services
  /// are bound and all null when they are not.
  const WorldServices *worldServices = nullptr;
  const CameraServices *cameraServices = nullptr;
  const RandomServices *randomServices = nullptr;
  const NavigationServices *navigationServices = nullptr;
  const PhysicsServices *physicsServices = nullptr;
  const TimerServices *timerServices = nullptr;
  const PoolServices *poolServices = nullptr;
  const AudioServices *audioServices = nullptr;
  const EffectsServices *effectsServices = nullptr;
  const SaveServices *saveServices = nullptr;
  const AssetServices *assetServices = nullptr;
  core::ServiceLocator *worldLocator = nullptr;
  core::ServiceLocator *servicesLocator = nullptr;
};

/// Returns the process-local runtime binding state for scripting internals.
ScriptingRuntimeBinding &runtime_binding() noexcept;

/// True while both a World and the service tables are bound; every World
/// operation goes through the tables, so one without the other is unbound.
inline bool runtime_bound() noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  return (binding.world != nullptr) && (binding.services != nullptr);
}

/// Clears runtime binding pointers and any locator entries they registered.
void clear_runtime_binding() noexcept;

} // namespace engine::scripting
