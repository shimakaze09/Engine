// Declares what the project hub's pages are drawn from: the templates a
// new project starts from, the picture of the editor's own drawing each is
// shown with, the card the New Project and Samples pages lay them out on,
// the badge a project is known by, and the title and notice every page
// opens with.

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "editor_symbols.h"
#include "imgui.h"

namespace engine::editor {

/// The picture on a template's or sample's card: a small scene painted
/// with the draw list at any size, so nothing is rendered or loaded to
/// show it.
enum class HubPicture : std::uint8_t {
  /// A cube on a grid under the sun: a camera, a light and nothing else.
  Empty3D,
  /// An island with a palm in a sunset sea.
  Island,
};

/// One thing a template puts in the new project, as its detail lists it.
struct TemplateItem final {
  Symbol symbol = Symbol::Entity;
  const char *title = "";
  const char *detail = "";
};

/// A template a project is created from.
struct ProjectTemplate final {
  /// The template's directory under the engine root, as create_project
  /// takes it.
  const char *directory = "";
  const char *name = "";
  /// The line under its name on its card.
  const char *summary = "";
  /// The paragraph its detail opens with.
  const char *description = "";
  /// The chip on its card: what kind of template it is.
  const char *tag = "";
  HubPicture picture = HubPicture::Empty3D;
  /// What it puts in the project, in the order its detail lists them.
  std::span<const TemplateItem> items{};
};

/// The templates the editor ships, the one a New Project page starts on
/// first. Static storage; any thread.
std::span<const ProjectTemplate> project_templates() noexcept;

/// Paints `picture` over the rectangle from `min` to `max`, the corners
/// named in `corners` (ImDrawFlags_RoundCorners*) rounded by `rounding`:
/// a card's picture rounds only its top, sitting on the card's top edge.
/// Main thread, inside a frame.
void draw_hub_picture(ImDrawList *list, HubPicture picture, ImVec2 min,
                      ImVec2 max, float rounding,
                      ImDrawFlags corners) noexcept;

/// Draws the badge of the project `name`, `side` pixels square with its
/// corner at `at`: the project's initials (project_initials) on a colour
/// its name picks, the same wherever it is shown and in either theme, so a
/// project is found in a list before its name is read. `quiet` drains the
/// colour, for a project that is gone. Main thread, inside a frame.
void draw_project_badge(ImDrawList *list, const char *name, bool quiet,
                        ImVec2 at, float side) noexcept;

/// Draws a page's title over its one-line description; `subtitle` may be
/// null. Main thread, inside a window.
void draw_hub_title(const char *title, const char *subtitle) noexcept;

/// Draws why the last open or create failed across the page, on a tinted
/// panel with the error symbol; nothing for "". Main thread, inside a
/// window.
void draw_hub_notice(const char *text) noexcept;
/// The height draw_hub_notice takes where it has `width` pixels, the room
/// around it with it; 0 for "".
float hub_notice_height(const char *text, float width) noexcept;

/// What a gallery card shows.
struct GalleryCard final {
  /// The card's id, unique in its window.
  const char *id = "";
  const char *name = "";
  const char *summary = "";
  const char *tag = "";
  HubPicture picture = HubPicture::Empty3D;
  bool selected = false;
};

/// What a click on a card asked for.
enum class CardClick : std::uint8_t {
  None,
  /// A single click: choose it.
  Select,
  /// A double-click: choose it and go on with it, as Create or Open would.
  Activate,
};

/// The height gallery_card gives a card `width` wide, so a row of cards
/// is laid out before any is drawn.
float gallery_card_height(float width) noexcept;

/// Draws `card` at the cursor, `width` wide: its picture over its name,
/// its summary and its tag, the selected one ringed in the accent with a
/// check, as Unity Hub's template cards are. Lays the card out as one
/// item, so ImGui::SameLine puts the next beside it. Main thread, inside
/// a window.
CardClick gallery_card(const GalleryCard &card, float width) noexcept;

} // namespace engine::editor
