// Verifies Facet's shared controls (editor/src/editor_facet_controls.h) on
// headless ImGui frames: a symbol button reports a click only while it is
// enabled; a section header starts in its default state, opens and closes
// on a click, keeps that state per label, and still toggles with a label
// too long to pad; a property row puts its label in the left column and
// its value from there to the row's end, and a "##" row only the value;
// a field name reads as a label; and every component the Inspector can
// show and every asset type the Assets panel lists has a symbol, a
// component's the same one an entity with only that component shows.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <cfloat>
#include <cstddef>
#include <cstring>
#include <string>

#include "../test_harness.h"
#include "editor_component_registry.h"
#include "editor_entity_symbol.h"
#include "editor_facet_controls.h"
#include "editor_symbols.h"
#include "editor_theme.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"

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
  // Longer than the header's padded label holds, so it is shown unpadded.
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
  check_labels();
  check_property_rows();
  check_component_symbols();

  ImGui::DestroyContext();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_facet_controls");
}
