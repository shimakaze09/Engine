// Facet, the editor's UI language: the colour tokens of its dark and light
// themes, the accent the author picks, the tones status text is drawn in,
// and how all of them map onto ImGui's style. Every colour the editor's
// panels draw comes from here, so a theme switch reaches all of them.

#pragma once

#include <cstdint>

#include "imgui.h"

namespace engine::editor {

/// The two themes. Dark is the default.
enum class EditorTheme : std::uint8_t { Dark = 0, Light = 1 };

/// The accent choices. Each keeps white text at 4.5:1 on its base colour.
enum class EditorAccent : std::uint8_t {
  Iris = 0,
  Ocean = 1,
  Jade = 2,
  Ember = 3,
};

/// Number of EditorAccent values.
inline constexpr std::uint8_t kEditorAccentCount = 4U;

/// One colour as 0xRRGGBBAA, sRGB.
using ThemeColor = std::uint32_t;

/// One theme's colours. Surfaces step up in tone from canvas (behind the
/// panels) through panel, raised (groups, chips) and control (fields,
/// buttons). Text tokens meet 4.5:1 on canvas, panel, raised, control and
/// hover; the graphic tokens (icon, status, asset tints) meet 3:1 there.
struct ThemeTokens final {
  ThemeColor canvas;
  ThemeColor panel;
  ThemeColor raised;
  ThemeColor control;
  ThemeColor hover;
  /// The selected segment of a segmented control; a pressed button.
  ThemeColor segmentOn;
  /// Edges, translucent so they read on every surface.
  ThemeColor hairline;
  ThemeColor hairlineStrong;
  /// Slider tracks and scrollbar thumbs.
  ThemeColor track;
  ThemeColor text;
  ThemeColor textSecondary;
  ThemeColor textTertiary;
  ThemeColor icon;
  /// Floating panels over the Scene view.
  ThemeColor glass;
  ThemeColor glassBorder;
  ThemeColor success;
  ThemeColor warning;
  ThemeColor danger;
  /// Status colours at text contrast; equal to the graphic ones in dark.
  ThemeColor successText;
  ThemeColor warningText;
  ThemeColor dangerText;
  /// Axis labels; text contrast, since X, Y and Z are read as letters.
  ThemeColor axisX;
  ThemeColor axisY;
  ThemeColor axisZ;
  /// Asset type tints.
  ThemeColor folder;
  ThemeColor script;
  ThemeColor prefab;
  ThemeColor audio;
};

/// The accent as a theme draws it: base fills selection and switches,
/// onBase is drawn on it, text is the accent as a text colour on the
/// theme's surfaces, soft is a translucent fill for hover and focus rings.
struct AccentColors final {
  ThemeColor base;
  ThemeColor text;
  ThemeColor soft;
  /// Text and symbols drawn on base, such as a selected row's.
  ThemeColor onBase;
};

/// A status text tone, resolved against the current theme.
enum class ThemeTone : std::uint8_t {
  Secondary,
  Tertiary,
  /// The accent as text: live state such as "Playing".
  Info,
  Success,
  Warning,
  Danger,
};

/// The theme's token table. Cannot fail; the reference is to static
/// storage. Any thread.
const ThemeTokens &theme_tokens(EditorTheme theme) noexcept;

/// The accent's colours on the theme. Cannot fail. Any thread.
AccentColors accent_colors(EditorAccent accent, EditorTheme theme) noexcept;

/// WCAG 2 contrast ratio between two colours, from 1 to 21, alpha
/// ignored. Cannot fail. Any thread.
float contrast_ratio(ThemeColor a, ThemeColor b) noexcept;

/// The theme's lowercase name, "dark" or "light". Never null.
const char *editor_theme_name(EditorTheme theme) noexcept;

/// The accent's lowercase name, such as "iris". Never null.
const char *editor_accent_name(EditorAccent accent) noexcept;

/// Reads a theme name, case-insensitive. False, with *out unchanged, for
/// null or any other text.
bool parse_editor_theme(const char *text, EditorTheme *out) noexcept;

/// Reads an accent name, case-insensitive. False, with *out unchanged, for
/// null or any other text.
bool parse_editor_accent(const char *text, EditorAccent *out) noexcept;

/// Writes the theme's colours, with the accent, into every ImGuiCol slot
/// of the style. Sizes are untouched. Cannot fail.
void apply_theme_colors(ImGuiStyle &style, EditorTheme theme,
                        EditorAccent accent) noexcept;

/// Writes Facet's geometry at a UI scale of 1: corner radii, padding,
/// spacing and border widths. The caller scales the style after. Cannot
/// fail.
void apply_theme_metrics(ImGuiStyle &style) noexcept;

/// Registers the editor.theme and editor.accent cvars and the layout
/// file's [EngineAppearance][Editor] section that stores them. Call with
/// the ImGui context current and before the layout file is read; a
/// repeated call finds both already registered. Main thread.
void register_editor_theme() noexcept;

/// The theme the style was last painted with; Dark before any painting.
/// Main thread.
EditorTheme current_editor_theme() noexcept;

/// The accent the style was last painted with; Iris before any painting.
/// Main thread.
EditorAccent current_editor_accent() noexcept;

/// Paints the current ImGui style with the choice editor.theme and
/// editor.accent hold, whatever was painted before: a new ImGui context
/// starts from ImGui's stock colours. An unknown name keeps the last
/// choice (see refresh_editor_theme). Main thread, after
/// register_editor_theme.
void paint_editor_theme() noexcept;

/// Repaints the current ImGui style when editor.theme or editor.accent
/// names a different choice than the one last painted, marks the layout
/// file dirty so the choice is kept, and reports whether it repainted. A
/// cvar holding an unknown name is logged once per value and leaves the
/// style as it was. Main thread, between frames.
bool refresh_editor_theme() noexcept;

/// A status tone's colour on the theme last applied, for TextColored and
/// friends. Main thread.
ImVec4 theme_tone_color(ThemeTone tone) noexcept;

/// A token as an ImGui colour.
ImVec4 theme_color_vec4(ThemeColor color) noexcept;

/// A token as a packed ImGui colour, for draw-list calls: in a disabled
/// block as faint as what ImGui draws there. Main thread.
ImU32 theme_color_u32(ThemeColor color) noexcept;

/// The tokens of the theme last painted. Main thread.
const ThemeTokens &current_theme_tokens() noexcept;

/// The accent last painted, on the theme last painted. Main thread.
AccentColors current_accent_colors() noexcept;

} // namespace engine::editor
