// The probe requests the renderer holds and the one that lit each view, for
// the suites that check what the runtime handed over and what a frame chose.

#pragma once

#include <cstddef>

#include "engine/renderer/render_view.h"

namespace engine::renderer {

struct ReflectionProbeRequest;

/// Number of probe requests currently stored.
std::size_t reflection_probe_request_count() noexcept;

/// Writes stored request `index`, with its values normalized, to `*out`;
/// false when there is no such request. Readable without a render backend.
bool get_reflection_probe_request(std::size_t index,
                                  ReflectionProbeRequest *out) noexcept;

/// The probe request lighting the last flush of view `id`, or -1 when the
/// sky environment does.
int active_reflection_probe(RenderViewId id) noexcept;

} // namespace engine::renderer
