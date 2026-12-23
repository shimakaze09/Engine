// Declares the one look of the editor's dialogs, the questions and notices
// that stand over the whole window until they are answered: a heading
// beside a symbol that says what kind it is, the text under it, and the
// buttons at its foot, where Enter presses the main one and Escape the one
// that changes nothing.

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "editor_symbols.h"
#include "editor_theme.h"

namespace engine::editor {

/// What one dialog shows above its own content.
struct Dialog final {
  /// The popup's id, the one ImGui::OpenPopup is given.
  const char *id = "";
  /// The question, or what happened, in a few words; null for a dialog that
  /// draws its own heading.
  const char *title = nullptr;
  Symbol symbol = Symbol::Info;
  /// The symbol's colour: Info for a question, Warning or Danger for what
  /// went wrong.
  ThemeTone tone = ThemeTone::Info;
  /// How wide it is at UI scale 1; its height follows what it holds.
  float width = 440.0F;
};

/// Starts `dialog` when its popup is open, over the middle of the window
/// when it appears: its heading is drawn and the cursor left at its text,
/// which wraps at the dialog's edge. False when it is closed, and
/// end_dialog is then not called. Main thread, inside a frame.
bool begin_dialog(const Dialog &dialog) noexcept;

/// Ends what begin_dialog started.
void end_dialog() noexcept;

/// One line of text a dialog asks for.
struct DialogField final {
  /// What it asks for, on the line above the field.
  const char *label = "";
  /// The field's ImGui id.
  const char *id = "";
  char *text = nullptr;
  std::size_t capacity = 0U;
  /// Gives the field the keyboard, with all its text selected.
  bool focus = false;
  /// How many bytes at the start of its text `focus` selects instead, so
  /// typing leaves the rest, such as a file's extension; 0 selects all.
  std::size_t selected = 0U;
};

/// Draws `field` across the dialog. True when its text changed this frame.
/// Main thread, between begin_dialog and dialog_buttons.
bool dialog_field(const DialogField &field) noexcept;

/// Why the last answer was refused, in the danger tone under the dialog's
/// text; nothing for an empty `error`.
void dialog_error(const char *error) noexcept;

/// What a dialog's button is for, which decides where it stands, how it is
/// drawn and which key presses it.
enum class DialogButtonRole : std::uint8_t {
  Other,  ///< Another way on.
  Main,   ///< What the dialog is for: the accent button, which Enter presses.
  Close,  ///< The main one of a dialog that only tells something: Enter and
          ///< Escape both press it.
  Cancel, ///< Leaves everything as it was, as Escape does.
  Loses,  ///< Gives up work: in the danger tone, apart from the others.
};

struct DialogButton final {
  const char *label = "";
  DialogButtonRole role = DialogButtonRole::Other;
  /// Shown while the mouse is on it; null for none.
  const char *tooltip = nullptr;
};

/// What dialog_buttons returns when no button was pressed.
inline constexpr int kNoDialogButton = -1;

/// Draws a dialog's buttons at its foot: those that lose work from the left
/// end, the others up to the right end, each in the order given, so the
/// main one is given last. Returns the index of the one pressed this frame
/// by the mouse or by its key, or kNoDialogButton. The key that opened the
/// dialog is not its answer. Main thread, between begin_dialog and
/// end_dialog.
int dialog_buttons(std::span<const DialogButton> buttons) noexcept;

} // namespace engine::editor
