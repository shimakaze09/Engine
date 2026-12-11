// Declares the audio half of the scripting bridge: the AudioServices table
// scripting's audio bindings call, on the audio module and the run's
// AudioSources.

#pragma once

#include "engine/scripting/services/audio_services.h"

namespace engine::runtime {

/// Every AudioServices operation, bound by member name. The source
/// operations act on the AudioSources bound with bind_audio_sources and
/// fail while none is.
scripting::AudioServices make_scripting_audio_services() noexcept;

} // namespace engine::runtime
