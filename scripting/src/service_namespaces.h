// Declares the namespaced service tables scripts reach engine services
// through (decision 0028), as Unity's scripts reach Physics, Input and
// Time: Physics, Audio, Scene, Input, Time, Random, Debug, Navigation and
// Assets, each a global table whose members are engine.* functions
// themselves. One table of rows describes them, so a namespace adds no
// binding code, behaves exactly as the engine.* call it names, and the
// rows can be listed by a test or a type-definition generator.

#pragma once

#include <cstddef>

extern "C" {
#include "lua.h"
}

namespace engine::scripting {

/// One member of a service namespace: `space.name` is engine.`engineName`.
struct ServiceMember final {
  const char *space;
  const char *name;
  const char *engineName;
};

/// Every member of every service namespace, grouped by namespace. Static
/// storage; `*count` receives the row count.
const ServiceMember *service_members(std::size_t *count) noexcept;

/// Sets one global table per service namespace, each member the function
/// the `engine` global holds under its engineName. Call after `engine` is
/// set. A row naming no engine function is skipped and logged as an
/// Error, a defect the service namespace test rejects. Main thread, while
/// the VM is being built.
void register_service_namespaces(lua_State *state) noexcept;

} // namespace engine::scripting
