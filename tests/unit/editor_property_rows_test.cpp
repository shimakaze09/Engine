// Verifies what the editor's settings rows do for the author, on headless
// ImGui frames: a number reads without the zeros that say nothing and, in a
// narrow field, gives up decimals before it gives up its place; a value
// dragged past its range stops at the range's end, and so does one typed
// into a slider's box; a field opened and left untyped hands nothing over,
// though its value moves meanwhile; one saved to a file is
// handed over once, when the field is let go; a switch stands at the row's
// end in a panel and beside its label on a wide page, where a drop-down and
// a slider keep the width of what they hold, and neither is squeezed past
// use in a narrow panel, where a colour gives up its channels' letters, not
// their digits, and a vector keeps its own; a row says what it is for, and
// why it cannot be changed, on its label and on its value, under what the
// value says itself; text and a button that do not fit are cut, and shown
// whole on hover, or stay inside their row; a heading stands nearer to what
// it heads; a drop-down's list checks the choice in use; and a menu's check
// row leaves its menu open.

#include "editor_ui_fixture.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>

#include "../test_harness.h"
#include "editor_facet_combos.h"
#include "editor_facet_menus.h"
#include "editor_facet_properties.h"
#include "editor_facet_tooltip.h"
#include "editor_inspector_widgets.h"
#include "editor_number_field.h"

namespace {

using namespace engine::editor;
using engine::tests::EditorUi;
using engine::tests::holds;

engine::tests::TestContext g_tests;

/// A row as wide as a panel's, and one as wide as a settings page's.
constexpr float kPanelRow = 400.0F;
constexpr float kPageRow = 620.0F;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

/// Where the item drawn last is.
ImRect item() noexcept {
  return ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
}

/// Draws `rows` in a window whose rows are `rowWidth` pixels wide.
template <typename Rows> void draw_rows(float rowWidth, Rows &&rows) {
  const float padding = ImGui::GetStyle().WindowPadding.x * 2.0F;
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(rowWidth + padding, 500.0F));
  ImGui::Begin("Rows");
  rows();
  ImGui::End();
}

std::string number(double value, const char *format, float width = 0.0F) {
  char text[64] = {};
  number_text(value, format, width, text, sizeof(text));
  return text;
}

void check_number_text(EditorUi &ui) {
  std::string whole;
  std::string narrow;
  std::string least;
  static_cast<void>(ui.frame([&]() {
    whole = number(1.5, "%.3f") + "|" + number(10.0, "%.3f") + "|" +
            number(-0.0004, "%.3f") + "|" + number(2.5, "%.2f m") + "|" +
            number(12.34, "%.1f%%");
    narrow = number(0.12345, "%.3f", ImGui::CalcTextSize("0.12").x);
    least = number(1234.5, "%.3f", 1.0F);
  }));
  check(whole == "1.5|10|0|2.5 m|12.3%",
        "a number reads without the zeros that end its decimals");
  check(narrow == "0.12", "a narrow field shows as many decimals as fit");
  check((least == "1234") || (least == "1235"),
        "and every digit before the point, however narrow");
}

/// Presses at `at`, moves `pixels` to the right in ten steps and lets go,
/// `rows` drawn each frame; returns the last frame's text.
template <typename Draw>
void drag(EditorUi &ui, ImVec2 at, float pixels, Draw &&draw) {
  ImGuiIO &io = ImGui::GetIO();
  static_cast<void>(ui.point(at, draw));
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  static_cast<void>(ui.frame(draw));
  for (int i = 1; i <= 10; ++i) {
    static_cast<void>(ui.point(
        ImVec2(at.x + (pixels * static_cast<float>(i) * 0.1F), at.y), draw));
  }
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  static_cast<void>(ui.frame(draw));
}

void check_drags(EditorUi &ui) {
  std::uint32_t count = 3U;
  std::int32_t steps = 2;
  float angle = 10.0F;
  int handedOver = 0;
  ImRect rows[3] = {};
  const auto draw = [&]() {
    draw_rows(kPanelRow, [&]() {
      static_cast<void>(inspector_drag_uint("Count", &count));
      rows[0] = item();
      static_cast<void>(inspector_slider_int("Steps", &steps, 0, 4));
      rows[1] = item();
      handedOver += inspector_saved_float("Angle", &angle,
                                          DragRange{0.5F, 0.0F, 45.0F}, "%.1f")
                        ? 1
                        : 0;
      rows[2] = item();
    });
  };
  static_cast<void>(ui.frame(draw));
  static_cast<void>(ui.frame(draw));
  drag(ui, rows[0].GetCenter(), -900.0F, draw);
  check(count == 0U, "a count dragged below zero stops there");
  // The slider's track, at the left of its box.
  drag(ui, ImVec2(rows[1].Min.x + 20.0F, rows[1].GetCenter().y), 900.0F, draw);
  check(steps == 4, "a slider's track ends at its range");

  ImGuiIO &io = ImGui::GetIO();
  const ImVec2 field = rows[2].GetCenter();
  static_cast<void>(ui.point(field, draw));
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  static_cast<void>(ui.frame(draw));
  static_cast<void>(ui.point(ImVec2(field.x + 20.0F, field.y), draw));
  static_cast<void>(ui.point(ImVec2(field.x + 40.0F, field.y), draw));
  check((handedOver == 0) && (angle == 10.0F),
        "a saved value is not handed over while it is dragged");
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  static_cast<void>(ui.frame(draw));
  static_cast<void>(ui.frame(draw));
  check((handedOver == 1) && (angle > 10.0F),
        "it is handed over once, when the field is let go");
}

/// Where the values of a row of each kind are drawn in rows `width` wide:
/// a number, a choice, a slider and a switch.
struct Values final {
  float rowEnd = 0.0F;
  ImRect number{};
  ImRect choice{};
  ImRect slider{};
  ImRect toggle{};
};

Values values_at(EditorUi &ui, float width) {
  Values values{};
  float number = 1.0F;
  float slid = 0.5F;
  int index = 0;
  bool on = false;
  constexpr const char *kNames[] = {"One", "Two"};
  const auto draw = [&]() {
    draw_rows(width, [&]() {
      values.rowEnd =
          ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
      static_cast<void>(inspector_drag_float("Number", &number));
      values.number = item();
      static_cast<void>(inspector_combo("Choice", &index, kNames, 2));
      values.choice = item();
      static_cast<void>(inspector_slider_float("Slider", &slid, 0.0F, 1.0F));
      values.slider = item();
      static_cast<void>(switch_row("Switch", &on));
      values.toggle = item();
    });
  };
  static_cast<void>(ui.frame(draw));
  static_cast<void>(ui.frame(draw));
  return values;
}

bool near_to(float a, float b) noexcept { return std::fabs(a - b) <= 1.0F; }

/// Clicks the field at `at`, types `text` over its value and presses Enter;
/// with no text it is left as it was opened, by a click on empty space.
template <typename Draw>
void enter(EditorUi &ui, ImVec2 at, const char *text, Draw &&draw) {
  static_cast<void>(ui.click(at, draw));
  static_cast<void>(ui.frame(draw));
  if (text[0] == '\0') {
    static_cast<void>(ui.click(ImVec2(at.x, 480.0F), draw));
    return;
  }
  static_cast<void>(ui.press(ImGuiKey_A, draw, ImGuiMod_Ctrl));
  static_cast<void>(ui.type(text, draw));
  static_cast<void>(ui.press(ImGuiKey_Enter, draw));
}

void check_typed_past_the_end(EditorUi &ui) {
  std::int32_t plants = 10;
  ImRect row{};
  const auto draw = [&]() {
    draw_rows(kPanelRow, [&]() {
      static_cast<void>(inspector_slider_int("Plants", &plants, 1, 100, "%d"));
      row = item();
    });
  };
  static_cast<void>(ui.frame(draw));
  const ImVec2 box(row.Max.x - 20.0F, row.GetCenter().y);
  enter(ui, box, "42", draw);
  check(plants == 42, "a number typed into a slider's box is taken");
  enter(ui, box, "-1", draw);
  check(plants == 1, "one below its range is the range's least");
  enter(ui, box, "5000", draw);
  check(plants == 100, "and one above it the most");
}

/// A running game moves the values the Inspector shows.
void check_opened_and_left(EditorUi &ui) {
  float height = 1.0F;
  int handedOver = 0;
  ImRect row{};
  const auto draw = [&]() {
    height += 0.25F;
    draw_rows(kPanelRow, [&]() {
      float shown = height;
      handedOver +=
          inspector_drag_float("Height", &shown, 0.1F, 0.0F, 0.0F, "%.3f") ? 1
                                                                           : 0;
      row = item();
    });
  };
  static_cast<void>(ui.frame(draw));
  enter(ui, row.GetCenter(), "", draw);
  static_cast<void>(ui.frame(draw));
  check(handedOver == 0,
        "a field opened and left untyped hands nothing over, though its "
        "value moved");
  enter(ui, row.GetCenter(), "7", draw);
  static_cast<void>(ui.frame(draw));
  check(handedOver == 1, "and what is typed into it once");
}

void check_value_widths(EditorUi &ui) {
  const Values panel = values_at(ui, kPanelRow);
  check(near_to(panel.number.Max.x, panel.rowEnd) &&
            near_to(panel.choice.Max.x, panel.rowEnd) &&
            near_to(panel.slider.Max.x, panel.rowEnd) &&
            near_to(panel.toggle.Max.x, panel.rowEnd),
        "in a panel every value ends at the row's end");
  const Values page = values_at(ui, kPageRow);
  check(near_to(page.toggle.Min.x, page.number.Min.x),
        "on a page a switch stands where the other values start");
  check(near_to(page.choice.GetWidth(), kChoiceWidth) &&
            near_to(page.choice.Min.x, page.number.Min.x),
        "and a drop-down is as wide as a choice needs");
  // The width a slider keeps is as wide as its column in a row of 500.
  bool steady = true;
  for (float width = 500.0F; width <= 700.0F; width += 40.0F) {
    steady = steady && near_to(values_at(ui, width).slider.GetWidth(),
                               page.slider.GetWidth());
  }
  check(steady, "and a slider keeps one width on every page with room for it");
  // A row that, halved, would leave a value no room for a word.
  constexpr float kLeast = 88.0F;
  const Values narrow = values_at(ui, 150.0F);
  check(near_to(std::min(narrow.choice.GetWidth(), kLeast), kLeast) &&
            near_to(std::min(narrow.slider.GetWidth(), kLeast), kLeast) &&
            near_to(narrow.choice.Max.x, narrow.rowEnd),
        "in a narrow panel a value takes the room it needs from its label");
}

/// The last segment of a lettered row: where it is, how wide its value is
/// drawn, and what the frame says after it while the pointer rests there.
struct LastSegment final {
  ImRect area{};
  float drawn = 0.0F;
  std::string hover;
};

/// Draws a field of `count` components with `row`, `width` pixels wide and
/// `value` in its last segment.
template <typename Row>
LastSegment last_segment(EditorUi &ui, float width, int count,
                         const char *value, Row &&row) {
  LastSegment last{};
  const auto draw = [&]() {
    draw_rows(width, [&]() {
      row();
      last.area = item();
      last.area.Min.x =
          last.area.Max.x - (last.area.GetWidth() / static_cast<float>(count));
      const ImU32 ink = ImGui::GetColorU32(ImGuiCol_Text);
      float from = FLT_MAX;
      float to = -FLT_MAX;
      for (const ImDrawVert &corner : ImGui::GetWindowDrawList()->VtxBuffer) {
        if ((corner.col == ink) && last.area.Contains(corner.pos)) {
          from = std::min(from, corner.pos.x);
          to = std::max(to, corner.pos.x);
        }
      }
      last.drawn = to - from;
    });
  };
  static_cast<void>(ui.point(ImVec2(900.0F, 500.0F), draw));
  static_cast<void>(ui.frame(draw));
  const std::string text = ui.rest(last.area.GetCenter(), draw);
  const std::size_t at = text.rfind(value);
  check(at != std::string::npos, "the last segment shows its value");
  last.hover = (at != std::string::npos) ? text.substr(at) : text;
  return last;
}

void check_narrow_letters(EditorUi &ui) {
  constexpr float kNarrow = 150.0F;
  float color[4] = {1.0F, 1.0F, 1.0F, 1.0F};
  const auto tint = [&color]() {
    static_cast<void>(inspector_linear_color4("Tint", color));
  };
  const LastSegment wide = last_segment(ui, kPanelRow, 4, "255", tint);
  const LastSegment narrow = last_segment(ui, kNarrow, 4, "255", tint);
  check((wide.drawn > 10.0F) &&
            (narrow.area.GetWidth() < (wide.area.GetWidth() * 0.75F)),
        "a colour's channels are narrower in a narrow panel");
  check(std::fabs(narrow.drawn - wide.drawn) < 0.5F,
        "and still show every digit");
  check(!holds(wide.hover, "A") && holds(narrow.hover, "A"),
        "one with no room for its letter says it on hover");
  float offset[3] = {-1.25F, -1.25F, -1.25F};
  const auto vector = [&offset]() {
    static_cast<void>(
        inspector_drag_float3("Offset", offset, 0.1F, 0.0F, 0.0F));
  };
  const float whole = last_segment(ui, kPanelRow, 3, "-1.25", vector).drawn;
  const LastSegment cut = last_segment(ui, kNarrow, 3, "-1.25", vector);
  check(!holds(cut.hover, "Z") && (cut.drawn > 10.0F) && (cut.drawn < whole),
        "a vector as narrow gives up a decimal and keeps its letters");
}

void check_explained_row(EditorUi &ui) {
  float value = 1.0F;
  bool enabled = true;
  const char *own = nullptr;
  ImRect field{};
  const auto draw = [&]() {
    draw_rows(kPanelRow, [&]() {
      ImGui::BeginDisabled(!enabled);
      static_cast<void>(inspector_drag_float("Speed", &value));
      ImGui::EndDisabled();
      field = item();
      if (own != nullptr) {
        show_item_tooltip("%s", own);
      }
      explain_row("How fast it goes.",
                  enabled ? nullptr : "To use it, turn on Engine.");
    });
  };
  static_cast<void>(ui.frame(draw));
  const ImVec2 onLabel(20.0F, field.GetCenter().y);
  check(holds(ui.rest(onLabel, draw), "How fast it goes.") &&
            holds(ui.rest(field.GetCenter(), draw), "How fast it goes."),
        "a row says what it is for on its label and on its value");
  check(!holds(ui.point(ImVec2(300.0F, 400.0F), draw), "How fast"),
        "and nothing away from it");
  enabled = false;
  const std::string disabled = ui.rest(field.GetCenter(), draw);
  check(holds(disabled, "How fast it goes.") &&
            holds(disabled, "To use it, turn on Engine."),
        "one that cannot be changed says why as well");
  enabled = true;
  own = "1.25 stops";
  const std::string both = ui.rest(field.GetCenter(), draw);
  const std::size_t first = both.find("1.25 stops");
  check((first != std::string::npos) &&
            (both.find("How fast it goes.", first) != std::string::npos),
        "what the value says itself stands above it");
}

void check_what_does_not_fit(EditorUi &ui) {
  constexpr const char *kPath = "assets/props/ruins/a_long_name_of_a_wall.mesh";
  ImRect row{};
  ImRect button{};
  const auto draw = [&]() {
    draw_rows(150.0F, [&]() {
      const ImVec2 at = ImGui::GetCursorScreenPos();
      text_row("From", kPath);
      row = ImRect(at.x, at.y, at.x + 150.0F, at.y + ImGui::GetFrameHeight());
      static_cast<void>(value_button("Apply to Prefab"));
      button = item();
    });
  };
  static_cast<void>(ui.frame(draw));
  static_cast<void>(ui.frame(draw));
  const std::string over =
      ui.rest(ImVec2(row.Max.x - 10.0F, row.GetCenter().y), draw);
  const std::size_t first = over.find(kPath);
  check((first != std::string::npos) &&
            (over.find(kPath, first + 1U) != std::string::npos),
        "text cut in its row is whole in its tooltip");
  check((button.Min.x >= (row.Min.x - 1.0F)) &&
            (button.Max.x <= (row.Max.x + 1.0F)),
        "a button wider than the values' column stays inside its row");
}

void check_long_tooltip(EditorUi &ui) {
  float widest = 0.0F;
  const auto draw = [&]() {
    draw_rows(kPanelRow, [&]() {
      ImGui::Button("Sentence");
      show_item_tooltip("%s", "A sentence that goes on for so long that one "
                              "line of it would cross most of the screen, "
                              "which nobody reads from end to end.");
    });
    for (const ImGuiWindow *window : GImGui->Windows) {
      if (window->WasActive &&
          ((window->Flags & ImGuiWindowFlags_Tooltip) != 0)) {
        widest = window->Size.x;
      }
    }
  };
  static_cast<void>(ui.rest(ImVec2(20.0F, 40.0F), draw));
  check((widest > 0.0F) && (widest < (ImGui::GetFontSize() * 30.0F)),
        "a tooltip's sentence wraps at a width that reads well");
}

void check_headings(EditorUi &ui) {
  float value = 0.0F;
  float above = 0.0F;
  float below = 0.0F;
  int removed = 0;
  ImRect trash{};
  const auto draw = [&]() {
    draw_rows(kPanelRow, [&]() {
      begin_card();
      static_cast<void>(inspector_drag_float("First", &value));
      const float rowEnds = item().Max.y;
      group_heading("Group");
      above = item().Min.y - rowEnds;
      const float headingEnds = item().Max.y;
      static_cast<void>(inspector_drag_float("Second", &value));
      below = item().Min.y - headingEnds;
      removed += item_heading("Burst 1", "Remove Burst 1") ? 1 : 0;
      trash = item();
      end_card();
    });
  };
  static_cast<void>(ui.frame(draw));
  static_cast<void>(ui.frame(draw));
  check(above > (below + 2.0F),
        "a heading stands nearer to the rows it heads than to those above");
  check(holds(ui.rest(trash.GetCenter(), draw), "Remove Burst 1"),
        "an item's trash button names what it removes");
  static_cast<void>(ui.click(trash.GetCenter(), draw));
  check(removed == 1, "a click on it asks for the removal once");
}

void check_lists_and_menus(EditorUi &ui) {
  int index = 1;
  bool warnings = false;
  constexpr const char *kNames[] = {"None", "Linear", "Exponential"};
  ImRect field{};
  const auto draw = [&]() {
    draw_rows(kPanelRow, [&]() {
      static_cast<void>(combo("##mode", &index, kNames, 3));
      field = item();
      if (ImGui::Button("Filters")) {
        ImGui::OpenPopup("filters");
      }
      if (ImGui::BeginPopup("filters")) {
        static_cast<void>(check_item("Warnings", &warnings));
        ImGui::EndPopup();
      }
    });
  };
  static_cast<void>(ui.frame(draw));
  static_cast<void>(ui.click(field.GetCenter(), draw));
  static_cast<void>(ui.frame(draw));
  const ImGuiWindow *list = GImGui->OpenPopupStack.empty()
                                ? nullptr
                                : GImGui->OpenPopupStack.back().Window;
  check(list != nullptr, "a click opens the choices");
  if (list != nullptr) {
    // The last of three rows of one height.
    const float row = (list->ContentSize.y) / 3.0F;
    static_cast<void>(
        ui.click(ImVec2(list->Rect().GetCenter().x,
                        list->Rect().Max.y - ImGui::GetStyle().WindowPadding.y -
                            (row * 0.5F)),
                 draw));
  }
  check((index == 2) && GImGui->OpenPopupStack.empty(),
        "choosing one sets it and closes the list");

  static_cast<void>(
      ui.click(ImVec2(field.Min.x + 20.0F, field.Max.y + 16.0F), draw));
  static_cast<void>(ui.frame(draw));
  const ImGuiWindow *menu = GImGui->OpenPopupStack.empty()
                                ? nullptr
                                : GImGui->OpenPopupStack.back().Window;
  check(menu != nullptr, "the button opens its menu");
  if (menu != nullptr) {
    static_cast<void>(ui.click(menu->Rect().GetCenter(), draw));
    static_cast<void>(ui.frame(draw));
  }
  check(warnings && !GImGui->OpenPopupStack.empty(),
        "a check row turns its value over and leaves the menu open");
}

} // namespace

int main() {
  EditorUi ui(1000.0F, 600.0F);
  if (!ui.ready()) {
    return 2;
  }
  // As the editor has it: a click on a number types into it.
  ImGui::GetIO().ConfigDragClickToInputText = true;
  check_number_text(ui);
  check_drags(ui);
  check_typed_past_the_end(ui);
  check_opened_and_left(ui);
  check_value_widths(ui);
  check_narrow_letters(ui);
  check_explained_row(ui);
  check_what_does_not_fit(ui);
  check_long_tooltip(ui);
  check_headings(ui);
  check_lists_and_menus(ui);
  return g_tests.finish("editor_property_rows");
}
