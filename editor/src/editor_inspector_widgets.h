// Declares the Inspector's numeric widgets: the ImGui text, drag and
// slider fields wrapped so a typed value reaches the component once,
// when the edit ends. ImGui writes a text field's parsed value on every
// keystroke, and a drag or slider does the same while its text-input
// mode (double-click, Ctrl+click, keyboard focus) is open, so "0.3"
// would reach the World as 0, then 0., then 0.3: two mutations the
// author never meant, and a refusal logged every frame for the ones a
// component rejects. These widgets keep the in-progress value in a draft
// while the field is being typed into and hand it over on Enter, Tab or
// a click elsewhere; Escape discards it. A drag scrubbed with the mouse
// still applies continuously. Each returns true on the frame the value
// changed, the way the ImGui call it wraps does for a scrub. The colour
// field edits a colour stored in linear light, the way the renderer reads
// it, through its sRGB encoding, so the swatch shows what is drawn. A
// field of several components is one joined frame whose segments open
// with their letters (X Y Z W, R G B A, U V) in the axis colours: the
// letter says which component it is, for readers who cannot tell the
// colours apart and in a project whose axes mean what it chooses. Each
// draws as a property row (begin_property): its label in the column at
// the left and the field filling the rest; a "##" label draws only the
// field.

#pragma once

#include <cstdint>

namespace engine::editor {

/// InputFloat that reports and writes only when the edit ends.
bool inspector_input_float(const char *label, float *value) noexcept;
/// InputScalar for a signed 32-bit integer, committed when the edit ends.
bool inspector_input_int(const char *label, std::int32_t *value) noexcept;
/// InputScalar for an unsigned 32-bit integer, committed when the edit
/// ends.
bool inspector_input_uint(const char *label, std::uint32_t *value) noexcept;

/// DragFloat whose text-input mode commits when the edit ends; a scrub
/// applies live. `min == max` leaves the range open, as ImGui does.
bool inspector_drag_float(const char *label, float *value, float speed,
                          float min, float max,
                          const char *format = "%.3f") noexcept;
/// SliderFloat whose text-input mode commits when the edit ends.
bool inspector_slider_float(const char *label, float *value, float min,
                            float max, const char *format = "%.3f") noexcept;
/// A combo of `count` `names` on `label`'s property row; true on the frame
/// `*index` changed to the chosen entry.
bool inspector_combo(const char *label, int *index, const char *const *names,
                     int count) noexcept;

/// Which letters name a field's components.
enum class ComponentLetters : std::uint8_t {
  Xyzw, ///< a vector or quaternion: X, Y, Z, W
  Rgba, ///< a colour: R, G, B, A
  Uv,   ///< a texture coordinate: U, V
};

/// A drag's speed per pixel and its range; `min == max` leaves the range
/// open, as ImGui does.
struct DragRange final {
  float speed = 0.1F;
  float min = 0.0F;
  float max = 0.0F;
};

/// `count` (1 to 4) InputFloats as one lettered field on `label`'s row,
/// each committing its own typed value when its edit ends, as
/// inspector_input_float does; `values` points at `count` floats.
bool inspector_input_floats(const char *label, float *values, int count,
                            ComponentLetters letters) noexcept;
/// `count` (1 to 4) DragFloats as one lettered field, each committed like
/// inspector_drag_float; `values` points at `count` floats.
bool inspector_drag_floats(const char *label, float *values, int count,
                           ComponentLetters letters, const DragRange &range,
                           const char *format = "%.3f") noexcept;
/// Three DragFloats as one X, Y, Z field, each committing its own typed
/// value when its edit ends; `values` points at three floats.
bool inspector_drag_float3(const char *label, float *values, float speed,
                           float min, float max,
                           const char *format = "%.3f") noexcept;
/// Three SliderFloats as one X, Y, Z field, committed like
/// inspector_drag_float3.
bool inspector_slider_float3(const char *label, float *values, float min,
                             float max,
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

} // namespace engine::editor
