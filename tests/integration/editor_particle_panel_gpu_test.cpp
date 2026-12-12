// Verifies on a real render device that the Particle System Editor panel
// draws, preview and all, through the editor's own fonts, theme and ImGui
// renderer.
//
// A Particle System of one large, pure red, still particle is written into
// the asset directory before bootstrap. While no asset is open the panel
// draws nothing, so no red reaches the frame; once the asset is opened
// through open_particle_editor, the panel draws its fields and its preview
// steps the asset and draws the particle, so a patch of strong red
// appears, inside the panel's window. Every section is drawn on the way.

#include "../gpu_scene_fixture.h"

#include "editor_fonts.h"
#include "editor_panels_particle.h"
#include "editor_particle_edit.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "imgui_impl_bgfx.h"

#include <imgui.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

namespace {

using engine::tests::CapturedFrame;

constexpr const char *kFolder = "assets/particle_panel_gpu_test";
constexpr const char *kPath = "assets/particle_panel_gpu_test/dot.particles";
constexpr const char *kGuid = "7dce0a5b-9f1a-4c2b-8d3e-0f1a2b3c4d5e";
/// Presents before a capture is requested, so the panel has laid out.
constexpr int kSettlePresents = 8;
/// Presents a capture may take to arrive.
constexpr int kMaxCapturePresents = 16;
/// The panel's corner and size, in pixels.
constexpr float kPanelX = 16.0F;
constexpr float kPanelY = 16.0F;
constexpr float kPanelWidth = 420.0F;
constexpr float kPanelHeight = 600.0F;
/// A pixel counts as the particle's when red clears this and green and
/// blue stay under kOtherMax: the theme has no such red anywhere.
constexpr std::uint8_t kRedMin = 180U;
constexpr std::uint8_t kOtherMax = 60U;
/// The dot is at least 40 pixels across at the preview's framing; a
/// tenth of its area is plenty and no stray pixel comes close.
constexpr std::uint32_t kMinRedPixels = 120U;

bool write_text(const std::string &path, const std::string &text) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << text;
  file.close();
  return !file.fail();
}

bool write_project_files() {
  std::error_code ec{};
  std::filesystem::create_directories(kFolder, ec);
  return !ec &&
         write_text(std::string(kPath) + ".meta",
                    std::string("{\"schemaVersion\": 1, \"guid\": \"") + kGuid +
                        "\"}\n") &&
         write_text(kPath,
                    "{\"version\": 1, \"maxParticles\": 1, \"rate\": 0, "
                    "\"duration\": 1, \"looping\": false, \"bursts\": "
                    "[{\"time\": 0, \"count\": 1}], \"shape\": \"point\", "
                    "\"lifetime\": [1000, 1000], \"speed\": [0, 0], "
                    "\"size\": [0.6, 0.6], \"colorOverLife\": [{\"t\": 0, "
                    "\"color\": [1, 0, 0, 1]}, {\"t\": 1, \"color\": "
                    "[1, 0, 0, 1]}]}");
}

void remove_project_files() {
  std::error_code ec{};
  std::filesystem::remove_all(kFolder, ec);
}

void present_panel() noexcept {
  int width = 0;
  int height = 0;
  engine::core::render_drawable_size(&width, &height);
  ImGuiIO &io = ImGui::GetIO();
  io.DisplaySize =
      ImVec2(static_cast<float>(width), static_cast<float>(height));
  io.DeltaTime = 1.0F / 60.0F;
  ImGui::NewFrame();
  // A black backdrop: the frame is drawn, and read, whether or not the
  // panel draws anything.
  ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0.0F, 0.0F),
                                                io.DisplaySize,
                                                IM_COL32(0, 0, 0, 255));
  ImGui::SetNextWindowPos(ImVec2(kPanelX, kPanelY), ImGuiCond_Always);
  ImGui::SetNextWindowSize(ImVec2(kPanelWidth, kPanelHeight),
                           ImGuiCond_Always);
  engine::editor::draw_particle_editor_panel();
  ImGui::Render();
  ImGui_ImplBgfx_RenderDrawData(ImGui::GetDrawData());
  engine::renderer::present_render_device();
}

bool capture_panel(const char *path, CapturedFrame *out) noexcept {
  for (int present = 0; present < kSettlePresents; ++present) {
    present_panel();
  }
  std::error_code ec{};
  std::filesystem::remove(path, ec);
  if (!engine::renderer::render_device_bgfx_request_screenshot(path)) {
    return false;
  }
  for (int present = 0; present < kMaxCapturePresents; ++present) {
    present_panel();
    if (std::filesystem::exists(path, ec) &&
        engine::tests::load_captured_tga(path, out)) {
      return true;
    }
  }
  return false;
}

/// Pixels of the particle's red: in the panel's window when `inPanel`,
/// anywhere else otherwise.
std::uint32_t red_pixels(const CapturedFrame &frame, bool inPanel) noexcept {
  std::uint32_t count = 0U;
  for (std::uint32_t y = 0U; y < frame.height; ++y) {
    for (std::uint32_t x = 0U; x < frame.width; ++x) {
      const auto fx = static_cast<float>(x);
      const auto fy = static_cast<float>(y);
      const bool panel = (fx >= kPanelX) && (fx < kPanelX + kPanelWidth) &&
                         (fy >= kPanelY) && (fy < kPanelY + kPanelHeight);
      count += ((panel == inPanel) && (frame.channel(x, y, 2U) >= kRedMin) &&
                (frame.channel(x, y, 1U) <= kOtherMax) &&
                (frame.channel(x, y, 0U) <= kOtherMax))
                   ? 1U
                   : 0U;
    }
  }
  return count;
}

int check(const CapturedFrame &closed, const CapturedFrame &open) noexcept {
  const std::uint32_t before =
      red_pixels(closed, true) + red_pixels(closed, false);
  const std::uint32_t inside = red_pixels(open, true);
  const std::uint32_t outside = red_pixels(open, false);
  std::printf("editor_particle_panel_gpu_test: red pixels closed %u, open "
              "in the panel %u, outside it %u\n",
              before, inside, outside);
  if (before != 0U) {
    std::fprintf(stderr, "FAIL: the closed panel drew something red\n");
    return 12;
  }
  if (inside < kMinRedPixels) {
    std::fprintf(stderr, "FAIL: the preview did not draw the particle\n");
    return 13;
  }
  if (outside != 0U) {
    std::fprintf(stderr, "FAIL: the preview drew outside the panel\n");
    return 14;
  }
  return 0;
}

int run(engine::EnginePipeline &, engine::runtime::World &) noexcept {
  ImGui::CreateContext();
  static_cast<void>(
      engine::editor::load_editor_fonts(ImGui::GetIO().Fonts, 15.0F, ""));
  engine::editor::apply_theme_metrics(ImGui::GetStyle());
  engine::editor::apply_theme_colors(ImGui::GetStyle(),
                                     engine::editor::EditorTheme::Dark,
                                     engine::editor::EditorAccent::Iris);
  if (!ImGui_ImplBgfx_Init()) {
    ImGui::DestroyContext();
    return 10;
  }
  engine::editor::ParticleEditorState &state =
      engine::editor::editor_session().particleEditor;
  CapturedFrame closed{};
  CapturedFrame open{};
  const bool closedCaptured =
      capture_panel("particle_panel_closed.tga", &closed);
  engine::editor::open_particle_editor(state, kPath);
  const bool loaded = state.open && state.found;
  const bool openCaptured =
      loaded && capture_panel("particle_panel_open.tga", &open);
  engine::editor::reset_particle_editor(state);
  ImGui_ImplBgfx_Shutdown();
  ImGui::DestroyContext();
  if (!loaded) {
    std::fprintf(stderr, "FAIL: the Particle System did not open\n");
    return 11;
  }
  if (!closedCaptured || !openCaptured) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  return check(closed, open);
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root() || !write_project_files()) {
    std::fprintf(stderr, "FAIL: could not write the test Particle System\n");
    remove_project_files();
    return 1;
  }
  const int result = engine::tests::run_gpu_scene_test(
      "editor_particle_panel_gpu_test", &run);
  remove_project_files();
  return result;
}
