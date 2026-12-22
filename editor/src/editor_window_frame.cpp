// Implements the editor's own window frame declared in
// editor_window_frame.h: the preference and its stored line, the caption
// layout gathered as the top bar draws, and the caption buttons.

#include "editor_window_frame.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include "editor_facet_controls.h"
#include "editor_facet_properties.h"
#include "editor_session.h"
#include "editor_symbols.h"
#include "editor_theme.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include <cstring>

namespace engine::editor {

namespace {

constexpr const char *kCustomFrameCvar = "editor.custom_frame";
constexpr const char *kSectionType = "EngineWindowFrame";
constexpr const char *kFrameKey = "Frame=";

/// macOS's own title bar carries the traffic lights, full screen and the
/// window's tabs, and the Mac's apps keep it; Windows' and Linux's frames
/// are the ones the editor replaces.
#if defined(__APPLE__)
constexpr bool kCustomFrameDefault = false;
#else
constexpr bool kCustomFrameDefault = true;
#endif

/// A caption button's width at a UI scale of 1: Windows 10's own.
constexpr float kControlWidth = 46.0F;

/// The frame the window has, and the preference that was last refused, so
/// a refusal is logged once rather than every frame.
bool g_custom = false;
bool g_refused = false;

/// This frame's caption, in screen coordinates until it is published.
core::WindowFrameLayout g_caption{};
bool g_captionOpen = false;

void *read_open(ImGuiContext *, ImGuiSettingsHandler *,
                const char *name) noexcept {
  return (std::strcmp(name, "Editor") == 0) ? static_cast<void *>(&g_caption)
                                            : nullptr;
}

void read_line(ImGuiContext *, ImGuiSettingsHandler *, void *,
               const char *line) noexcept {
  const std::size_t keyLength = std::strlen(kFrameKey);
  if (std::strncmp(line, kFrameKey, keyLength) != 0) {
    return;
  }
  const char *value = line + keyLength;
  if ((std::strcmp(value, "Facet") == 0) ||
      (std::strcmp(value, "System") == 0)) {
    static_cast<void>(core::cvar_set_bool(kCustomFrameCvar,
                                          std::strcmp(value, "Facet") == 0));
    return;
  }
  core::log_message(core::LogLevel::Warning, "editor",
                    "stored Frame is neither Facet nor System; ignored");
}

void write_all(ImGuiContext *, ImGuiSettingsHandler *handler,
               ImGuiTextBuffer *buffer) noexcept {
  buffer->appendf("[%s][Editor]\n", handler->TypeName);
  buffer->appendf("%s%s\n\n", kFrameKey,
                  core::cvar_get_bool(kCustomFrameCvar, kCustomFrameDefault)
                      ? "Facet"
                      : "System");
}

/// A screen rectangle in the window's client coordinates.
core::WindowRect window_rect(ImVec2 min, ImVec2 max) noexcept {
  const ImVec2 origin = ImGui::GetMainViewport()->Pos;
  return core::WindowRect{min.x - origin.x, min.y - origin.y, max.x - min.x,
                          max.y - min.y};
}

/// One caption button: the full bar height, filled on hover, and for
/// close filled in the danger colour with the glyph turned white, as every
/// desktop's close button warns. `os` is the hover and press the OS
/// reports for a button it tracks itself; the glyph fades while the window
/// is not the active one, as a native title bar's does.
bool caption_button(const char *id, Symbol symbol, ImVec2 min, float height,
                    bool danger, core::CaptionButtonState os) noexcept {
  const float width = editor_px(kControlWidth);
  ImGui::SetCursorScreenPos(min);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(width, height));
  const bool hovered = ImGui::IsItemHovered() || os.hovered;
  const bool held = ImGui::IsItemActive() || os.pressed;
  const ThemeTokens &tokens = current_theme_tokens();
  ImDrawList *list = ImGui::GetWindowDrawList();
  const ImVec2 max(min.x + width, min.y + height);
  ImU32 ink = theme_color_u32(core::platform_window_focused()
                                  ? tokens.icon
                                  : tokens.textTertiary);
  if (hovered || held) {
    if (danger) {
      list->AddRectFilled(min, max, theme_color_u32(tokens.danger));
      ink = IM_COL32_WHITE;
    } else {
      list->AddRectFilled(
          min, max, theme_color_u32(held ? tokens.segmentOn : tokens.hover));
    }
  }
  const float glyph = editor_px(14.0F);
  draw_symbol(list, symbol,
              ImVec2(min.x + ((width - glyph) * 0.5F),
                     min.y + ((height - glyph) * 0.5F)),
              glyph, ink);
  return clicked;
}

/// Minimize, maximize or restore, and close, ending at the bar's right
/// edge.
void draw_caption_buttons() noexcept {
  const ImVec2 barMin = ImGui::GetWindowPos();
  const float height = ImGui::GetWindowHeight();
  const float width = editor_px(kControlWidth);
  const float right = barMin.x + ImGui::GetWindowWidth();
  const ImVec2 first(right - (width * 3.0F), barMin.y);
  ImGui::PushID("##window_controls");
  if (caption_button("##minimize", Symbol::Minimize, first, height, false,
                     {})) {
    static_cast<void>(
        core::platform_window_command(core::WindowCommand::Minimize));
  }
  const bool maximized = core::platform_window_maximized();
  const ImVec2 maximize(first.x + width, first.y);
  if (caption_button("##maximize",
                     maximized ? Symbol::Restore : Symbol::Maximize, maximize,
                     height, false, core::platform_window_maximize_button())) {
    static_cast<void>(
        core::platform_window_command(core::WindowCommand::ToggleMaximize));
  }
  // Named to the OS, which on Windows 11 shows its snap layouts there.
  g_caption.maximizeButton = window_rect(
      maximize, ImVec2(maximize.x + width, maximize.y + height));
  if (caption_button("##close", Symbol::Close,
                     ImVec2(first.x + (width * 2.0F), first.y), height, true,
                     {})) {
    static_cast<void>(
        core::platform_window_command(core::WindowCommand::Close));
  }
  ImGui::PopID();
  caption_control(first.x, barMin.y, right, barMin.y + height);
}

} // namespace

void register_window_frame() noexcept {
  static_cast<void>(core::cvar_register_bool(
      kCustomFrameCvar, kCustomFrameDefault,
      "Draw the editor window's title bar and border in Facet (1) or leave "
      "them to the system (0). Applies on the next frame; Edit > "
      "Preferences sets it"));
  if ((ImGui::GetCurrentContext() == nullptr) ||
      (ImGui::FindSettingsHandler(kSectionType) != nullptr)) {
    return;
  }
  ImGuiSettingsHandler handler{};
  handler.TypeName = kSectionType;
  handler.TypeHash = ImHashStr(kSectionType);
  handler.ReadOpenFn = &read_open;
  handler.ReadLineFn = &read_line;
  handler.WriteAllFn = &write_all;
  ImGui::AddSettingsHandler(&handler);
}

void sync_window_frame() noexcept {
  const bool wanted =
      core::cvar_get_bool(kCustomFrameCvar, kCustomFrameDefault);
  if (!wanted) {
    g_refused = false;
  }
  if ((wanted == core::platform_custom_frame()) || (wanted && g_refused)) {
    g_custom = core::platform_custom_frame();
    return;
  }
  if (!core::platform_set_custom_frame(wanted) && wanted) {
    g_refused = true;
    core::log_message(core::LogLevel::Info, "editor",
                      "the system keeps the window's frame");
  }
  g_custom = core::platform_custom_frame();
}

bool window_frame_custom() noexcept { return g_custom; }

float window_controls_width() noexcept {
  return g_custom ? (editor_px(kControlWidth) * 3.0F) : 0.0F;
}

void begin_caption() noexcept {
  g_caption = core::WindowFrameLayout{};
  g_captionOpen = true;
  const ImVec2 min = ImGui::GetWindowPos();
  const ImVec2 max(min.x + ImGui::GetWindowWidth(),
                   min.y + ImGui::GetWindowHeight());
  g_caption.caption = window_rect(min, max);
}

void caption_control_item() noexcept {
  const ImVec2 min = ImGui::GetItemRectMin();
  const ImVec2 max = ImGui::GetItemRectMax();
  caption_control(min.x, min.y, max.x, max.y);
}

void caption_control(float minX, float minY, float maxX, float maxY) noexcept {
  if (!g_captionOpen || (g_caption.controlCount >= core::kMaxCaptionControls)) {
    return;
  }
  g_caption.controls[g_caption.controlCount++] =
      window_rect(ImVec2(minX, minY), ImVec2(maxX, maxY));
}

void end_caption_with_controls() noexcept {
  if (!g_captionOpen) {
    return;
  }
  g_captionOpen = false;
  if (!g_custom) {
    return;
  }
  g_captionOpen = true;
  draw_caption_buttons();
  g_captionOpen = false;
  core::platform_set_window_frame_layout(g_caption);
}

const core::WindowFrameLayout &caption_layout() noexcept { return g_caption; }

void draw_hub_title_bar() noexcept {
  sync_window_frame();
  if (!g_custom) {
    return;
  }
  // On the hub's own surface with no edge between, so the window reads as
  // one: the sidebar under it carries the icon and the name.
  const ImGuiStyle &style = ImGui::GetStyle();
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                      ImVec2(style.FramePadding.x, editor_px(10.0F)));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
  const bool open = ImGui::BeginMainMenuBar();
  ImGui::PopStyleVar(2);
  if (!open) {
    return;
  }
  begin_caption();
  end_caption_with_controls();
  ImGui::EndMainMenuBar();
}

void keep_size_while_minimized() noexcept {
  ImGuiIO &io = ImGui::GetIO();
  if ((io.DisplaySize.x > 0.0F) && (io.DisplaySize.y > 0.0F)) {
    return;
  }
  const ImVec2 last = ImGui::GetMainViewport()->Size;
  if ((last.x > 0.0F) && (last.y > 0.0F)) {
    io.DisplaySize = last;
    return;
  }
  int width = 0;
  int height = 0;
  core::render_drawable_size(&width, &height);
  io.DisplaySize =
      ImVec2(static_cast<float>(width), static_cast<float>(height));
}

WindowRoom room_under_bars() noexcept {
  const ImRect room =
      static_cast<const ImGuiViewportP *>(ImGui::GetMainViewport())
          ->GetBuildWorkRect();
  return WindowRoom{room.Min, room.GetSize()};
}

void draw_window_frame_preference() noexcept {
  begin_property("Window Frame");
  begin_capsule();
  bool facet = core::cvar_get_bool(kCustomFrameCvar, kCustomFrameDefault);
  bool system = !facet;
  if (segment_toggle("Editor", &facet)) {
    static_cast<void>(core::cvar_set_bool(kCustomFrameCvar, true));
  }
  ImGui::SameLine(0.0F, editor_px(2.0F));
  if (segment_toggle("System", &system)) {
    static_cast<void>(core::cvar_set_bool(kCustomFrameCvar, false));
  }
  end_capsule();
  end_property();
}

} // namespace engine::editor
