// Counts the decoders the audio module opens, for the suites that hold it to
// one a sound load and none a playback.

#pragma once

#include <cstddef>

namespace engine::audio {

/// Decoders opened since the process started. Loading a sound opens one;
/// playing it, as a one-shot or not, opens none.
std::size_t audio_decoder_opens() noexcept;

} // namespace engine::audio
