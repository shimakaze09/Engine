// Declares the Inspector's numeric widgets. Every number is one kind of
// field (editor_number_field.h): dragged sideways it scrubs, clicked
// (initialize_editor has a click open it) or reached with Tab it is typed
// into. Here it is wrapped so a typed value reaches the component once,
// when the edit ends: ImGui writes the parsed value on every keystroke, so
// "0.3" would reach the World as 0, then 0., then 0.3: two mutations the
// author never meant, and a refusal logged every frame for the ones a
// component rejects.
// These keep the in-progress value in a draft while the field is being
// typed into and hand it over on Enter, Tab or a click elsewhere; Escape
// discards it. A drag scrubbed with the mouse still applies continuously,
// except in the saved fields. Each returns true on the frame the value
// changed, the way the ImGui call it wraps does for a scrub. The colour
// field edits a colour stored in linear light, the way the renderer reads
// it, through its sRGB encoding, so the swatch shows what is drawn. A
// field of several components is one joined frame whose segments open
// with their letters (X Y Z W, R G B A, U V) in the axis colours, or with
// Min and Max for a range: the letter says which component it is, for
// readers who cannot tell the colours apart and in a project whose axes
// mean what it chooses. Each
// draws as a property row (begin_property): its label in the column at
// the left and the field filling the rest; a "##" label draws only the
// field.

#pragma once

#include <cstdint>

namespace engine::editor {

/// A float: a scrub applies live, moving by `speed` per pixel, or by an
/// amount that follows the value's size when `speed` is 0. `min == max`
/// leaves the range open, as ImGui does; a typed value may pass it.
bool inspector_drag_float(const char *label, float *value, float speed = 0.0F,
                          float min = 0.0F, float max = 0.0F,
                          const char *format = "%.3f") noexcept;
/// A whole number over all its type holds, scrubbed live.
bool inspector_drag_int(const char *label, std::int32_t *value) noexcept;
/// A whole number from 0 up over all its type holds, scrubbed live.
bool inspector_drag_uint(const char *label, std::uint32_t *value) noexcept;
/// A slider's track and a box with its value, which is typed and scrubbed
/// as inspector_drag_float's field is.
bool inspector_slider_float(const char *label, float *value, float min,
                            float max, const char *format = "%.3f") noexcept;
/// A combo of `count` `names` on `label`'s property row; true on the frame
/// `*index` changed to the chosen entry.
bool inspector_combo(const char *label, int *index, const char *const *names,
                     int count) noexcept;

/// Which letters name a field's components.
enum class ComponentLetters : std::uint8_t {
  Xyzw,  ///< a vector or quaternion: X, Y, Z, W
  Rgba,  ///< a colour: R, G, B, A
  Uv,    ///< a texture coordinate: U, V
  Range, ///< the two ends of a range: Min, Max
};

/// A drag's speed per pixel, 0 to follow the value's size, and its range;
/// `min == max` leaves the range open, as ImGui does.
struct DragRange final {
  float speed = 0.0F;
  float min = 0.0F;
  float max = 0.0F;
};

/// inspector_drag_float for a value whose every change is saved to a file
/// (an import setting): the value dragged to is shown, and handed over
/// once, when the field is let go. `range` gives the speed too.
bool inspector_saved_float(const char *label, float *value,
                           const DragRange &range, const char *format) noexcept;
/// inspector_saved_float for a whole number from 0 up.
bool inspector_saved_index(const char *label, std::int32_t *value) noexcept;

/// `count` (1 to 4) floats as one lettered field on `label`'s row, each
/// scrubbed and typed as inspector_drag_float is; `values` points at
/// `count` floats.
bool inspector_drag_floats(const char *label, float *values, int count,
                           ComponentLetters letters, const DragRange &range,
                           const char *format = "%.3f") noexcept;
/// inspector_slider_float for a whole number from `min` to `max`, whose
/// track moves in whole steps.
bool inspector_slider_int(const char *label, std::int32_t *value,
                          std::int32_t min, std::int32_t max,
                          const char *format = "%d") noexcept;
/// Three DragFloats as one X, Y, Z field, each committing its own typed
/// value when its edit ends; `values` points at three floats.
bool inspector_drag_float3(const char *label, float *values, float speed,
                           float min, float max,
                           const char *format = "%.3f") noexcept;

/// A colour stored in linear light (material, light and mesh tints): its
/// swatch, which opens a picker, then one R, G, B field. Shows and picks
/// the sRGB encoding, as Unity's and Godot's colour fields do, as 8-bit
/// codes, or as floats under ImGuiColorEditFlags_Float, and writes back
/// the linear decode of only the channels the author changed, so an
/// untouched channel never drifts. `flags` are ImGuiColorEditFlags for the
/// picker; under ImGuiColorEditFlags_HDR a channel may pass 1 and the
/// curve continues. `linear` points at three floats.
bool inspector_linear_color3(const char *label, float *linear,
                             int flags = 0) noexcept;

/// inspector_linear_color3 with a fourth, alpha channel: the swatch shows
/// it over a checkerboard, the picker adds an alpha bar, and the A field
/// is shown and written back as stored, since alpha is coverage rather
/// than light and has no sRGB encoding. `linear` points at four floats.
bool inspector_linear_color4(const char *label, float *linear,
                             int flags = 0) noexcept;

/// The fields' names before they were one: each is the drag field of its
/// type, for the panels still calling it so.
bool inspector_input_float(const char *label, float *value) noexcept;
bool inspector_input_int(const char *label, std::int32_t *value) noexcept;
bool inspector_input_uint(const char *label, std::uint32_t *value) noexcept;
bool inspector_input_floats(const char *label, float *values, int count,
                            ComponentLetters letters) noexcept;
bool inspector_slider_float3(const char *label, float *values, float min,
                             float max,
                             const char *format = "%.3f") noexcept;

} // namespace engine::editor
