// Declares the per-platform half of the child-process runner
// (engine/core/process.h): start a child, read what it captured without
// waiting, reap it, end it, release it. platform_process.cpp builds
// ChildProcess and run_process on these; platform_process_windows.cpp
// implements them over Win32 and platform_process_sdl.cpp over SDL
// everywhere else.

#pragma once

#include "engine/core/process.h"

#include <cstddef>

namespace engine::core::process_backend {

/// Starts `spec`'s program with standard input on the null device; an
/// opaque child, or null when it cannot start.
void *spawn(const ProcessSpec &spec) noexcept;

/// Reads up to `capacity` bytes of the child's captured output into `out`
/// without waiting; 0 when none is waiting now or nothing is captured.
std::size_t read(void *child, char *out, std::size_t capacity) noexcept;

/// Whether the child has exited, waiting for it when `block`; once it
/// has, sets `*exitCode` to its status.
bool reap(void *child, bool block, int *exitCode) noexcept;

/// Ends the child at once; reap it afterwards.
void terminate(void *child) noexcept;

/// Releases what the child holds. It must have been reaped.
void release(void *child) noexcept;

} // namespace engine::core::process_backend
