// Draws the loading screen as a whole ImGui frame of its own and presents
// it, so a stage of opening a project is on screen while the next one
// runs.

#include "editor_loading_screen.h"

#include "imgui.h"
#include "imgui_impl_bgfx.h"

#include <algorithm>

#include "editor_session.h"
#include "editor_theme.h"
#include "engine/core/platform.h"
#include "engine/engine_config.h"
#include "engine/renderer/render_device.h"

namespace engine::editor {

namespace {

/// The progress bar's longest width and its height, in points.
constexpr float kBarWidth = 360.0F;
constexpr float kBarHeight = 4.0F;
/// The name's size against the body text's.
constexpr float kTitleScale = 1.6F;

/// Draws `text` centred on `centreX` with its top at `top`.
void draw_centred(ImDrawList *draw, float fontSize, float centreX, float top,
                  ImU32 colour, const char *text) noexcept {
  ImFont *font = ImGui::GetFont();
  const ImVec2 size =
      font->CalcTextSizeA(fontSize, 1.0e9F, 0.0F, text, nullptr, nullptr);
  draw->AddText(font, fontSize, ImVec2(centreX - (size.x * 0.5F), top), colour,
                text);
}

/// The screen over `draw`: the window filled with the canvas, the
/// project's name above the bar at `fraction` and `stage` below it.
void draw_loading_screen(ImDrawList *draw, const char *stage,
                         float fraction) noexcept {
  const ThemeTokens &tokens = current_theme_tokens();
  const ImVec2 display = ImGui::GetIO().DisplaySize;
  draw->AddRectFilled(ImVec2(0.0F, 0.0F), display,
                      theme_color_u32(tokens.canvas));

  const float fontSize = ImGui::GetFontSize();
  const float centreX = display.x * 0.5F;
  const float barTop = display.y * 0.5F;
  draw_centred(draw, fontSize * kTitleScale, centreX,
               barTop - (fontSize * (kTitleScale + 1.5F)),
               theme_color_u32(tokens.text), editor_session().projectName);

  const float width = std::min(kBarWidth, display.x * 0.6F);
  const float left = centreX - (width * 0.5F);
  const float filled = width * std::clamp(fraction, 0.0F, 1.0F);
  draw->AddRectFilled(ImVec2(left, barTop),
                      ImVec2(left + width, barTop + kBarHeight),
                      theme_color_u32(tokens.track), kBarHeight * 0.5F);
  draw->AddRectFilled(
      ImVec2(left, barTop), ImVec2(left + filled, barTop + kBarHeight),
      theme_color_u32(current_accent_colors().base), kBarHeight * 0.5F);
  draw_centred(draw, fontSize, centreX, barTop + kBarHeight + fontSize,
               theme_color_u32(tokens.textSecondary), stage);
}

} // namespace

bool loading_screen_shown() noexcept {
  return editor_session().initialized && has_open_project();
}

void present_loading_frame(runtime::LoadingStage stage) noexcept {
  draw_loading_screen(ImGui::GetBackgroundDrawList(),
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
  if (session.loadingOverlayFrames == 0U) {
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
  draw_loading_screen(ImGui::GetForegroundDrawList(),
                      runtime::loading_stage_text(session.loadingStage),
                      start + ((1.0F - start) * drawn));
}

} // namespace engine::editor
