// A count only the engine's own suites read: how often a walk, a lookup or
// a file read ran, for the tests that bound what an operation costs. It
// counts in a build with the tests and is empty in every other, so the
// editor and the player a user builds hold neither the number nor the
// increment.

#pragma once

#include <cstdint>

namespace engine::core {

/// Counts calls of count() in a build with the tests. total() is there for
/// a test hook to hand out and for nothing else, so it does not exist
/// without them. Not synchronized: a counter is guarded by whatever guards
/// the code it counts.
class TestCounter final {
#if defined(ENGINE_TEST_HOOKS)
public:
  void count() noexcept { ++m_total; }
  std::uint64_t total() const noexcept { return m_total; }

private:
  std::uint64_t m_total = 0U;
#else
public:
  void count() noexcept {}
#endif
};

} // namespace engine::core
