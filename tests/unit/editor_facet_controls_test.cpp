// Verifies Facet's shared controls (editor/src/editor_facet_controls.h) on
// headless ImGui frames: a symbol button reports a click only while it is
// enabled, and fades with a region that is turned off; a section header
// starts in its default state, opens and closes on a click, keeps that state
// per label, and still toggles with a label too long to pad; a property row
// puts its label in the left column and
// its value from there to the row's end, and a "##" row only the value;
// a window's rows line their values up behind its widest label, up to
// half the row, so no label is cut short, and a label wider than that
// sits above its value; a camera shows Field of View only in perspective
// and Orthographic Size only in orthographic;
// a field name reads as a label; a field's label names no unit; a
// vector's and a colour's components are named by their letters, in one
// joined field filling the row, under its label when the row is too
// narrow to hold it beside, and inside the row however narrow; a card insets
// its rows from both edges; a switch flips its value on a click and a dashed
// button reports its click; and every component the Inspector can show and
// every asset type the Assets panel lists has a symbol, a component's the same
// one an entity with only that component shows; and the engine's icon fills
// its own square on whole pixels, in the same colours whatever the accent.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#include "../test_harness.h"
#include "editor_component_registry.h"
#include "editor_entity_symbol.h"
#include "editor_facet_combos.h"
#include "editor_facet_controls.h"
#include "editor_facet_menus.h"
#include "editor_facet_properties.h"
#include "editor_inspector_widgets.h"
#include "editor_panels_inspector_generic.h"
#include "editor_symbols.h"
#include "editor_theme.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/runtime/reflect_types.h"
#include "engine/runtime/world.h"

namespace {

using namespace engine::editor;

engine::tests::TestContext g_tests;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

/// What one frame of the probe window saw.
struct ControlsFrame final {
  bool buttonClicked = false;
  ImVec2 buttonCenter{};
  bool firstOpen = false;
  ImVec2 firstCenter{};
  bool secondOpen = false;
  bool closedOpen = false;
  bool longOpen = false;
  ImVec2 longCenter{};
};

struct ProbeOptions final {
  bool buttonEnabled = true;
  const char *longLabel = "";
};

ImVec2 item_center() noexcept {
  const ImVec2 min = ImGui::GetItemRectMin();
  const ImVec2 max = ImGui::GetItemRectMax();
  return ImVec2((min.x + max.x) * 0.5F, (min.y + max.y) * 0.5F);
}

ControlsFrame probe_frame(const ProbeOptions &options) noexcept {
  ControlsFrame frame{};
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(420.0F, 400.0F));
  ImGui::Begin("Probe");
  SymbolButton button{};
  button.id = "##probe_button";
  button.symbol = Symbol::Gear;
  button.enabled = options.buttonEnabled;
  frame.buttonClicked = symbol_button(button);
  frame.buttonCenter = item_center();
  frame.firstOpen = section_header("Physics", Symbol::Physics);
  frame.firstCenter = item_center();
  frame.secondOpen = section_header("Audio", Symbol::Audio);
  frame.closedOpen = section_header("Advanced", Symbol::Gear, false);
  frame.longOpen = section_header(options.longLabel, Symbol::Entity);
  frame.longCenter = item_center();
  ImGui::End();
  ImGui::Render();
  return frame;
}

/// Presses and releases the left button at `at`, returning whether any of
/// the frames saw the probe button clicked, and the last frame in `last`.
bool click(ImVec2 at, const ProbeOptions &options,
           ControlsFrame *last) noexcept {
  ImGuiIO &io = ImGui::GetIO();
  bool clicked = false;
  io.AddMousePosEvent(at.x, at.y);
  *last = probe_frame(options);
  clicked = clicked || last->buttonClicked;
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  *last = probe_frame(options);
  clicked = clicked || last->buttonClicked;
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  *last = probe_frame(options);
  clicked = clicked || last->buttonClicked;
  io.AddMousePosEvent(-100.0F, -100.0F);
  *last = probe_frame(options);
  return clicked;
}

void check_controls() noexcept {
  // Several times as long as the window is wide.
  std::string longLabel(300U, 'x');
  ProbeOptions options{};
  options.longLabel = longLabel.c_str();
  ControlsFrame frame = probe_frame(options);
  frame = probe_frame(options);

  check(click(frame.buttonCenter, options, &frame),
        "an enabled symbol button reports its click");
  ProbeOptions disabled = options;
  disabled.buttonEnabled = false;
  check(!click(frame.buttonCenter, disabled, &frame),
        "a disabled symbol button never reports a click");

  check(frame.firstOpen && frame.secondOpen,
        "a section opens by default");
  check(!frame.closedOpen, "a section asked to start closed is closed");
  click(frame.firstCenter, options, &frame);
  check(!frame.firstOpen, "clicking an open section's header closes it");
  check(frame.secondOpen, "the other sections keep their own state");
  click(frame.firstCenter, options, &frame);
  check(frame.firstOpen, "clicking it again opens it");

  check(frame.longOpen, "a section with a long label opens by default");
  click(frame.longCenter, options, &frame);
  check(!frame.longOpen, "a section with a long label still toggles");
  check(ImGui::FindWindowByName("Probe")->ScrollMax.x == 0.0F,
        "and its label, cut, makes the window no wider");
}

/// How opaque a symbol button's symbol is drawn, up to 255, in a region
/// that is on or turned off.
unsigned symbol_opacity(bool regionOn) noexcept {
  ImGui::NewFrame();
  ImGui::Begin("Probe");
  ImGui::BeginDisabled(!regionOn);
  const ImDrawList *const list = ImGui::GetWindowDrawList();
  const int first = list->VtxBuffer.Size;
  SymbolButton button{};
  button.id = "##faded";
  button.symbol = Symbol::Gear;
  static_cast<void>(symbol_button(button));
  unsigned strongest = 0U;
  for (int i = first; i < list->VtxBuffer.Size; ++i) {
    const ImU32 color = list->VtxBuffer[i].col;
    strongest = std::max(strongest, (color >> IM_COL32_A_SHIFT) & 0xFFU);
  }
  ImGui::EndDisabled();
  ImGui::End();
  ImGui::Render();
  return strongest;
}

void check_symbol_fade() noexcept {
  const auto faded = static_cast<unsigned>(
      std::lround(ImGui::GetStyle().DisabledAlpha * 255.0F));
  check((symbol_opacity(true) == 255U) && (symbol_opacity(false) == faded),
        "a region turned off fades its symbol buttons as its text");
}

std::string nice(const char *name) {
  char out[64] = {};
  nice_label(name, out, sizeof(out));
  return out;
}

void check_labels() noexcept {
  check(nice("halfExtents") == "Half Extents", "camel case splits");
  check(nice("cast_shadows") == "Cast Shadows", "snake case splits");
  check(nice("HDRColor") == "HDR Color", "an acronym ends before a word");
  check(nice("jumpVY") == "Jump VY", "a trailing acronym stays whole");
  check(nice("speed2D") == "Speed 2D", "a number starts a word");
  check(nice("_hidden") == "Hidden", "a leading underscore is dropped");
  check(nice("direction") == "Direction", "one word is capitalised");
  char small[6] = {};
  nice_label("halfExtents", small, sizeof(small));
  check(std::strcmp(small, "Half ") == 0, "a short buffer is cut, terminated");
}

void check_property_rows() noexcept {
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(420.0F, 400.0F));
  ImGui::Begin("Rows");
  const float left = ImGui::GetCursorScreenPos().x;
  const float right = left + ImGui::GetContentRegionAvail().x;
  float value = 1.0F;
  begin_property("Mass");
  ImGui::InputFloat(kPropertyValueId, &value);
  end_property();
  const ImVec2 labelledMin = ImGui::GetItemRectMin();
  const ImVec2 labelledMax = ImGui::GetItemRectMax();
  begin_property("##bare");
  ImGui::SetNextItemWidth(-FLT_MIN);
  ImGui::InputFloat(kPropertyValueId, &value);
  end_property();
  const ImVec2 bareMin = ImGui::GetItemRectMin();
  ImGui::End();
  ImGui::Render();
  check((labelledMin.x > left + 60.0F) && (labelledMax.x == right),
        "a row's value starts past its label and fills to the row's end");
  check(bareMin.x == left, "a \"##\" row draws only its value");
}

/// Where two rows' values start and where each row starts, in a window
/// `width` wide drawn twice so the second frame lines up behind the first
/// frame's widest label.
struct ColumnFrame final {
  ImVec2 rowStart{};
  ImVec2 shortValue{};
  ImVec2 longValue{};
  ImVec2 longRow{};
  float available = 0.0F;
};

ColumnFrame label_column_frame(float width, const char *longLabel) noexcept {
  ColumnFrame frame{};
  for (int pass = 0; pass < 2; ++pass) {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
    ImGui::SetNextWindowSize(ImVec2(width, 400.0F));
    ImGui::Begin(longLabel);
    frame.rowStart = ImGui::GetCursorScreenPos();
    frame.available = ImGui::GetContentRegionAvail().x;
    float value = 1.0F;
    begin_property("Mass");
    ImGui::InputFloat(kPropertyValueId, &value);
    end_property();
    frame.shortValue = ImGui::GetItemRectMin();
    frame.longRow = ImGui::GetCursorScreenPos();
    begin_property(longLabel);
    ImGui::InputFloat(kPropertyValueId, &value);
    end_property();
    frame.longValue = ImGui::GetItemRectMin();
    ImGui::End();
    ImGui::Render();
  }
  return frame;
}

/// A row's label is never cut short: the window's values line up behind
/// its widest label, and a label wider than half the row goes above its
/// value, as Unity's Inspector stacks a narrow panel's rows.
void check_label_column() noexcept {
  const char *label = "Orthographic Size";
  const float text = ImGui::CalcTextSize(label).x;
  const ColumnFrame wide = label_column_frame(420.0F, label);
  check((wide.shortValue.x == wide.longValue.x) &&
            (wide.longValue.y == wide.longRow.y),
        "a wide window lines its values up beside every label");
  check(wide.longValue.x >= wide.rowStart.x + text,
        "the value column clears the widest label");
  const ColumnFrame narrow = label_column_frame((text * 1.6F) + 40.0F, label);
  check(narrow.longValue.y > narrow.longRow.y,
        "a label wider than half the row sits above its value");
  check((narrow.shortValue.x - narrow.rowStart.x) <=
            (narrow.available * 0.5F) + 1.0F,
        "the shared column never takes more than half the row");
  check((narrow.shortValue.x - narrow.rowStart.x) <
            (narrow.available * 0.5F) - 1.0F,
        "a label that sits above its value leaves the column to the rest");
}

/// What the Inspector's rows for `typeName` at `instance` put in ImGui's
/// log, advanced fields included.
std::string logged_fields(const char *typeName, void *instance) noexcept {
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(420.0F, 700.0F));
  ImGui::Begin("Fields");
  ImGui::LogToBuffer();
  static_cast<void>(
      draw_reflected_component_fields(typeName, instance, true));
  std::string logged = ImGui::GetCurrentContext()->LogBuffer.c_str();
  ImGui::LogFinish();
  ImGui::End();
  ImGui::Render();
  return logged;
}

/// A camera's rows follow its projection, as Unity's Camera shows Field of
/// View only in perspective and Size only in orthographic.
void check_projection_rows() noexcept {
  engine::runtime::ensure_runtime_reflection_registered();
  engine::runtime::CameraComponent camera{};
  const std::string perspective =
      logged_fields("engine::runtime::CameraComponent", &camera);
  check((perspective.find("Field of View") != std::string::npos) &&
            (perspective.find("Orthographic Size") == std::string::npos),
        "a perspective camera shows Field of View, not Orthographic Size");
  camera.projection = 1U;
  const std::string orthographic =
      logged_fields("engine::runtime::CameraComponent", &camera);
  check((orthographic.find("Orthographic Size") != std::string::npos) &&
            (orthographic.find("Field of View") == std::string::npos),
        "an orthographic camera shows Orthographic Size, not Field of View");
  check((perspective.find("Near Plane") != std::string::npos) &&
            (orthographic.find("Near Plane") != std::string::npos),
        "rows tied to no other field show in either projection");
}

/// A value is the number it is: a field's label names no unit, since a
/// scene's scale is the author's to choose.
void check_unitless_labels() noexcept {
  engine::runtime::ensure_runtime_reflection_registered();
  engine::runtime::Transform transform{};
  const std::string transformRows =
      logged_fields("engine::runtime::Transform", &transform);
  check((transformRows.find("Position") != std::string::npos) &&
            (transformRows.find("Rotation") != std::string::npos),
        "the Transform rows are labelled");
  engine::runtime::RigidBody body{};
  const std::string bodyRows =
      logged_fields("engine::runtime::RigidBody", &body);
  check(bodyRows.find("Angular Velocity") != std::string::npos,
        "the Rigid Body rows are labelled");
  const std::string all = transformRows + bodyRows;
  check((all.find("(m)") == std::string::npos) &&
            (all.find("(deg)") == std::string::npos) &&
            (all.find("m/s") == std::string::npos) &&
            (all.find("kg") == std::string::npos),
        "no label names a unit");
}

/// Whether `text` holds each of `parts` in order, from `from` on.
bool in_order(const std::string &text, std::size_t from,
              std::initializer_list<const char *> parts) noexcept {
  std::size_t at = from;
  for (const char *part : parts) {
    at = text.find(part, at);
    if (at == std::string::npos) {
      return false;
    }
    at += std::strlen(part);
  }
  return true;
}

/// A component reads by its letter, not its colour alone: which axis is
/// depth is the project's to choose, and red and green are one colour to
/// many readers.
void check_component_letters() noexcept {
  engine::runtime::Transform transform{};
  const std::string rows =
      logged_fields("engine::runtime::Transform", &transform);
  check(in_order(rows, 0U, {"Position", "X ", "Y ", "Z ", "Rotation", "X ",
                            "Y ", "Z ", "Scale", "X ", "Y ", "Z "}),
        "position, rotation and scale name X, Y and Z");
  engine::runtime::LightComponent light{};
  const std::string lightRows =
      logged_fields("engine::runtime::LightComponent", &light);
  check(in_order(lightRows, lightRows.find("Color"), {"R ", "G ", "B "}),
        "a colour names R, G and B");

  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(420.0F, 400.0F));
  ImGui::Begin("Letters");
  const float right =
      ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  float values[4] = {};
  static_cast<void>(inspector_drag_float3("Offset", values, 0.1F, 0.0F, 0.0F));
  const ImVec2 threeMin = ImGui::GetItemRectMin();
  const ImVec2 threeMax = ImGui::GetItemRectMax();
  static_cast<void>(inspector_drag_floats("Plane", values, 4,
                                          ComponentLetters::Xyzw, DragRange{}));
  const ImVec2 fourMax = ImGui::GetItemRectMax();
  ImGui::End();
  ImGui::Render();
  // Equal segments are cut from the row's width rounded down, so the
  // field ends at most one pixel per segment short of the row's end.
  check((threeMin.x > 60.0F) && (threeMax.x <= right) &&
            (threeMax.x > right - 3.0F) && (fourMax.x <= right) &&
            (fourMax.x > right - 4.0F),
        "a lettered field fills its row's value column");
}

/// A field too narrow for its values stays inside its row and clips them,
/// rather than running past the panel (#1536: four colour channels ran
/// past the default Inspector's card).
void check_narrow_fit() noexcept {
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(120.0F, 400.0F));
  ImGui::Begin("Narrow");
  const float right =
      ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  float values[4] = {};
  static_cast<void>(inspector_drag_floats("Plane", values, 4,
                                          ComponentLetters::Xyzw, DragRange{}));
  const ImVec2 fourMax = ImGui::GetItemRectMax();
  ImGui::End();
  ImGui::Render();
  check(fourMax.x <= right, "a narrow lettered field ends inside its row");
}

/// Where a Position row's field starts in a window `width` wide.
ImVec2 vector_field_origin(float width) noexcept {
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(width, 400.0F));
  ImGui::Begin("Stacking");
  const ImVec2 row = ImGui::GetCursorScreenPos();
  float values[3] = {};
  static_cast<void>(
      inspector_drag_float3("Position", values, 0.1F, 0.0F, 0.0F));
  const ImVec2 field = ImGui::GetItemRectMin();
  ImGui::End();
  ImGui::Render();
  return ImVec2(field.x - row.x, field.y - row.y);
}

/// A field that cannot show its letters and numbers beside its label goes
/// under it, as Unity's Inspector stacks a vector in a narrow panel.
void check_narrow_stacking() noexcept {
  const ImVec2 narrow = vector_field_origin(220.0F);
  const ImVec2 wide = vector_field_origin(640.0F);
  check((narrow.y > 0.0F) && (narrow.x < 30.0F),
        "a narrow row puts its vector under the label");
  check((wide.y == 0.0F) && (wide.x > 60.0F),
        "a wide row keeps its vector beside the label");
}

/// What one frame of a card holding a property row with a switch, and a
/// dashed button under it, saw.
struct CardFrame final {
  float left = 0.0F;
  float right = 0.0F;
  ImVec2 switchMin{};
  ImVec2 switchMax{};
  bool switched = false;
  ImVec2 buttonCenter{};
  bool buttonClicked = false;
};

CardFrame card_frame(bool *value) noexcept {
  CardFrame frame{};
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(420.0F, 400.0F));
  ImGui::Begin("Card");
  frame.left = ImGui::GetCursorScreenPos().x;
  frame.right = frame.left + ImGui::GetContentRegionAvail().x;
  begin_card();
  begin_property("Loop");
  frame.switched = toggle_switch(kPropertyValueId, value);
  end_property();
  frame.switchMin = ImGui::GetItemRectMin();
  frame.switchMax = ImGui::GetItemRectMax();
  end_card();
  frame.buttonClicked = dashed_button("Add Component");
  frame.buttonCenter = item_center();
  ImGui::End();
  ImGui::Render();
  return frame;
}

/// Presses and releases at `at` over the card frame, reporting whether a
/// frame saw the switch flip and the button clicked.
void press_card(ImVec2 at, bool *value, bool *switched,
                bool *clicked) noexcept {
  ImGuiIO &io = ImGui::GetIO();
  io.AddMousePosEvent(at.x, at.y);
  CardFrame frame = card_frame(value);
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  frame = card_frame(value);
  *switched = *switched || frame.switched;
  *clicked = *clicked || frame.buttonClicked;
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  frame = card_frame(value);
  *switched = *switched || frame.switched;
  *clicked = *clicked || frame.buttonClicked;
  io.AddMousePosEvent(-100.0F, -100.0F);
  static_cast<void>(card_frame(value));
}

void check_card_switch_and_button() noexcept {
  bool value = false;
  const CardFrame first = card_frame(&value);
  check((first.switchMax.x < first.right) &&
            (first.switchMax.x > first.right - 20.0F),
        "a card's row ends inside the card, at its inset");
  bool switched = false;
  bool clicked = false;
  press_card(ImVec2((first.switchMin.x + first.switchMax.x) * 0.5F,
                    (first.switchMin.y + first.switchMax.y) * 0.5F),
             &value, &switched, &clicked);
  check(switched && value && !clicked, "a click flips the switch on");
  switched = false;
  press_card(ImVec2((first.switchMin.x + first.switchMax.x) * 0.5F,
                    (first.switchMin.y + first.switchMax.y) * 0.5F),
             &value, &switched, &clicked);
  check(switched && !value, "a second click flips it off");
  switched = false;
  press_card(first.buttonCenter, &value, &switched, &clicked);
  check(clicked && !switched && !value, "the dashed button reports its click");
}

/// One frame of a menu field over three kinds; what it logged, whether a
/// choice changed `*index`, and the field's centre.
struct ComboFrame final {
  std::string text;
  bool changed = false;
  ImVec2 center{};
};

ComboFrame combo_frame(int *index) noexcept {
  static const char *const kKinds[] = {"Point", "Spot", "Area"};
  ComboFrame frame{};
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(420.0F, 400.0F));
  ImGui::Begin("Combo");
  ImGui::LogToBuffer();
  ImGui::SetNextItemWidth(200.0F);
  const ImVec2 at = ImGui::GetCursorScreenPos();
  frame.changed = combo("##kind", index, kKinds, 3);
  frame.center = ImVec2(at.x + 100.0F, at.y + (ImGui::GetFrameHeight() * 0.5F));
  frame.text = GImGui->LogBuffer.c_str();
  ImGui::LogFinish();
  ImGui::End();
  ImGui::Render();
  return frame;
}

/// Clicks at `at` over menu-field frames; true when one reported a change.
bool click_combo(ImVec2 at, int *index) noexcept {
  ImGuiIO &io = ImGui::GetIO();
  bool changed = false;
  io.AddMousePosEvent(at.x, at.y);
  changed = combo_frame(index).changed || changed;
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  changed = combo_frame(index).changed || changed;
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  changed = combo_frame(index).changed || changed;
  return changed;
}

/// The menu field reads its choice, opens its menu on a click and takes
/// a choice from it, as ImGui::Combo does.
void check_combo() noexcept {
  int index = 0;
  const ComboFrame closed = combo_frame(&index);
  check(closed.text.find("Point") != std::string::npos,
        "a menu field reads its choice");
  check(!click_combo(closed.center, &index), "a click opens the menu");
  const ComboFrame open = combo_frame(&index);
  const ImGuiWindow *menu = GImGui->OpenPopupStack.empty()
                                ? nullptr
                                : GImGui->OpenPopupStack.back().Window;
  check((menu != nullptr) && (open.text.find("Area") != std::string::npos),
        "the open menu lists the choices");
  if (menu == nullptr) {
    return;
  }
  const ImGuiStyle &style = ImGui::GetStyle();
  const float row = ImGui::GetTextLineHeight() + style.ItemSpacing.y;
  const ImVec2 third(menu->Pos.x + 40.0F,
                     menu->Pos.y + style.WindowPadding.y + (row * 2.0F) +
                         (ImGui::GetTextLineHeight() * 0.5F));
  check(click_combo(third, &index) && (index == 2),
        "choosing the third sets the index and reports the change");
  ImGui::GetIO().AddMousePosEvent(-100.0F, -100.0F);
  static_cast<void>(combo_frame(&index));
}

/// One frame of a popup holding a symbol row and a plain row; whether the
/// symbol row reported a click, and where it is.
struct MenuFrame final {
  bool chosen = false;
  ImVec2 center{};
  std::string text;
};

MenuFrame menu_frame(bool open) noexcept {
  MenuFrame frame{};
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(420.0F, 400.0F));
  ImGui::Begin("Menu");
  if (open) {
    ImGui::OpenPopup("##probe_menu");
  }
  ImGui::SetNextWindowPos(ImVec2(40.0F, 40.0F));
  if (ImGui::BeginPopup("##probe_menu")) {
    ImGui::LogToBuffer();
    frame.chosen = menu_item(Symbol::Camera, "Camera", "Ctrl+K");
    frame.center = item_center();
    static_cast<void>(ImGui::MenuItem("Paste"));
    frame.text = GImGui->LogBuffer.c_str();
    ImGui::LogFinish();
    ImGui::EndPopup();
  }
  ImGui::End();
  ImGui::Render();
  return frame;
}

/// A symbol row reads as its label and shortcut, and a click on it
/// chooses it, as ImGui::MenuItem does.
void check_menu_item() noexcept {
  const MenuFrame shown = menu_frame(true);
  static_cast<void>(menu_frame(false));
  check((shown.text.find("Camera") != std::string::npos) &&
            (shown.text.find("Ctrl+K") != std::string::npos),
        "a menu row reads as its label and shortcut");
  ImGuiIO &io = ImGui::GetIO();
  io.AddMousePosEvent(shown.center.x, shown.center.y);
  static_cast<void>(menu_frame(false));
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  static_cast<void>(menu_frame(false));
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  const MenuFrame released = menu_frame(false);
  check(released.chosen, "a click on a menu row chooses it");
  io.AddMousePosEvent(-100.0F, -100.0F);
  static_cast<void>(menu_frame(false));
}

void check_component_symbols() noexcept {
  bool everyNamed = true;
  for (std::size_t index = 0; index < kComponentEditTypeCount; ++index) {
    const Symbol symbol =
        component_symbol(static_cast<ComponentEditType>(index));
    const char *name = symbol_name(symbol);
    everyNamed = everyNamed && (name != nullptr) && (std::strlen(name) > 0U);
  }
  check(everyNamed, "every component has a named symbol");
  bool everyAsset = true;
  for (std::size_t index = 0; index < engine::content::kAssetTypeCount;
       ++index) {
    const char *name = symbol_name(
        asset_type_symbol(static_cast<engine::content::AssetTypeTag>(index)));
    everyAsset = everyAsset && (name != nullptr) && (std::strlen(name) > 0U);
  }
  check(everyAsset, "every asset type has a named symbol");
  check(asset_type_symbol(engine::content::AssetTypeTag::Mesh) ==
            component_symbol(ComponentEditType::Mesh),
        "a mesh asset shows the Mesh component's symbol");

  EntityTypeFacts camera{};
  camera.camera = true;
  EntityTypeFacts point{};
  point.pointLight = true;
  EntityTypeFacts spot{};
  spot.spotLight = true;
  EntityTypeFacts mesh{};
  mesh.mesh = true;
  EntityTypeFacts script{};
  script.script = true;
  check(component_symbol(ComponentEditType::Camera) ==
            entity_type_symbol(camera),
        "a Camera section shows the camera entity's symbol");
  check(component_symbol(ComponentEditType::PointLight) ==
            entity_type_symbol(point),
        "a Point Light section shows the point light entity's symbol");
  check(component_symbol(ComponentEditType::SpotLight) ==
            entity_type_symbol(spot),
        "a Spot Light section shows the spot light entity's symbol");
  check(component_symbol(ComponentEditType::Mesh) == entity_type_symbol(mesh),
        "a Mesh section shows the mesh entity's symbol");
  check(component_symbol(ComponentEditType::Script) ==
            entity_type_symbol(script),
        "a Script section shows the scripted entity's symbol");
}

/// The vertices one icon put in the foreground list, on a frame of its own.
std::vector<ImDrawVert> icon_vertices(ImVec2 at, float size) {
  ImGui::NewFrame();
  ImDrawList *list = ImGui::GetForegroundDrawList();
  const int first = list->VtxBuffer.Size;
  draw_app_icon(list, at, size);
  std::vector<ImDrawVert> vertices(list->VtxBuffer.Data + first,
                                   list->VtxBuffer.Data + list->VtxBuffer.Size);
  ImGui::Render();
  return vertices;
}

/// The icon's tile reaches the edges of its square, taken to whole pixels,
/// plus the half pixel ImGui softens an edge over, and nothing leaves it;
/// and another accent leaves its colours as they were.
void check_app_icon() {
  const std::vector<ImDrawVert> iris =
      icon_vertices(ImVec2(10.3F, 20.6F), 23.8F);
  ImVec2 min(FLT_MAX, FLT_MAX);
  ImVec2 max(-FLT_MAX, -FLT_MAX);
  for (const ImDrawVert &vertex : iris) {
    min = ImMin(min, vertex.pos);
    max = ImMax(max, vertex.pos);
  }
  // The corners' arcs come from ImGui's table of sines, which leaves their
  // ends under a ten-thousandth of a pixel short of the square's edge.
  const auto on = [](float value, float edge) noexcept {
    return std::fabs(value - edge) < 1.0e-4F;
  };
  check(on(min.x, 9.5F) && on(min.y, 20.5F) && on(max.x, 34.5F) &&
            on(max.y, 45.5F),
        "the icon fills its square on whole pixels and stays in it");
  static_cast<void>(engine::core::cvar_set_string("editor.accent", "ember"));
  paint_editor_theme();
  const std::vector<ImDrawVert> ember =
      icon_vertices(ImVec2(10.3F, 20.6F), 23.8F);
  static_cast<void>(engine::core::cvar_set_string("editor.accent", "iris"));
  paint_editor_theme();
  bool same = !iris.empty() && (iris.size() == ember.size());
  for (std::size_t i = 0U; same && (i < iris.size()); ++i) {
    same = iris[i].col == ember[i].col;
  }
  check(same, "the icon keeps its colours whatever the accent");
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
  io.DisplaySize = ImVec2(1280.0F, 720.0F);
  io.DeltaTime = 1.0F / 60.0F;
  io.IniFilename = nullptr;
  io.ConfigInputTrickleEventQueue = false;
  unsigned char *pixels = nullptr;
  int width = 0;
  int height = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  register_editor_theme();
  paint_editor_theme();

  check_controls();
  check_symbol_fade();
  check_labels();
  check_property_rows();
  check_label_column();
  check_projection_rows();
  check_unitless_labels();
  check_component_letters();
  check_narrow_fit();
  check_narrow_stacking();
  check_card_switch_and_button();
  check_component_symbols();
  check_combo();
  check_menu_item();
  check_app_icon();

  ImGui::DestroyContext();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_facet_controls");
}
