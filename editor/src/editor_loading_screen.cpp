// Draws the splash a project opens behind as a whole ImGui frame of its
// own and presents it, so a stage of opening a project is on screen while
// the next one runs, and ends it once the editor's first frames are drawn.

#include "editor_loading_screen.h"

#include "imgui.h"
#include "imgui_impl_bgfx.h"

#include <algorithm>

#include "editor_preferences.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "engine/core/platform.h"
#include "engine/engine_config.h"
#include "engine/renderer/render_device.h"

namespace engine::editor {

namespace {

/// The splash's margin and its bar's height, in points.
constexpr float kMargin = 28.0F;
constexpr float kBarHeight = 4.0F;
/// The project name's size against the body text's.
constexpr float kTitleScale = 2.0F;

/// Draws `text` at `fontSize` with its top-left at `at`; returns its size.
ImVec2 draw_text(ImDrawList *draw, float fontSize, ImVec2 at, ImU32 colour,
                 const char *text) noexcept {
  ImFont *font = ImGui::GetFont();
  draw->AddText(font, fontSize, at, colour, text);
  return font->CalcTextSizeA(fontSize, 1.0e9F, 0.0F, text, nullptr, nullptr);
}

/// The splash over `draw`: the window filled with the canvas inside a
/// hairline, the editor's name, the project's name, and along the bottom
/// the bar at `fraction` with `stage` under it.
void draw_splash(ImDrawList *draw, const char *stage,
                 float fraction) noexcept {
  const ThemeTokens &tokens = current_theme_tokens();
  const ImVec2 display = ImGui::GetIO().DisplaySize;
  draw->AddRectFilled(ImVec2(0.0F, 0.0F), display,
                      theme_color_u32(tokens.canvas));
  draw->AddRect(ImVec2(0.5F, 0.5F),
                ImVec2(display.x - 0.5F, display.y - 0.5F),
                theme_color_u32(tokens.hairlineStrong));

  const float fontSize = ImGui::GetFontSize();
  draw_text(draw, fontSize, ImVec2(kMargin, kMargin),
            theme_color_u32(tokens.textTertiary), "Engine Editor");
  draw_text(draw, fontSize * kTitleScale,
            ImVec2(kMargin, (display.y * 0.5F) - fontSize * kTitleScale),
            theme_color_u32(tokens.text), editor_session().projectName);

  const float barTop = display.y - kMargin - (fontSize * 2.0F);
  const float width = display.x - (kMargin * 2.0F);
  const float filled = width * std::clamp(fraction, 0.0F, 1.0F);
  draw->AddRectFilled(ImVec2(kMargin, barTop),
                      ImVec2(kMargin + width, barTop + kBarHeight),
                      theme_color_u32(tokens.track), kBarHeight * 0.5F);
  draw->AddRectFilled(
      ImVec2(kMargin, barTop), ImVec2(kMargin + filled, barTop + kBarHeight),
      theme_color_u32(current_accent_colors().base), kBarHeight * 0.5F);
  draw_text(draw, fontSize,
            ImVec2(kMargin, barTop + kBarHeight + (fontSize * 0.6F)),
            theme_color_u32(tokens.textSecondary), stage);
}

} // namespace

void open_editor_window() noexcept {
  if (!has_open_project() ||
      !core::platform_begin_splash(kSplashWidth, kSplashHeight)) {
    apply_stored_window_geometry();
  }
}

bool loading_screen_shown() noexcept {
  return editor_session().initialized && core::platform_splash_shown();
}

void present_loading_frame(runtime::LoadingStage stage) noexcept {
  draw_splash(ImGui::GetBackgroundDrawList(),
              runtime::loading_stage_text(stage),
              runtime::loading_stage_fraction(stage));
  ImGui::Render();
  ImGui_ImplBgfx_RenderDrawData(ImGui::GetDrawData());
  renderer::present_render_device();
  core::platform_note_frame_presented();
  editor_session().loadingStage = stage;
  editor_session().loadingOverlayFrames = kLoadingOverlayFrames;
}

void draw_loading_overlay() noexcept {
  EditorSession &session = editor_session();
  if ((session.loadingOverlayFrames == 0U) || !core::platform_splash_shown()) {
    return;
  }
  // The bar fills the rest of the way over the owed frames, reaching full
  // on the last, which stays on screen while the next frame is drawn.
  const float start = runtime::loading_stage_fraction(session.loadingStage);
  const unsigned total = kLoadingOverlayFrames;
  const unsigned owed = session.loadingOverlayFrames;
  const float drawn =
      static_cast<float>(total + 1U - owed) / static_cast<float>(total);
  --session.loadingOverlayFrames;
  draw_splash(ImGui::GetForegroundDrawList(),
              runtime::loading_stage_text(session.loadingStage),
              start + ((1.0F - start) * drawn));
}

void end_splash_when_loaded() noexcept {
  if ((editor_session().loadingOverlayFrames != 0U) ||
      !core::platform_splash_shown()) {
    return;
  }
  core::platform_end_splash();
  apply_stored_window_geometry();
}

} // namespace engine::editor
