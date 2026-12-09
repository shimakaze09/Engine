// The calling thread's engine index; see engine/core/thread_index.h.

#include "engine/core/thread_index.h"

namespace engine::core {
namespace {

thread_local std::uint32_t g_threadIndex = 0U;

} // namespace

std::uint32_t current_thread_index() noexcept { return g_threadIndex; }

void set_current_thread_index(std::uint32_t index) noexcept {
  g_threadIndex = index;
}

} // namespace engine::core
