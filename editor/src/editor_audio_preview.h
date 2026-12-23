// Declares the editor's sound preview: hearing an Audio Source's sound, or a
// sound asset itself, while no run plays, as Unity's AudioSource and
// Unreal's sound cue previews do, from the Inspector's Preview button or
// the audio_preview and sound_preview console commands. One preview plays
// at a time, flat (2D): a source's at its volume, pitch, loop and bus, an
// asset's once, as it is. It stops when asked, when what it is of is no
// longer selected, when play starts, and when the editor's World changes or
// the editor shuts down.

#pragma once

#include "engine/runtime/world.h"

namespace engine::editor {

/// Plays `source`'s sound for `entity`, replacing any preview. False, with
/// the reason logged, when its sound names nothing catalogued or will not
/// load, or the voice will not start. Main thread.
bool start_audio_preview(runtime::Entity entity,
                         const runtime::AudioSourceComponent &source) noexcept;

/// Plays the sound asset at `virtualPath` ("assets/sounds/door.wav") once,
/// replacing any preview. False, with the reason logged, when the path does
/// not fit, the sound will not load or the voice will not start. Main
/// thread.
bool start_sound_preview(const char *virtualPath) noexcept;

/// Stops the preview and releases its sound; nothing when none plays.
void stop_audio_preview() noexcept;

/// The entity whose preview is sounding, or kInvalidEntity once it is
/// stopped or a one-shot has ended.
runtime::Entity audio_preview_entity() noexcept;

/// The path start_sound_preview was given while that preview sounds, else
/// "". Valid until the next preview starts or this one stops.
const char *sound_preview_path() noexcept;

/// Keeps the preview to what the editor shows: stops it once a run plays
/// (`editing` false), an entity's unless `selected` is that entity, and a
/// sound asset's once the asset chosen in the Assets panel
/// (`selectedAsset`, an OS path, or "" for none) is no longer the one that
/// was chosen when it began. Once a frame.
void update_audio_preview(runtime::Entity selected, bool editing,
                          const char *selectedAsset = "") noexcept;

/// Registers audio_preview, which previews or stops the Audio Source of the
/// editor World's entity with a given persistent id, and sound_preview,
/// which does so for a sound asset by its path in the project (decision
/// 0027). False when the console refuses one, as it does a repeated
/// registration.
bool register_audio_preview_command() noexcept;

} // namespace engine::editor
