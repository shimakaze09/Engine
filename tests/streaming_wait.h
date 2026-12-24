// Blocks a test until a streaming request has settled. The product never
// blocks on one: it looks at its requests once a frame.

#pragma once

#include <chrono>
#include <cstdint>
#include <mutex>

#include "engine/content/asset_streaming.h"

namespace engine::tests {

/// Waits until the request of `handle` is Ready or Failed, the queue shuts
/// down, or `timeoutMs` has passed, and returns the state it then has;
/// Failed for a handle the queue does not hold. A load only progresses
/// while something calls update_asset_streaming.
inline engine::content::LoadingState
wait_for_load(const engine::content::AssetStreamingQueue *queue,
              engine::content::LoadHandle handle,
              std::uint32_t timeoutMs = 5000U) noexcept {
  using engine::content::LoadingState;
  if ((queue == nullptr) || !handle.valid() ||
      (handle.index >= engine::content::AssetStreamingQueue::kMaxRequests)) {
    return LoadingState::Failed;
  }
  const engine::content::LoadRequest &request = queue->requests[handle.index];
  const auto state = [&]() noexcept {
    return (request.occupied && (request.generation == handle.generation))
               ? request.state
               : LoadingState::Failed;
  };
  std::unique_lock<std::mutex> lock(queue->mutex);
  static_cast<void>(queue->stateChanged.wait_for(
      lock, std::chrono::milliseconds(timeoutMs), [&]() noexcept {
        const LoadingState now = state();
        return queue->workerStopRequested || (now == LoadingState::Ready) ||
               (now == LoadingState::Failed);
      }));
  return state();
}

} // namespace engine::tests
