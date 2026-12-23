// The one number field the editor draws: ImGui's drag field, which scrubs
// when dragged sideways and is typed into when clicked, with its value
// shown from the field's left and without the zeros that say nothing. What
// is stored, typed and saved keeps every digit.

#pragma once

#include "imgui.h"

#include <cstddef>

namespace engine::editor {

/// How a number field moves and shows its value. `min` and `max` point at
/// values of the field's type, or are null for an open range.
struct NumberDrag final {
  /// The change for each pixel dragged.
  float speed = 0.0F;
  const void *min = nullptr;
  const void *max = nullptr;
  /// The value's printf format, as the type is written when null. A
  /// float's is one "%.Nf" with any text around it ("%.2f m").
  const char *format = nullptr;
  ImGuiSliderFlags flags = 0;
};

/// A number field over `value`, a `type`, as wide as the next item is set
/// to be. True on each frame a drag or a typed key changed `*value`.
/// `value` points at one value of `type`. Main thread, inside a window.
bool number_field(const char *id, ImGuiDataType type, void *value,
                  const NumberDrag &drag) noexcept;

/// Writes `value` into `out` as `format`, a float's (NumberDrag), reads
/// it: the zeros that end the decimals are left out ("1.500" reads "1.5",
/// "10.000" reads "10"), and where the text is wider than `width` pixels
/// in the current font it has as many decimals fewer as make it fit, down
/// to none. A `width` of 0 has room for everything. `out` is always
/// terminated. Main thread, inside a frame.
void number_text(double value, const char *format, float width, char *out,
                 std::size_t capacity) noexcept;

} // namespace engine::editor
