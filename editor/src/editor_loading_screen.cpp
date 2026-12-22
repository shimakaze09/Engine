// Draws the splash a project opens behind as a whole ImGui frame of its
// own and presents it, so a stage of opening a project is on screen while
// the next one runs, and ends it once the editor's first frames are drawn.

#include "editor_loading_screen.h"

#include "imgui.h"
#include "imgui_impl_bgfx.h"

#include <algorithm>
#include <cfloat>
#include <iterator>

#include "editor_facet_controls.h"
#include "editor_fonts.h"
#include "editor_preference_store.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "engine/core/app_icon.h"
#include "engine/core/engine_version.h"
#include "engine/core/platform.h"
#include "engine/engine_config.h"
#include "engine/renderer/render_device.h"

namespace engine::editor {

namespace {

/// The splash's margin, the engine's icon and the bar along the bottom
/// edge, in points.
constexpr float kMargin = 32.0F;
constexpr float kIconSide = 44.0F;
constexpr float kBarHeight = 4.0F;
/// The sizes of its text, in points: the project's name, the engine's,
/// and the stage and version.
constexpr float kProjectSize = 30.0F;
constexpr float kEngineSize = 17.0F;
constexpr float kTextSize = 14.0F;
/// The icon's letter behind the text: its square's corner and side in
/// points, and how much of the accent its brightest face takes. Its arms
/// run off the right edge and the text stays left of its upright.
constexpr float kMarkX = 262.0F;
constexpr float kMarkY = -46.0F;
constexpr float kMarkSide = 440.0F;
constexpr float kMarkOpacity = 0.2F;

/// The splash being drawn: the window, `scale` pixels to a point, so its
/// layout is the same picture at every display scale.
struct SplashCanvas final {
  ImDrawList *draw = nullptr;
  ImVec2 size{};
  float scale = 1.0F;

  [[nodiscard]] float px(float points) const noexcept { return points * scale; }
};

/// The title face, or the body's where it did not load.
ImFont *title_font() noexcept {
  ImFont *font = editor_title_font();
  return (font != nullptr) ? font : ImGui::GetFont();
}

/// Draws `text` at `points` with its top left at (`x`, `y`) points, cut
/// with an ellipsis where it would run past the splash's margin.
void draw_text(const SplashCanvas &canvas, ImFont *font, float points,
               ImVec2 at, ThemeColor color, const char *text) noexcept {
  const float fontSize = canvas.px(points);
  const ImVec2 min(canvas.px(at.x), canvas.px(at.y));
  const float room = canvas.size.x - canvas.px(kMargin) - min.x;
  const ImU32 ink = theme_color_u32(color);
  const float whole = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0F, text).x;
  if (whole <= room) {
    canvas.draw->AddText(font, fontSize, min, ink, text);
    return;
  }
  constexpr const char *kEllipsis = "...";
  const float ellipsis =
      font->CalcTextSizeA(fontSize, FLT_MAX, 0.0F, kEllipsis).x;
  const char *end = text;
  const float kept =
      font->CalcTextSizeA(fontSize, room - ellipsis, 0.0F, text, nullptr, &end)
          .x;
  canvas.draw->AddText(font, fontSize, min, ink, text, end);
  canvas.draw->AddText(font, fontSize, ImVec2(min.x + kept, min.y), ink,
                       kEllipsis);
}

/// The icon's letter, large and faint in the accent, each face as bright
/// against the others as the icon has it.
void draw_mark(const SplashCanvas &canvas) noexcept {
  const ThemeColor accent = current_accent_colors().base;
  constexpr ThemeColor kRgb = 0xFFFFFF00U;
  const float side = canvas.px(kMarkSide);
  const ImVec2 corner(canvas.px(kMarkX), canvas.px(kMarkY));
  float faintest = 1.0F;
  for (const core::AppIconFacet &facet : core::kAppIconFacets) {
    faintest = std::min(faintest, facet.white);
  }
  // Neighbouring faces meet exactly, so an edge softened on both would
  // show the canvas between them.
  const ImDrawListFlags flags = canvas.draw->Flags;
  canvas.draw->Flags &= ~ImDrawListFlags_AntiAliasedFill;
  for (const core::AppIconFacet &facet : core::kAppIconFacets) {
    ImVec2 points[std::size(facet.points)];
    for (int i = 0; i < facet.pointCount; ++i) {
      points[i] = ImVec2(corner.x + (facet.points[i].x * side),
                         corner.y + (facet.points[i].y * side));
    }
    const float light = (facet.white - faintest) / (1.0F - faintest);
    const float opacity = kMarkOpacity * (0.3F + (0.7F * light));
    const auto alpha = static_cast<ThemeColor>(opacity * 255.0F);
    canvas.draw->AddConvexPolyFilled(points, facet.pointCount,
                                     theme_color_u32((accent & kRgb) | alpha));
  }
  canvas.draw->Flags = flags;
}

/// The splash over `draw`: the icon with the engine's name and version, the
/// project's name over `stage`, the icon's letter behind them, and the bar
/// at `fraction` along the bottom edge, all inside a hairline.
void draw_splash(ImDrawList *draw, const char *stage,
                 float fraction) noexcept {
  const ThemeTokens &tokens = current_theme_tokens();
  SplashCanvas canvas{};
  canvas.draw = draw;
  canvas.size = ImGui::GetIO().DisplaySize;
  canvas.scale = canvas.size.x / static_cast<float>(kSplashWidth);
  const ImVec2 size = canvas.size;
  draw->AddRectFilled(ImVec2(0.0F, 0.0F), size, theme_color_u32(tokens.canvas));
  draw_mark(canvas);

  draw_app_icon(draw, ImVec2(canvas.px(kMargin), canvas.px(kMargin)),
                canvas.px(kIconSide));
  constexpr float kNameX = kMargin + kIconSide + 14.0F;
  draw_text(canvas, title_font(), kEngineSize, ImVec2(kNameX, kMargin + 3.0F),
            tokens.text, "Engine");
  draw_text(canvas, ImGui::GetFont(), kTextSize,
            ImVec2(kNameX, kMargin + 25.0F), tokens.textTertiary,
            core::engine_version_string());

  constexpr float kStageY =
      static_cast<float>(kSplashHeight) - kMargin - kBarHeight - kTextSize;
  draw_text(canvas, title_font(), kProjectSize,
            ImVec2(kMargin, kStageY - kProjectSize - 12.0F), tokens.text,
            editor_session().projectName);
  draw_text(canvas, ImGui::GetFont(), kTextSize, ImVec2(kMargin, kStageY),
            tokens.textSecondary, stage);

  const float barTop = size.y - canvas.px(kBarHeight);
  draw->AddRectFilled(ImVec2(0.0F, barTop), size,
                      theme_color_u32(tokens.track));
  draw->AddRectFilled(ImVec2(0.0F, barTop),
                      ImVec2(size.x * std::clamp(fraction, 0.0F, 1.0F), size.y),
                      theme_color_u32(current_accent_colors().base));
  draw->AddRect(ImVec2(0.0F, 0.0F), size,
                theme_color_u32(tokens.hairlineStrong), 0.0F, ImDrawFlags_None,
                1.0F);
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
