// Declares the renderer settings an author adjusts from the editor: each
// entry names the cvar holding the setting, how to present it (a toggle, a
// slider over a range, or a choice of named values), what it does, and what
// it needs to have an effect. The renderer owns the list because it owns
// the cvars; the editor's Rendering panel draws it and adds nothing of its
// own.

#pragma once

#include <cstddef>
#include <cstdint>

namespace engine::renderer {

/// How a setting is presented and which cvar type backs it.
enum class RenderSettingKind : std::uint8_t {
  Toggle, ///< a bool cvar
  Slider, ///< a float cvar within [minValue, maxValue]
  Choice, ///< a string cvar holding one of `choices`
};

/// One author-facing renderer setting.
struct RenderSettingEntry final {
  const char *section = "";
  const char *label = "";
  const char *cvar = "";
  RenderSettingKind kind = RenderSettingKind::Toggle;
  float minValue = 0.0F;
  float maxValue = 1.0F;
  const char *const *choices = nullptr;
  std::size_t choiceCount = 0U;
  const char *tooltip = "";
  /// What each of `choices` is called where it is shown, in the same order;
  /// null shows the values themselves.
  const char *const *choiceLabels = nullptr;
  /// Whether the setting has an effect while the others are as they stand;
  /// null when it always has. Reads cvars, so main thread only.
  bool (*applies)() noexcept = nullptr;
  /// What to set for `applies` to hold, as a sentence for the author.
  const char *needs = nullptr;
};

/// The settings in presentation order, grouped by section; `count`
/// receives their number.
const RenderSettingEntry *render_setting_entries(std::size_t *count) noexcept;

} // namespace engine::renderer
