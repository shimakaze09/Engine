// Declares the editor's Audio Source preview: auditioning a source's sound
// while no run plays, as Unity's AudioSource and Unreal's sound cue
// previews do, from the Inspector's Preview button or the audio_preview
// console command. One preview plays at a time, flat (2D) at the source's
// volume, pitch, loop and bus; it stops when asked, when its entity is no
// longer the one selected, when play starts, and when the editor's World
// changes or the editor shuts down.

#pragma once

#include "engine/runtime/world.h"

namespace engine::editor {

/// Plays `source`'s sound for `entity`, replacing any preview. False, with
/// the reason logged, when its sound names nothing catalogued or will not
/// load, or the voice will not start. Main thread.
bool start_audio_preview(runtime::Entity entity,
                         const runtime::AudioSourceComponent &source) noexcept;

/// Stops the preview and releases its sound; nothing when none plays.
void stop_audio_preview() noexcept;

/// The entity whose preview is sounding, or kInvalidEntity once it is
/// stopped or a one-shot has ended.
runtime::Entity audio_preview_entity() noexcept;

/// Keeps the preview to what the editor shows: stops it unless `selected`
/// is the previewed entity and `editing` (no run plays). Once a frame.
void update_audio_preview(runtime::Entity selected, bool editing) noexcept;

/// Registers audio_preview, which previews or stops the Audio Source of the
/// editor World's entity with a given persistent id (decision 0027). False
/// when the console refuses it, as it does a repeated registration.
bool register_audio_preview_command() noexcept;

} // namespace engine::editor
