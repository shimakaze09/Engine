// Implements the editor's dialogs (editor_dialog.h).

#include "editor_dialog.h"

#include <algorithm>
#include <cfloat>
#include <cstddef>

#include "imgui.h"
#include "imgui_internal.h"

#include "editor_facet_controls.h"
#include "editor_facet_tooltip.h"
#include "editor_session.h"

namespace engine::editor {

namespace {

/// The room inside a dialog's edge.
float dialog_padding() noexcept { return editor_px(20.0F); }

/// The disc a heading's symbol stands on, and its distance from the text.
float disc_side() noexcept { return editor_px(34.0F); }
float disc_gap() noexcept { return editor_px(14.0F); }

/// The heading: the symbol on a disc tinted with its tone, and the title on
/// the disc's middle line. The text under it starts at the title's left.
void draw_heading(const Dialog &dialog) noexcept {
  const float side = disc_side();
  const float glyph = editor_px(18.0F);
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const ImVec4 ink = theme_tone_color(dialog.tone);
  ImVec4 tint = ink;
  tint.w *= 0.16F;
  ImDrawList *list = ImGui::GetWindowDrawList();
  list->AddCircleFilled(ImVec2(at.x + (side * 0.5F), at.y + (side * 0.5F)),
                        side * 0.5F, ImGui::ColorConvertFloat4ToU32(tint));
  draw_symbol(
      list, dialog.symbol,
      ImVec2(at.x + ((side - glyph) * 0.5F), at.y + ((side - glyph) * 0.5F)),
      glyph, ImGui::ColorConvertFloat4ToU32(ink));
  ImGui::Indent(side + disc_gap());
  push_title_font(1.2F);
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() +
                       ((side - ImGui::GetTextLineHeight()) * 0.5F));
  ImGui::TextUnformatted(dialog.title);
  pop_title_font();
}

/// Every button of a dialog is at least this wide, so a short word is as
/// easy to hit as a long one.
float button_width(const DialogButton &button) noexcept {
  return std::max(editor_px(84.0F),
                  ImGui::CalcTextSize(button.label, nullptr, true).x +
                      (ImGui::GetStyle().FramePadding.x * 2.0F));
}

bool loses(const DialogButton &button) noexcept {
  return button.role == DialogButtonRole::Loses;
}

/// The width of the buttons that lose work, or of the others, side by side.
float group_width(std::span<const DialogButton> buttons, bool losing) noexcept {
  float width = 0.0F;
  for (const DialogButton &button : buttons) {
    if (loses(button) == losing) {
      width += ((width > 0.0F) ? ImGui::GetStyle().ItemSpacing.x : 0.0F) +
               button_width(button);
    }
  }
  return width;
}

bool draw_button(const DialogButton &button) noexcept {
  const ImVec2 size(button_width(button), 0.0F);
  bool pressed = false;
  if ((button.role == DialogButtonRole::Main) ||
      (button.role == DialogButtonRole::Close)) {
    pressed = primary_button(button.label, size);
    // Where the arrow keys and Tab start from.
    ImGui::SetItemDefaultFocus();
  } else if (loses(button)) {
    ImGui::PushStyleColor(ImGuiCol_Text, theme_tone_color(ThemeTone::Danger));
    pressed = ImGui::Button(button.label, size);
    ImGui::PopStyleColor();
  } else {
    pressed = ImGui::Button(button.label, size);
  }
  if (button.tooltip != nullptr) {
    show_item_tooltip("%s", button.tooltip);
  }
  return pressed;
}

/// Draws the buttons that lose work, or the others, on one line, and
/// returns the index of the one pressed.
int draw_group(std::span<const DialogButton> buttons, bool losing) noexcept {
  int pressed = kNoDialogButton;
  bool first = true;
  for (std::size_t i = 0U; i < buttons.size(); ++i) {
    if (loses(buttons[i]) != losing) {
      continue;
    }
    if (!first) {
      ImGui::SameLine();
    }
    first = false;
    if (draw_button(buttons[i])) {
      pressed = static_cast<int>(i);
    }
  }
  return pressed;
}

/// The first button with `role`, or kNoDialogButton.
int button_with(std::span<const DialogButton> buttons,
                DialogButtonRole role) noexcept {
  for (std::size_t i = 0U; i < buttons.size(); ++i) {
    if (buttons[i].role == role) {
      return static_cast<int>(i);
    }
  }
  return kNoDialogButton;
}

/// Whether the dialog has the keyboard and had it on the last frame too, so
/// neither the key that opened it nor the one that closed a menu of its own
/// answers it.
bool keyboard_is_ours() noexcept {
  ImGuiStorage *storage = ImGui::GetStateStorage();
  const ImGuiID key = ImGui::GetID("##dialog_keyboard_frame");
  const int frame = ImGui::GetFrameCount();
  const bool had = storage->GetInt(key, -1) == (frame - 1);
  const bool has = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows |
                                          ImGuiFocusedFlags_NoPopupHierarchy);
  if (has) {
    storage->SetInt(key, frame);
  }
  return has && had;
}

/// The button Enter or Escape presses this frame.
int button_of_key(std::span<const DialogButton> buttons) noexcept {
  if (!keyboard_is_ours()) {
    return kNoDialogButton;
  }
  const bool escape = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
  if (!escape && !ImGui::IsKeyPressed(ImGuiKey_Enter, false) &&
      !ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) {
    return kNoDialogButton;
  }
  const int own = button_with(buttons, escape ? DialogButtonRole::Cancel
                                              : DialogButtonRole::Main);
  return (own != kNoDialogButton)
             ? own
             : button_with(buttons, DialogButtonRole::Close);
}

/// Puts the dialog in the middle of the editor's window as it opens, and
/// again when that window changes size under it, as it does when the loading
/// screen gives way to the editor. In between, a dialog stays where the
/// author drags it to see what it covers.
void place_dialog(const Dialog &dialog,
                  const ImGuiViewport &viewport) noexcept {
  bool resized = false;
  if (ImGuiWindow *window = ImGui::FindWindowByName(dialog.id)) {
    const ImGuiID widthKey = ImHashStr("##editor_width");
    const ImGuiID heightKey = ImHashStr("##editor_height");
    ImGuiStorage &storage = window->StateStorage;
    resized = (storage.GetFloat(widthKey) != viewport.Size.x) ||
              (storage.GetFloat(heightKey) != viewport.Size.y);
    storage.SetFloat(widthKey, viewport.Size.x);
    storage.SetFloat(heightKey, viewport.Size.y);
  }
  ImGui::SetNextWindowPos(viewport.GetCenter(),
                          resized ? ImGuiCond_Always : ImGuiCond_Appearing,
                          ImVec2(0.5F, 0.5F));
}

} // namespace

bool begin_dialog(const Dialog &dialog) noexcept {
  const ImGuiViewport *viewport = ImGui::GetMainViewport();
  const float room = viewport->WorkSize.x - (dialog_padding() * 2.0F);
  place_dialog(dialog, *viewport);
  ImGui::SetNextWindowSize(
      ImVec2(std::min(editor_px(dialog.width), room), 0.0F));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                      ImVec2(dialog_padding(), dialog_padding()));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, editor_px(12.0F));
  const bool open = ImGui::BeginPopupModal(
      dialog.id, nullptr,
      ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize |
          ImGuiWindowFlags_NoSavedSettings);
  ImGui::PopStyleVar(2);
  if (!open) {
    return false;
  }
  ImGui::PushTextWrapPos(0.0F);
  if (dialog.title != nullptr) {
    draw_heading(dialog);
  }
  return true;
}

void end_dialog() noexcept {
  ImGui::PopTextWrapPos();
  ImGui::EndPopup();
}

bool dialog_field(const DialogField &field) noexcept {
  ImGui::PushStyleColor(ImGuiCol_Text, theme_tone_color(ThemeTone::Secondary));
  ImGui::TextUnformatted(field.label);
  ImGui::PopStyleColor();
  // Room for the ring the field wears while it has the keyboard.
  ImGui::Dummy(ImVec2(0.0F, 0.0F));
  if (field.focus) {
    ImGui::SetKeyboardFocusHere();
  }
  ImGui::SetNextItemWidth(-FLT_MIN);
  ImGui::InputText(field.id, field.text, field.capacity,
                   ImGuiInputTextFlags_AutoSelectAll);
  const bool edited = ImGui::IsItemEdited();
  // A click selects all of it, as in every other field; only the keyboard
  // the dialog itself hands over starts with a part.
  if ((field.selected > 0U) && ImGui::IsItemActivated() &&
      !ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    if (ImGuiInputTextState *state =
            ImGui::GetInputTextState(ImGui::GetItemID())) {
      state->SetSelection(0, static_cast<int>(field.selected));
    }
  }
  return edited;
}

void dialog_error(const char *error) noexcept {
  if ((error == nullptr) || (error[0] == '\0')) {
    return;
  }
  ImGui::PushStyleColor(ImGuiCol_Text, theme_tone_color(ThemeTone::Danger));
  ImGui::TextUnformatted(error);
  ImGui::PopStyleColor();
}

int dialog_buttons(std::span<const DialogButton> buttons) noexcept {
  ImGui::Dummy(ImVec2(0.0F, editor_px(8.0F)));
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                      ImVec2(editor_px(14.0F), editor_px(6.0F)));
  const float losing = group_width(buttons, true);
  const float others = group_width(buttons, false);
  // From the dialog's own edge, not from where its text is set in.
  const float start = dialog_padding();
  ImGui::SetCursorPosX(start);
  const float available = ImGui::GetContentRegionAvail().x;
  int pressed = draw_group(buttons, true);
  if ((losing > 0.0F) &&
      ((losing + ImGui::GetStyle().ItemSpacing.x + others) <= available)) {
    ImGui::SameLine();
  }
  ImGui::SetCursorPosX(start + std::max(0.0F, available - others));
  const int other = draw_group(buttons, false);
  pressed = (other != kNoDialogButton) ? other : pressed;
  ImGui::PopStyleVar();
  // Read every frame, since it also keeps when the dialog had the keyboard.
  const int byKey = button_of_key(buttons);
  return (pressed != kNoDialogButton) ? pressed : byKey;
}

} // namespace engine::editor
