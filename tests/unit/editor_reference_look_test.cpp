// Verifies how a reference field reads (editor_reference_pickers.h) on a
// headless ImGui frame: an empty path field reads "None", a path that no
// longer resolves reads "Missing" with its warning under it, and neither
// shows the "<none>" or "<missing>" placeholders the combo used to.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <cstdio>
#include <string>

#include "../test_harness.h"
#include "editor_reference_pickers.h"
#include "editor_theme.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"

namespace {

engine::tests::TestContext g_tests;

/// One frame of a path field holding `path`; its text, as ImGui's log
/// reads it.
std::string field_text(const char *path) noexcept {
  char buffer[128] = {};
  std::snprintf(buffer, sizeof(buffer), "%s", path);
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(420.0F, 200.0F));
  ImGui::Begin("Fields");
  ImGui::LogToBuffer();
  static_cast<void>(engine::editor::draw_path_reference_picker(
      "Script", buffer, sizeof(buffer), ".lua"));
  const std::string text = GImGui->LogBuffer.c_str();
  ImGui::LogFinish();
  ImGui::End();
  ImGui::Render();
  return text;
}

void check_reads() noexcept {
  const std::string empty = field_text("");
  g_tests.check((empty.find("None") != std::string::npos) &&
                    (empty.find("<none>") == std::string::npos),
                "an empty field reads None");
  const std::string gone = field_text("assets/scripts/gone.lua");
  g_tests.check((gone.find("Missing") != std::string::npos) &&
                    (gone.find("<missing>") == std::string::npos) &&
                    (gone.find("gone.lua") != std::string::npos),
                "a path that does not resolve reads Missing and names it");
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
  unsigned char *pixels = nullptr;
  int width = 0;
  int height = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  engine::editor::register_editor_theme();
  engine::editor::paint_editor_theme();
  check_reads();
  ImGui::DestroyContext();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_reference_look");
}
