// Verifies the look the editor's dialogs share (editor_dialog.h) on a
// headless ImGui frame: where one stands and how wide it is, also after the
// editor's window changes size or the author drags it, that its text wraps
// in it, where its buttons stand, which of them Enter and Escape press, and
// that the text it asks for is typed over what was there.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <span>

#include "../test_harness.h"
#include "editor_dialog.h"
#include "editor_menu_keys.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"

namespace {

using engine::editor::Dialog;
using engine::editor::DialogButton;
using engine::editor::DialogButtonRole;
using engine::editor::kNoDialogButton;

engine::tests::TestContext g_tests;

constexpr const char *kId = "Question";
constexpr const char *kLongText =
    "Your changes since the last save are lost if you do not save them, and "
    "there is no way to bring them back once the editor has closed, so "
    "please be sure before you press the button at the left.";

constexpr DialogButton kThree[] = {
    {"Discard", DialogButtonRole::Loses, "Your changes are lost"},
    {"Cancel", DialogButtonRole::Cancel, nullptr},
    {"Save", DialogButtonRole::Main, nullptr},
};
constexpr int kDiscard = 0;
constexpr int kCancel = 1;
constexpr int kSave = 2;

/// A dialog that only tells something, and one that has to be answered.
constexpr DialogButton kNotice[] = {
    {"Copy", DialogButtonRole::Other, nullptr},
    {"Close", DialogButtonRole::Close, nullptr},
};
constexpr int kClose = 1;
constexpr DialogButton kDemand[] = {
    {"Discard", DialogButtonRole::Loses, nullptr},
    {"Recover", DialogButtonRole::Main, nullptr},
};

/// One frame of the dialog with `buttons`, opened when `open` is set.
/// Returns the button pressed, or kNoDialogButton.
int dialog_frame(std::span<const DialogButton> buttons, bool open = false) {
  int pressed = kNoDialogButton;
  engine::editor::update_menu_keys();
  ImGui::NewFrame();
  if (open) {
    ImGui::OpenPopup(kId);
  }
  Dialog dialog{};
  dialog.id = kId;
  dialog.title = "Save changes?";
  if (engine::editor::begin_dialog(dialog)) {
    ImGui::TextUnformatted(kLongText);
    pressed = engine::editor::dialog_buttons(buttons);
    if (pressed != kNoDialogButton) {
      ImGui::CloseCurrentPopup();
    }
    engine::editor::end_dialog();
  }
  ImGui::Render();
  return pressed;
}

/// Opens the dialog and gives it the frames it takes to size and place
/// itself. Returns the button pressed meanwhile, which none is.
int open_dialog(std::span<const DialogButton> buttons) {
  int pressed = dialog_frame(buttons, true);
  for (int i = 0; i < 3; ++i) {
    pressed = std::max(pressed, dialog_frame(buttons));
  }
  return pressed;
}

int press(std::span<const DialogButton> buttons, ImGuiKey key) {
  ImGui::GetIO().AddKeyEvent(key, true);
  const int pressed = dialog_frame(buttons);
  ImGui::GetIO().AddKeyEvent(key, false);
  return std::max(pressed, dialog_frame(buttons));
}

int click(std::span<const DialogButton> buttons, ImVec2 at) {
  ImGuiIO &io = ImGui::GetIO();
  io.AddMousePosEvent(at.x, at.y);
  int pressed = dialog_frame(buttons);
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  pressed = std::max(pressed, dialog_frame(buttons));
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  pressed = std::max(pressed, dialog_frame(buttons));
  io.AddMousePosEvent(-1.0F, -1.0F);
  return std::max(pressed, dialog_frame(buttons));
}

const ImGuiWindow &dialog_window() { return *ImGui::FindWindowByName(kId); }

/// Where the dialog's buttons stand: a point just inside the left end of
/// their line and one just inside its right end.
struct Foot final {
  ImVec2 left;
  ImVec2 right;
};
Foot foot_of(const ImGuiWindow &window) {
  const float y = window.Pos.y + window.Size.y - window.WindowPadding.y - 6.0F;
  return {
      ImVec2(window.Pos.x + window.WindowPadding.x + 6.0F, y),
      ImVec2(window.Pos.x + window.Size.x - window.WindowPadding.x - 6.0F, y)};
}

/// Whether the dialog's middle is within a pixel of (`x`, `y`): it stands
/// on whole pixels, and its height may be odd.
bool stands_at(float x, float y) {
  const ImGuiWindow &window = dialog_window();
  const ImVec2 middle(window.Pos.x + (window.Size.x * 0.5F),
                      window.Pos.y + (window.Size.y * 0.5F));
  return (std::abs(middle.x - x) <= 1.0F) && (std::abs(middle.y - y) <= 1.0F);
}

void check_shape() {
  g_tests.check(open_dialog(kThree) == kNoDialogButton,
                "opening a dialog presses none of its buttons");
  const ImGuiWindow &window = dialog_window();
  g_tests.check(window.Size.x == engine::editor::editor_px(440.0F),
                "a dialog is as wide as it was asked to be");
  g_tests.check(stands_at(400.0F, 300.0F),
                "it stands in the middle of the window");
  // Three lines of text and one of buttons at least, and nothing past the
  // side: a line that did not wrap would be wider than the dialog.
  g_tests.check((window.Size.y > (ImGui::GetTextLineHeight() * 6.0F)) &&
                    (window.ContentSize.x <=
                     (window.Size.x - (window.WindowPadding.x * 2.0F))),
                "its text wraps inside it");
}

/// Drags the dialog by its heading's empty end, 60 pixels right and 40 down.
void drag_dialog() {
  const ImGuiWindow &window = dialog_window();
  const ImVec2 at(window.Pos.x + window.Size.x - 30.0F, window.Pos.y + 30.0F);
  ImGuiIO &io = ImGui::GetIO();
  io.AddMousePosEvent(at.x, at.y);
  static_cast<void>(dialog_frame(kThree));
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  static_cast<void>(dialog_frame(kThree));
  io.AddMousePosEvent(at.x + 60.0F, at.y + 40.0F);
  static_cast<void>(dialog_frame(kThree));
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  static_cast<void>(dialog_frame(kThree));
  io.AddMousePosEvent(-1.0F, -1.0F);
  static_cast<void>(dialog_frame(kThree));
}

/// A dialog that opens while the window still has the loading screen's size
/// is in the middle of the editor's window once that has its own.
void check_place() {
  drag_dialog();
  g_tests.check(stands_at(460.0F, 340.0F),
                "a dialog stays where the author drags it");
  ImGuiIO &io = ImGui::GetIO();
  const ImVec2 before = io.DisplaySize;
  io.DisplaySize = ImVec2(1200.0F, 700.0F);
  static_cast<void>(dialog_frame(kThree));
  static_cast<void>(dialog_frame(kThree));
  g_tests.check(stands_at(600.0F, 350.0F),
                "it is in the middle again once the window changes size");
  io.DisplaySize = before;
  static_cast<void>(dialog_frame(kThree));
  static_cast<void>(dialog_frame(kThree));
}

void check_mouse() {
  const Foot foot = foot_of(dialog_window());
  g_tests.check(click(kThree, foot.left) == kDiscard,
                "the button that loses work stands at the left end");
  static_cast<void>(open_dialog(kThree));
  g_tests.check(click(kThree, foot.right) == kSave,
                "the main one stands at the right end");
}

void check_keys() {
  static_cast<void>(open_dialog(kThree));
  g_tests.check(press(kThree, ImGuiKey_Enter) == kSave,
                "Enter presses the main button");
  static_cast<void>(open_dialog(kThree));
  g_tests.check(press(kThree, ImGuiKey_Escape) == kCancel,
                "Escape presses the one that changes nothing");
  static_cast<void>(open_dialog(kNotice));
  const int byEnter = press(kNotice, ImGuiKey_Enter);
  static_cast<void>(open_dialog(kNotice));
  g_tests.check((byEnter == kClose) &&
                    (press(kNotice, ImGuiKey_Escape) == kClose),
                "both close a dialog that only tells something");
  static_cast<void>(open_dialog(kDemand));
  g_tests.check((press(kDemand, ImGuiKey_Escape) == kNoDialogButton) &&
                    (press(kDemand, ImGuiKey_Enter) == 1),
                "a dialog nothing leaves as it was has no answer to Escape");
  // The arrow moves from the main button to the one before it.
  static_cast<void>(open_dialog(kThree));
  static_cast<void>(press(kThree, ImGuiKey_LeftArrow));
  g_tests.check(press(kThree, ImGuiKey_Enter) == kCancel,
                "a button the arrow keys reached answers Enter itself");
}

/// One frame of a dialog that asks for `name`, opened with the field given
/// the keyboard when `open` is set. Returns the button pressed.
int field_frame(char (&name)[32], bool *edited, bool open = false) {
  ImGui::NewFrame();
  if (open) {
    ImGui::OpenPopup(kId);
  }
  Dialog dialog{};
  dialog.id = kId;
  dialog.title = "Rename";
  int pressed = kNoDialogButton;
  if (engine::editor::begin_dialog(dialog)) {
    engine::editor::DialogField field{};
    field.label = "New name";
    field.id = "##name";
    field.text = name;
    field.capacity = sizeof(name);
    field.focus = open;
    *edited = engine::editor::dialog_field(field);
    pressed = engine::editor::dialog_buttons(kThree);
    if (pressed != kNoDialogButton) {
      ImGui::CloseCurrentPopup();
    }
    engine::editor::end_dialog();
  }
  ImGui::Render();
  return pressed;
}

void check_field() {
  ImGuiIO &io = ImGui::GetIO();
  char name[32] = "crate";
  bool edited = false;
  static_cast<void>(field_frame(name, &edited, true));
  for (int i = 0; i < 3; ++i) {
    static_cast<void>(field_frame(name, &edited));
  }
  io.AddInputCharacter('b');
  static_cast<void>(field_frame(name, &edited));
  g_tests.check(edited && (std::strcmp(name, "b") == 0),
                "typing replaces the text the field opened with");
  io.AddKeyEvent(ImGuiKey_Enter, true);
  int pressed = field_frame(name, &edited);
  io.AddKeyEvent(ImGuiKey_Enter, false);
  pressed = std::max(pressed, field_frame(name, &edited));
  g_tests.check(pressed == kSave, "Enter in the field presses the main button");
}

void check_opening_key() {
  // The frame Enter opens the dialog on holds the key down already.
  ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
  const int opening = dialog_frame(kThree, true);
  int pressed = opening;
  for (int i = 0; i < 3; ++i) {
    pressed = std::max(pressed, dialog_frame(kThree));
  }
  ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
  pressed = std::max(pressed, dialog_frame(kThree));
  g_tests.check(pressed == kNoDialogButton,
                "the key that opened a dialog does not answer it");
  g_tests.check(press(kThree, ImGuiKey_Enter) == kSave,
                "pressed again, it does");
}

} // namespace

int main() {
  static_cast<void>(engine::core::initialize_logging());
  if (!engine::core::initialize_cvars()) {
    return 96;
  }
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO &io = ImGui::GetIO();
  io.DisplaySize = ImVec2(800.0F, 600.0F);
  io.DeltaTime = 1.0F / 60.0F;
  io.IniFilename = nullptr;
  unsigned char *pixels = nullptr;
  int width = 0;
  int height = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  engine::editor::register_editor_theme();
  engine::editor::paint_editor_theme();
  check_shape();
  check_place();
  check_mouse();
  check_keys();
  check_field();
  check_opening_key();
  ImGui::DestroyContext();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_dialog");
}
