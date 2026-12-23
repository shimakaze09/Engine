// A headless ImGui session for the tests that draw the editor's windows: a
// context with the editor's theme and no display behind it, and one call
// each to draw a frame, point, click, press a key, type, find an item by its
// id, and read the text a frame drew; and, in this session or in a suite's
// own, a sweep of the pointer that finds two items under one id, a window's
// child by its id, an item of the Inspector's, and the menu or dialog
// opened last.

#pragma once

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <cstdio>
#include <initializer_list>
#include <string>

#include "editor_look.h"
#include "editor_theme.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"

namespace engine::tests {

/// What a session draws its text in: ImGui's own fixed-width font, or the
/// editor's fonts at the interface scale, whose text is as wide as an
/// author sees it.
enum class UiFont : unsigned char { Plain, Editor };

/// Made first and outliving every frame: the logging, the cvars and an
/// ImGui context of `width` by `height` pixels that wears the editor's
/// theme, all stopped with it. One at a time, on the main thread.
class EditorUi final {
public:
  EditorUi(float width, float height, UiFont font = UiFont::Plain) noexcept {
    static_cast<void>(core::initialize_logging());
    m_ready = core::initialize_cvars();
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(width, height);
    io.DeltaTime = 1.0F / 60.0F;
    io.IniFilename = nullptr;
    // A press and its release in one frame would otherwise wait a frame.
    io.ConfigInputTrickleEventQueue = false;
    // A suite's Ctrl is Ctrl on every platform: on a Mac, ImGui swaps it
    // with Cmd as the event comes in.
    io.ConfigMacOSXBehaviors = false;
    editor::register_editor_theme();
    if (font == UiFont::Editor) {
      // Glyphs are measured as they are asked for; none is ever uploaded.
      io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
      editor::register_look_cvars();
      editor::build_editor_look();
      return;
    }
    // No renderer backend: the atlas is built the way ImGui once asked for
    // it, so NewFrame has a font.
    unsigned char *pixels = nullptr;
    int atlasWidth = 0;
    int atlasHeight = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &atlasWidth, &atlasHeight);
    editor::paint_editor_theme();
  }
  EditorUi(const EditorUi &) = delete;
  EditorUi &operator=(const EditorUi &) = delete;
  ~EditorUi() {
    ImGui::DestroyContext();
    core::shutdown_cvars();
    core::shutdown_logging();
  }

  /// False when the cvars would not start.
  bool ready() const noexcept { return m_ready; }

  /// Draws one frame, `draw` between its NewFrame and Render, and returns
  /// its text as ImGui's log reads it.
  template <typename Draw> std::string frame(Draw &&draw) {
    ImGui::NewFrame();
    // Left to itself the log opens every tree node, whatever the user
    // closed.
    ImGui::LogToBuffer(0);
    draw();
    std::string text = GImGui->LogBuffer.c_str();
    ImGui::LogFinish();
    ImGui::Render();
    return text;
  }

  /// Moves the pointer to `at` and draws a frame.
  template <typename Draw> std::string point(ImVec2 at, Draw &&draw) {
    ImGui::GetIO().AddMousePosEvent(at.x, at.y);
    return frame(draw);
  }

  /// Rests the pointer at `at` for as long as a tooltip waits to show, and
  /// returns the last frame's text.
  template <typename Draw> std::string rest(ImVec2 at, Draw &&draw) {
    std::string text = point(at, draw);
    for (int i = 0; i < kRestFrames; ++i) {
      text = frame(draw);
    }
    return text;
  }

  /// Presses and releases `button` at `at`, each in a frame of its own,
  /// and returns the release's text.
  template <typename Draw>
  std::string click(ImVec2 at, Draw &&draw,
                    ImGuiMouseButton button = ImGuiMouseButton_Left) {
    ImGuiIO &io = ImGui::GetIO();
    static_cast<void>(point(at, draw));
    io.AddMouseButtonEvent(button, true);
    static_cast<void>(frame(draw));
    io.AddMouseButtonEvent(button, false);
    return frame(draw);
  }

  /// Presses and releases `key` with `modifiers` held (ImGuiMod_ bits),
  /// and returns the release's text.
  template <typename Draw>
  std::string press(ImGuiKey key, Draw &&draw, ImGuiKeyChord modifiers = 0) {
    ImGuiIO &io = ImGui::GetIO();
    const auto hold = [&io, modifiers](bool down) {
      for (const ImGuiKey modifier :
           {ImGuiMod_Ctrl, ImGuiMod_Shift, ImGuiMod_Alt, ImGuiMod_Super}) {
        if ((modifiers & modifier) != 0) {
          io.AddKeyEvent(modifier, down);
        }
      }
    };
    hold(true);
    io.AddKeyEvent(key, true);
    static_cast<void>(frame(draw));
    io.AddKeyEvent(key, false);
    hold(false);
    return frame(draw);
  }

  /// Where in `area` the item `id` answers to the pointer, which is moved
  /// over the area `step` pixels at a time and left there; (-1, -1) when it
  /// answers nowhere. A disabled item answers too.
  template <typename Draw>
  ImVec2 find(const ImRect &area, ImGuiID id, Draw &&draw,
              ImVec2 step = ImVec2(12.0F, 6.0F)) {
    for (float y = area.Min.y + 1.0F; y < area.Max.y; y += step.y) {
      for (float x = area.Min.x + 1.0F; x < area.Max.x; x += step.x) {
        static_cast<void>(point(ImVec2(x, y), draw));
        if (GImGui->HoveredId == id) {
          return ImVec2(x, y);
        }
      }
    }
    return ImVec2(-1.0F, -1.0F);
  }

  /// Types `text` into the field that has the keyboard.
  template <typename Draw> std::string type(const char *text, Draw &&draw) {
    ImGui::GetIO().AddInputCharactersUTF8(text);
    return frame(draw);
  }

private:
  /// Past ImGui's stationary and tooltip delays at sixty frames a second.
  static constexpr int kRestFrames = 45;
  bool m_ready = false;
};

/// Sweeps the pointer over `area`, `draw_frame` drawing one whole frame at
/// each step, and returns the places where two items of a window answered
/// to one id, "" for none. Such items act as one: a drag on either moves
/// both. Its steps are half a row's height, so every row is met.
template <typename DrawFrame>
std::string find_shared_ids(const ImRect &area, DrawFrame &&draw_frame) {
  std::string found;
  const float step = ImGui::GetFrameHeight() * 0.5F;
  for (const float share : {0.12F, 0.6F, 0.95F}) {
    const float x = area.Min.x + (area.GetWidth() * share);
    for (float y = area.Min.y; y < area.Max.y; y += step) {
      ImGui::GetIO().AddMousePosEvent(x, y);
      draw_frame();
      // ImGui counts the items under the id the frame before pointed at.
      if (GImGui->HoveredIdPreviousFrameItemCount > 1) {
        char place[64] = {};
        std::snprintf(place, sizeof(place), " (%.0f, %.0f)",
                      static_cast<double>(x), static_cast<double>(y - step));
        found += place;
      }
    }
  }
  return found;
}

/// The child window that the window named `parent` holds under `id`; null
/// until both have been drawn.
inline ImGuiWindow *child_window(const char *parent, const char *id) noexcept {
  ImGuiWindow *const owner = ImGui::FindWindowByName(parent);
  if (owner == nullptr) {
    return nullptr;
  }
  const ImGuiID child = owner->GetID(id);
  for (ImGuiWindow *window : GImGui->Windows) {
    if (window->ChildId == child) {
      return window;
    }
  }
  return nullptr;
}

/// The id of the Inspector's item reached by pushing each of `path` but the
/// last.
inline ImGuiID
inspector_item(std::initializer_list<const char *> path) noexcept {
  ImGuiID id = ImGui::FindWindowByName("Inspector")->ID;
  for (const char *part : path) {
    id = ImGui::GetIDWithSeed(part, nullptr, id);
  }
  return id;
}

/// The id of a number in the Inspector: the reflected `field` in the section
/// `section`, its `component`th where it holds several, counting from 0.
inline ImGuiID inspector_number(const char *section, const char *field,
                                int component = -1) noexcept {
  ImGuiID id = inspector_item({section, field, "###row"});
  if (component >= 0) {
    id = ImGui::GetIDWithSeed("##component", nullptr,
                              ImGui::GetIDWithSeed(component, id));
  }
  return ImGui::GetIDWithSeed("##value", nullptr, id);
}

/// The window of the menu or dialog opened last; null when none is open.
inline ImGuiWindow *top_popup() noexcept {
  const ImGuiContext &g = *GImGui;
  return g.OpenPopupStack.empty() ? nullptr : g.OpenPopupStack.back().Window;
}

/// Where the menu opened last has the row `label`, found by moving the
/// pointer down it; (-1, -1) when it has none.
template <typename Draw>
ImVec2 find_menu_row(EditorUi &ui, const char *label, Draw &&draw) {
  ImGuiWindow *const menu = top_popup();
  if (menu == nullptr) {
    return ImVec2(-1.0F, -1.0F);
  }
  // One column of steps, a third of the way in: a row is as wide as its menu.
  ImRect rows = menu->Rect();
  rows.Min.x += rows.GetWidth() * 0.33F;
  return ui.find(rows, menu->GetID(label), draw, ImVec2(rows.GetWidth(), 5.0F));
}

/// The middle of the item drawn last.
inline ImVec2 item_middle() noexcept {
  const ImVec2 min = ImGui::GetItemRectMin();
  const ImVec2 max = ImGui::GetItemRectMax();
  return ImVec2((min.x + max.x) * 0.5F, (min.y + max.y) * 0.5F);
}

/// Whether `text` holds `part`.
inline bool holds(const std::string &text, const char *part) noexcept {
  return text.find(part) != std::string::npos;
}

} // namespace engine::tests
