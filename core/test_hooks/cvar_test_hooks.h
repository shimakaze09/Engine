// Counts what reading console variables cost, for the suites that hold a
// hot path to its handles.

#pragma once

#include <cstdint>

namespace engine::core {

/// By-name table scans so far (registration, name lookups, name getters
/// and setters): a hot path that holds handles adds none after its first
/// frame.
std::uint64_t cvar_name_lookup_count() noexcept;
/// String reads so far, by name or by handle; every one takes the registry
/// mutex, so a consumer that compares the change stamp first adds none
/// while its variable is unchanged.
std::uint64_t cvar_string_read_count() noexcept;

} // namespace engine::core
