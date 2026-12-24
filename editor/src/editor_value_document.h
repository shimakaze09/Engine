// Declares the document logic every asset editor shares whose asset is a
// plain value the runtime loads and saves whole -- a Particle System, a
// Post Profile: the edit buffer, the gesture bracketing that makes one drag
// one undo step, the command that undoes it, and the asset document gate's
// steps (editor_asset_document.h) over the value's own load, save, check
// and comparison. Written once, as templates over the editor's state type;
// a material keeps the runtime's state and its own logic. No ImGui
// dependency, so the logic is testable headless.
//
// A state type derives from ValueDocument<Value> and provides:
//   using Value = ...;
//   static constexpr const char *kKind;        // "Particle System"
//   static constexpr const char *kLogChannel;  // "editor.particles"
//   static bool load_value(const char *virtualPath, Value *out) noexcept;
//   static bool save_value(const char *virtualPath, const Value &) noexcept;
//   static bool value_valid(const Value &) noexcept;
//   static bool values_equal(const Value &, const Value &) noexcept;
//   void on_buffer_replaced() noexcept;  // the buffer took another value

#pragma once

#include <cstddef>
#include <cstdio>
#include <new>

#include "editor_asset_document.h"
#include "engine/core/logging.h"
#include "engine/editor/command_history.h"

namespace engine::editor {

/// A document of `Value`: the buffer edited, where the gesture under way
/// began, and its own history, so its edits never enter the scene's. Not
/// copyable: it owns its history in place.
template <typename Value> struct ValueDocument : AssetDocument {
  Value buffer{};
  Value gestureBefore{};
  CommandHistory history{};
};

/// One undoable edit of a value document: execute and undo set the buffer
/// to the after or before value. The state must outlive the command, which
/// its own history holds.
template <typename State> struct ValueEditCommand final : EditorCommand {
  State *state = nullptr;
  typename State::Value before{};
  typename State::Value after{};

  bool execute() noexcept override {
    state->buffer = after;
    state->on_buffer_replaced();
    return true;
  }
  bool undo() noexcept override {
    state->buffer = before;
    state->on_buffer_replaced();
    return true;
  }
  std::size_t memory_bytes() const noexcept override { return sizeof(*this); }
};

namespace value_document_detail {

template <typename State> State &state_of(void *context) noexcept {
  return *static_cast<State *>(context);
}

/// Records the gesture under way, if any, as one command, when the buffer
/// moved from where it began.
template <typename State> void finalize_gesture(State &state) noexcept {
  if (!state.gestureActive) {
    return;
  }
  state.gestureActive = false;
  if (State::values_equal(state.gestureBefore, state.buffer)) {
    return;
  }
  auto *command = new (std::nothrow) ValueEditCommand<State>();
  if (command == nullptr) {
    // The buffer already holds the gesture; without a command the history
    // cannot account for it, so the document stays dirty by hand.
    state.unrecordedEdit = true;
    char message[400] = {};
    std::snprintf(message, sizeof(message),
                  "edit to %s could not be recorded for undo (out of "
                  "memory); it stays unsaved until saved or reloaded",
                  state.virtualPath);
    core::log_message(core::LogLevel::Error, State::kLogChannel, message);
    return;
  }
  command->state = &state;
  command->before = state.gestureBefore;
  command->after = state.buffer;
  state.history.execute(command);
}

template <typename State> bool write_buffer(void *context) noexcept {
  State &state = state_of<State>(context);
  if (!State::value_valid(state.buffer)) {
    std::snprintf(state.lastSaveError, sizeof(state.lastSaveError),
                  "%.200s has a value out of range; it was not written",
                  state.virtualPath);
    return false;
  }
  if (!State::save_value(state.virtualPath, state.buffer)) {
    std::snprintf(state.lastSaveError, sizeof(state.lastSaveError),
                  "failed to write %s %.200s", State::kKind,
                  state.virtualPath);
    return false;
  }
  return true;
}

/// The gate's reload step: the file's value replaces the buffer as one
/// undoable edit, so Undo brings back what it replaced.
template <typename State> bool reload_buffer(void *context) noexcept {
  State &state = state_of<State>(context);
  typename State::Value loaded{};
  if (!State::load_value(state.virtualPath, &loaded)) {
    return false;
  }
  // An asset that would not open until now had no value to go back to.
  state.gestureActive = state.found;
  state.gestureBefore = state.buffer;
  state.found = true;
  state.buffer = loaded;
  state.on_buffer_replaced();
  finalize_gesture(state);
  asset_document_mark_saved(state, state.history);
  return true;
}

/// Loads `virtualPath` as a fresh document; the open one is clean or
/// discarded by now, so none of its commands can still matter.
template <typename State>
void open_document(void *context, const char *virtualPath) noexcept {
  State &state = state_of<State>(context);
  finalize_gesture(state);
  const bool wasUndoTarget = state.undoTarget;
  asset_document_clear(state);
  state.history.clear();
  // WORKAROUND: GCC 13.3 and 14.2 crash on the second `x = T{}` in one file
  // when T holds a defaulted array of structs with a default that is no
  // literal, as a particle system's color keys; 13.4 and 15.1 do not.
  // Assigning a named value is safe with all of them.
  const typename State::Value defaults{};
  state.buffer = defaults;
  state.open = true;
  state.undoTarget = wasUndoTarget;
  std::snprintf(state.virtualPath, sizeof(state.virtualPath), "%s",
                virtualPath);
  typename State::Value loaded{};
  state.found = State::load_value(virtualPath, &loaded);
  if (state.found) {
    state.buffer = loaded;
    asset_document_mark_saved(state, state.history);
  }
  state.on_buffer_replaced();
}

} // namespace value_document_detail

/// The editor's steps for `state`, as the document gate calls them.
template <typename State>
AssetDocumentOps value_document_ops(State &state) noexcept {
  AssetDocumentOps ops{};
  ops.context = &state;
  ops.logChannel = State::kLogChannel;
  ops.finalize_gesture = [](void *context) noexcept {
    value_document_detail::finalize_gesture(
        value_document_detail::state_of<State>(context));
  };
  ops.open = &value_document_detail::open_document<State>;
  ops.close = [](void *context) noexcept {
    State &closing = value_document_detail::state_of<State>(context);
    asset_document_close(closing, closing.history,
                         value_document_ops(closing));
  };
  ops.write = &value_document_detail::write_buffer<State>;
  ops.reload = &value_document_detail::reload_buffer<State>;
  return ops;
}

/// `state` as the editor-wide gates and the shared panel parts see it.
template <typename State>
AssetDocumentRef value_document_ref(State &state) noexcept {
  AssetDocumentRef ref{};
  ref.kind = State::kKind;
  ref.document = &state;
  ref.history = &state.history;
  ref.ops = value_document_ops(state);
  return ref;
}

/// True when the buffer differs from its file (asset_document_is_dirty).
template <typename State>
bool value_document_is_dirty(const State &state) noexcept {
  return asset_document_is_dirty(state, state.history);
}

/// Opens `virtualPath` through the gate: kept as is when already open,
/// deferred behind the prompt while the open one is dirty. An asset that
/// will not load opens with `found` false.
template <typename State>
void open_value_document(State &state, const char *virtualPath) noexcept {
  asset_document_request_open(state, state.history, value_document_ops(state),
                              virtualPath);
}

/// Closes at once when clean, otherwise arms the prompt.
template <typename State>
void request_close_value_document(State &state) noexcept {
  asset_document_request_close(state, state.history,
                               value_document_ops(state));
}

/// Closes without asking, dropping the history.
template <typename State> void close_value_document(State &state) noexcept {
  asset_document_close(state, state.history, value_document_ops(state));
}

/// The prompt's Save, Discard and Cancel (asset_document_prompt_*).
template <typename State>
void value_document_prompt_save(State &state) noexcept {
  asset_document_prompt_save(state, state.history, value_document_ops(state));
}
template <typename State>
void value_document_prompt_discard(State &state) noexcept {
  asset_document_prompt_discard(state, value_document_ops(state));
}
template <typename State>
void value_document_prompt_cancel(State &state) noexcept {
  asset_document_prompt_cancel(state);
}

/// Writes the buffer to its file through a staged sibling and an atomic
/// replace, unless the file changed on disk since it was read (then
/// diskConflict, unless `overwrite`). False, the file untouched and
/// lastSaveError set, on refusal, an invalid buffer or a failed write.
template <typename State>
bool save_value_document(State &state, bool overwrite) noexcept {
  return asset_document_save(state, state.history, value_document_ops(state),
                             overwrite);
}

/// Re-reads the file over the buffer as one undoable edit; false, with
/// lastSaveError set and nothing else changed, when it will not load.
template <typename State>
bool reload_value_document(State &state) noexcept {
  return asset_document_reload(state, value_document_ops(state));
}

/// Records the panel's frame: `beforeFrame` is the buffer before any widget
/// ran, `changed` whether one changed it, `anyItemActive` whether one is
/// still held. The first changed frame opens a gesture; the frame nothing
/// is held closes it as one ValueEditCommand, when the buffer differs from
/// where the gesture began. A change calls on_buffer_replaced.
template <typename State>
void value_document_apply_frame(State &state,
                                const typename State::Value &beforeFrame,
                                bool changed, bool anyItemActive) noexcept {
  if (!state.open || !state.found) {
    return;
  }
  if (changed) {
    if (!state.gestureActive) {
      state.gestureActive = true;
      state.gestureBefore = beforeFrame;
    }
    state.on_buffer_replaced();
  }
  if (state.gestureActive && !anyItemActive) {
    value_document_detail::finalize_gesture(state);
  }
}

/// Drops everything without recording a gesture or asking: the session is
/// ending or its World is being replaced.
template <typename State> void reset_value_document(State &state) noexcept {
  asset_document_clear(state);
  state.history.clear();
  const typename State::Value defaults{};
  state.buffer = defaults;
  state.gestureBefore = defaults;
  state.on_buffer_replaced();
}

} // namespace engine::editor
