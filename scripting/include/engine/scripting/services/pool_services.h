// The entity pools scripting's pool bindings acquire from and release
// to, owned by the runtime.

#pragma once

#include "engine/scripting/services/service_types.h"

namespace engine::scripting {

/// Entity pools a scene may hold and the entities one pool may seed. A
/// game pools each kind it spawns often (bullets, coins, enemies,
/// effects), so 16 kinds were met; a pool is about 13 KB of fixed storage.
constexpr std::size_t kMaxEntityPools = 64U;
constexpr std::size_t kMaxEntityPoolSize = 1024U;

/// Entity-pool operations the runtime provides to scripting; null until
/// bound.
struct PoolServices {
  // Entity pools: kMaxEntityPools slots the runtime owns, each seeded
  // against the World's current contents and expiring with them.
  bool (*entity_pool_init)(runtime::World *world, std::size_t slot,
                           std::size_t count) noexcept = nullptr;
  core::Entity (*entity_pool_acquire)(runtime::World *world,
                                      std::size_t slot) noexcept = nullptr;
  bool (*entity_pool_release)(runtime::World *world, std::size_t slot,
                              core::Entity entity) noexcept = nullptr;
  void (*entity_pool_reset_all)() noexcept = nullptr;
};

} // namespace engine::scripting
