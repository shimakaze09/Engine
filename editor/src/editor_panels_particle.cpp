// Implements the Particle System Editor panel declared in
// editor_panels_particle.h: the asset's fields in Emission, Shape, Motion,
// Colour over Life, Size over Life, Rendering and Collision sections, a
// preview of the asset simulated as it is edited, and the save row and
// unsaved-change prompt every asset editor shares. Every frame's edits go
// through clamp_particle_system, so the buffer is always an asset the
// runtime accepts; the decisions are editor_particle_edit.cpp's.

#include "editor_panels_particle.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iterator>

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"

#include "editor_facet_controls.h"
#include "editor_facet_properties.h"
#include "editor_inspector_widgets.h"
#include "editor_panels_asset_document.h"
#include "editor_particle_edit.h"
#include "editor_reference_pickers.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "engine/math/color_space.h"
#include "engine/runtime/editor_asset_service.h"

namespace engine::editor {

namespace {

namespace rt = engine::runtime;

// In ParticleShape's and ParticleBlend's value order.
constexpr const char *kShapeNames[] = {"Point", "Sphere", "Cone", "Box"};
constexpr const char *kBlendNames[] = {"Alpha", "Additive"};

/// The preview's drawing height, in unscaled pixels.
constexpr float kPreviewHeight = 220.0F;
/// How fast the preview's framing follows the particles, per second.
constexpr float kViewEase = 3.0F;

bool bool_field(const char *label, bool *value) noexcept {
  begin_property(label);
  const bool changed = toggle_switch(kPropertyValueId, value);
  end_property();
  return changed;
}

/// An unsigned count field; the clamp that follows each frame keeps it in
/// range.
bool count_field(const char *label, std::uint32_t *value) noexcept {
  return inspector_input_uint(label, value);
}

/// A random range as two drags on one row, the lower then the upper.
bool range_field(const char *label, rt::ParticleRange *range, float speed,
                 float min, float max) noexcept {
  ImGui::PushID(label);
  begin_property(label);
  const float half =
      (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) *
      0.5F;
  ImGui::SetNextItemWidth(half);
  bool changed =
      inspector_drag_float("##min", &range->min, speed, min, max, "%.2f");
  ImGui::SameLine();
  ImGui::SetNextItemWidth(half);
  changed = inspector_drag_float("##max", &range->max, speed, min, max,
                                 "%.2f") ||
            changed;
  end_property();
  ImGui::PopID();
  return changed;
}

bool draw_bursts(rt::ParticleSystemDesc &desc) noexcept {
  bool changed = false;
  ImGui::PushID("bursts");
  for (std::uint32_t i = 0U; i < desc.burstCount; ++i) {
    ImGui::PushID(static_cast<int>(i));
    char label[32] = {};
    std::snprintf(label, sizeof(label), "Burst %u", i + 1U);
    ImGui::SeparatorText(label);
    changed |= inspector_drag_float("Time", &desc.bursts[i].time, 0.01F, 0.0F,
                                    desc.duration, "%.2f s");
    changed |= count_field("Count", &desc.bursts[i].count);
    if (ImGui::SmallButton("Remove")) {
      std::copy(desc.bursts + i + 1U, desc.bursts + desc.burstCount,
                desc.bursts + i);
      --desc.burstCount;
      changed = true;
    }
    ImGui::PopID();
  }
  if ((desc.burstCount < rt::kMaxParticleBursts) &&
      dashed_button("Add Burst")) {
    desc.bursts[desc.burstCount++] = rt::ParticleBurst{0.0F, 10U};
    changed = true;
  }
  ImGui::PopID();
  return changed;
}

bool draw_emission(rt::ParticleSystemDesc &desc) noexcept {
  bool changed = count_field("Max Particles", &desc.maxParticles);
  changed |= inspector_drag_float("Duration", &desc.duration, 0.05F, 0.05F,
                                  3600.0F, "%.2f s");
  changed |= bool_field("Looping", &desc.looping);
  changed |=
      inspector_drag_float("Rate", &desc.rate, 0.5F, 0.0F, 10000.0F, "%.1f /s");
  return draw_bursts(desc) || changed;
}

bool draw_shape(rt::ParticleSystemDesc &desc) noexcept {
  int shape = static_cast<int>(desc.shape);
  bool changed = inspector_combo("Shape", &shape, kShapeNames,
                                 static_cast<int>(std::size(kShapeNames)));
  desc.shape = static_cast<rt::ParticleShape>(shape);
  if ((desc.shape == rt::ParticleShape::Sphere) ||
      (desc.shape == rt::ParticleShape::Cone)) {
    changed |= inspector_drag_float("Radius", &desc.radius, 0.01F, 0.0F,
                                    1000.0F, "%.2f m");
  }
  if (desc.shape == rt::ParticleShape::Cone) {
    changed |= inspector_slider_float("Angle", &desc.angle, 0.0F, 90.0F,
                                      "%.1f deg");
  }
  if (desc.shape == rt::ParticleShape::Box) {
    changed |= inspector_drag_float3("Box Size", &desc.boxSize.x, 0.01F, 0.0F,
                                     1000.0F, "%.2f");
  }
  return changed;
}

bool draw_motion(rt::ParticleSystemDesc &desc) noexcept {
  bool changed =
      range_field("Lifetime", &desc.lifetime, 0.01F, 0.01F, 3600.0F);
  changed |= range_field("Speed", &desc.speed, 0.05F, -1000.0F, 1000.0F);
  changed |= range_field("Size", &desc.size, 0.01F, 0.0F, 1000.0F);
  changed |= range_field("Rotation", &desc.rotation, 1.0F, -360.0F, 360.0F);
  changed |= range_field("Spin", &desc.angularVelocity, 1.0F, -3600.0F,
                         3600.0F);
  changed |= inspector_drag_float("Gravity", &desc.gravity, 0.01F, -100.0F,
                                  100.0F, "%.2f x");
  changed |=
      inspector_drag_float("Drag", &desc.drag, 0.01F, 0.0F, 100.0F, "%.2f /s");
  return changed;
}

/// Linear light to the 8-bit sRGB code a swatch shows.
ImU32 srgb_color(const math::Vec4 &linear) noexcept {
  const auto encode = [](float c) noexcept {
    return math::linear_to_srgb(std::clamp(c, 0.0F, 1.0F));
  };
  return ImGui::ColorConvertFloat4ToU32(
      ImVec4(encode(linear.x), encode(linear.y), encode(linear.z),
             std::clamp(linear.w, 0.0F, 1.0F)));
}

/// The colour curve as a bar across the panel, each key a tick under it.
void draw_gradient_bar(const rt::ParticleSystemDesc &desc) noexcept {
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float width = ImGui::GetContentRegionAvail().x;
  const float height = editor_px(18.0F);
  ImDrawList *list = ImGui::GetWindowDrawList();
  constexpr int kSegments = 48;
  for (int i = 0; i < kSegments; ++i) {
    const float t0 = static_cast<float>(i) / kSegments;
    const float t1 = static_cast<float>(i + 1) / kSegments;
    list->AddRectFilledMultiColor(
        ImVec2(origin.x + (t0 * width), origin.y),
        ImVec2(origin.x + (t1 * width), origin.y + height),
        srgb_color(rt::particle_color_at(desc, t0)),
        srgb_color(rt::particle_color_at(desc, t1)),
        srgb_color(rt::particle_color_at(desc, t1)),
        srgb_color(rt::particle_color_at(desc, t0)));
  }
  const ImU32 tick = theme_color_u32(current_theme_tokens().text);
  for (std::uint32_t i = 0U; i < desc.colorKeyCount; ++i) {
    const float x = origin.x + (desc.colorKeys[i].t * width);
    list->AddTriangleFilled(ImVec2(x, origin.y + height),
                            ImVec2(x - editor_px(4.0F),
                                   origin.y + height + editor_px(6.0F)),
                            ImVec2(x + editor_px(4.0F),
                                   origin.y + height + editor_px(6.0F)),
                            tick);
  }
  ImGui::Dummy(ImVec2(width, height + editor_px(8.0F)));
}

/// The size curve plotted over the particle's life.
void draw_size_plot(const rt::ParticleSystemDesc &desc) noexcept {
  constexpr int kSamples = 48;
  float samples[kSamples] = {};
  float top = 1.0F;
  for (int i = 0; i < kSamples; ++i) {
    samples[i] = rt::particle_size_scale_at(
        desc, static_cast<float>(i) / static_cast<float>(kSamples - 1));
    top = std::max(top, samples[i]);
  }
  ImGui::PlotLines("##size", samples, kSamples, 0, nullptr, 0.0F, top,
                   ImVec2(ImGui::GetContentRegionAvail().x, editor_px(48.0F)));
}

/// Removes key `index` of `count` keys.
template <typename Key>
void remove_key(Key *keys, std::uint32_t *count, std::uint32_t index) noexcept {
  std::copy(keys + index + 1U, keys + *count, keys + index);
  --*count;
}

/// Inserts a key in the middle of the widest gap, so it rises with the
/// rest; it takes what the curve holds there.
template <typename Key, typename Fill>
void add_key(Key *keys, std::uint32_t *count, Fill fill) noexcept {
  float bestStart = 0.0F;
  float bestGap = -1.0F;
  std::uint32_t at = 0U;
  for (std::uint32_t i = 0U; i <= *count; ++i) {
    const float start = (i == 0U) ? 0.0F : keys[i - 1U].t;
    const float end = (i == *count) ? 1.0F : keys[i].t;
    if ((end - start) > bestGap) {
      bestGap = end - start;
      bestStart = start;
      at = i;
    }
  }
  std::copy_backward(keys + at, keys + *count, keys + *count + 1U);
  keys[at].t = bestStart + (bestGap * 0.5F);
  fill(keys[at]);
  ++*count;
}

bool draw_color_keys(rt::ParticleSystemDesc &desc) noexcept {
  bool changed = false;
  ImGui::PushID("colour keys");
  for (std::uint32_t i = 0U; i < desc.colorKeyCount; ++i) {
    ImGui::PushID(static_cast<int>(i));
    rt::ParticleColorKey &key = desc.colorKeys[i];
    changed |= inspector_slider_float("Time", &key.t, 0.0F, 1.0F, "%.2f");
    changed |= inspector_linear_color3("Colour", &key.color.x,
                                       ImGuiColorEditFlags_HDR |
                                           ImGuiColorEditFlags_Float);
    changed |=
        inspector_slider_float("Opacity", &key.color.w, 0.0F, 1.0F, "%.2f");
    if (ImGui::SmallButton("Remove Key")) {
      remove_key(desc.colorKeys, &desc.colorKeyCount, i);
      changed = true;
    }
    ImGui::PopID();
  }
  if ((desc.colorKeyCount < rt::kMaxParticleCurveKeys) &&
      dashed_button("Add Colour Key")) {
    const rt::ParticleSystemDesc before = desc;
    add_key(desc.colorKeys, &desc.colorKeyCount,
            [&before](rt::ParticleColorKey &key) noexcept {
              key.color = rt::particle_color_at(before, key.t);
            });
    changed = true;
  }
  ImGui::PopID();
  return changed;
}

bool draw_size_keys(rt::ParticleSystemDesc &desc) noexcept {
  bool changed = false;
  ImGui::PushID("size keys");
  for (std::uint32_t i = 0U; i < desc.sizeKeyCount; ++i) {
    ImGui::PushID(static_cast<int>(i));
    rt::ParticleSizeKey &key = desc.sizeKeys[i];
    changed |= inspector_slider_float("Time", &key.t, 0.0F, 1.0F, "%.2f");
    changed |= inspector_drag_float("Scale", &key.scale, 0.01F, 0.0F, 1000.0F,
                                    "%.2f x");
    if (ImGui::SmallButton("Remove Key")) {
      remove_key(desc.sizeKeys, &desc.sizeKeyCount, i);
      changed = true;
    }
    ImGui::PopID();
  }
  if ((desc.sizeKeyCount < rt::kMaxParticleCurveKeys) &&
      dashed_button("Add Size Key")) {
    const rt::ParticleSystemDesc before = desc;
    add_key(desc.sizeKeys, &desc.sizeKeyCount,
            [&before](rt::ParticleSizeKey &key) noexcept {
              key.scale = rt::particle_size_scale_at(before, key.t);
            });
    changed = true;
  }
  ImGui::PopID();
  return changed;
}

bool draw_rendering(rt::ParticleSystemDesc &desc) noexcept {
  std::uint64_t textureId = runtime::editor_asset_id(desc.texture);
  bool changed = draw_asset_reference_picker(
      "Texture", content::AssetTypeTag::Texture, &textureId, &desc.texture);
  int blend = static_cast<int>(desc.blend);
  changed |= inspector_combo("Blend", &blend, kBlendNames,
                             static_cast<int>(std::size(kBlendNames)));
  desc.blend = static_cast<rt::ParticleBlend>(blend);
  changed |= inspector_drag_float("Softness", &desc.softness, 0.01F, 0.0F,
                                  100.0F, "%.2f m");
  changed |= count_field("Sheet Columns", &desc.sheetColumns);
  changed |= count_field("Sheet Rows", &desc.sheetRows);
  changed |= inspector_drag_float("Sheet Frame Rate", &desc.sheetFrameRate,
                                  0.5F, 0.0F, 240.0F, "%.1f fps");
  return changed;
}

bool draw_collision(rt::ParticleSystemDesc &desc) noexcept {
  bool changed = bool_field("Ground Collision", &desc.groundCollision);
  if (desc.groundCollision) {
    changed |= inspector_drag_float("Ground Height", &desc.groundHeight, 0.05F,
                                    -100000.0F, 100000.0F, "%.2f m");
    changed |=
        inspector_slider_float("Bounce", &desc.bounce, 0.0F, 1.0F, "%.2f");
  }
  return changed;
}

/// One section: its header, then `draw` in a card while it is open.
bool section(const char *label, Symbol symbol,
             bool (*draw)(rt::ParticleSystemDesc &),
             rt::ParticleSystemDesc &desc) noexcept {
  if (!section_header(label, symbol)) {
    return false;
  }
  begin_card();
  const bool changed = draw(desc);
  end_card();
  return changed;
}

bool draw_curves(rt::ParticleSystemDesc &desc) noexcept {
  bool changed = false;
  if (section_header("Colour over Life", Symbol::Paint)) {
    begin_card();
    draw_gradient_bar(desc);
    changed |= draw_color_keys(desc);
    end_card();
  }
  if (section_header("Size over Life", Symbol::Curve)) {
    begin_card();
    draw_size_plot(desc);
    changed |= draw_size_keys(desc);
    end_card();
  }
  return changed;
}

bool draw_sections(rt::ParticleSystemDesc &desc) noexcept {
  bool changed = section("Emission", Symbol::Sparkle, &draw_emission, desc);
  changed |= section("Shape", Symbol::Entity, &draw_shape, desc);
  changed |= section("Motion", Symbol::Move, &draw_motion, desc);
  changed |= draw_curves(desc);
  changed |= section("Rendering", Symbol::Texture, &draw_rendering, desc);
  changed |= section("Collision", Symbol::Collider, &draw_collision, desc);
  return changed;
}

/// Eases the preview's framing toward what its particles span.
void frame_preview(ParticlePreview &preview, float seconds) noexcept {
  const runtime::ParticlePool &pool = preview.pool;
  float span = 0.5F;
  for (std::uint32_t i = 0U; i < pool.alive_count(); ++i) {
    const math::Vec3 &p = pool.particles()[i].position;
    span = std::max({span, std::fabs(p.x), std::fabs(p.y)});
  }
  const float target = span * 1.15F;
  const float blend = std::min(1.0F, seconds * kViewEase);
  preview.viewExtent += (target - preview.viewExtent) * blend;
}

/// The preview's particles, seen from the front with +Y up, centred on
/// the emitter.
void draw_preview_canvas(const ParticleEditorState &state) noexcept {
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const ImVec2 size(ImGui::GetContentRegionAvail().x,
                    editor_px(kPreviewHeight));
  ImDrawList *list = ImGui::GetWindowDrawList();
  const ThemeTokens &tokens = current_theme_tokens();
  list->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y),
                      theme_color_u32(tokens.canvas));
  const ImVec2 centre(origin.x + (size.x * 0.5F), origin.y + (size.y * 0.5F));
  list->AddLine(ImVec2(origin.x, centre.y), ImVec2(origin.x + size.x, centre.y),
                theme_color_u32(tokens.hairline));
  list->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y),
                     true);
  const float scale = (size.y * 0.5F) / state.preview.viewExtent;
  const runtime::ParticleEmitterPlacement placement{};
  const runtime::ParticlePool &pool = state.preview.pool;
  for (std::uint32_t i = 0U; i < pool.alive_count(); ++i) {
    const runtime::ParticleLook look = pool.look(state.buffer, placement, i);
    list->AddCircleFilled(
        ImVec2(centre.x + (look.position.x * scale),
               centre.y - (look.position.y * scale)),
        std::max(1.0F, look.size * 0.5F * scale), srgb_color(look.color));
  }
  list->PopClipRect();
  ImGui::Dummy(size);
}

void draw_preview(ParticleEditorState &state, float seconds) noexcept {
  particle_editor_advance_preview(state, seconds);
  frame_preview(state.preview, seconds);
  draw_preview_canvas(state);
  ParticlePreview &preview = state.preview;
  if (ImGui::Button(preview.playing ? "Pause" : "Play")) {
    preview.playing = !preview.playing;
  }
  ImGui::SameLine();
  if (ImGui::Button("Restart")) {
    preview.restartPending = true;
    preview.playing = true;
  }
  ImGui::SameLine();
  const std::uint32_t alive = preview.pool.alive_count();
  ImGui::TextDisabled("%u particle%s", alive, (alive == 1U) ? "" : "s");
}

/// The panel's contents while its asset is loaded; true when a field
/// changed this frame.
bool draw_document(ParticleEditorState &state, float seconds) noexcept {
  ImGui::TextDisabled("%s", state.virtualPath);
  if (particle_editor_is_dirty(state)) {
    ImGui::SameLine();
    ImGui::TextColored(theme_tone_color(ThemeTone::Warning), "(unsaved)");
  }
  draw_preview(state, seconds);
  ImGui::Separator();
  const bool changed = draw_sections(state.buffer);
  // Whatever a field let through, the buffer stays an asset the runtime
  // accepts.
  rt::clamp_particle_system(&state.buffer);
  ImGui::Separator();
  draw_asset_document_save_row(particle_editor_document(state));
  return changed;
}

} // namespace

void draw_particle_editor_panel() noexcept {
  ParticleEditorState &state = editor_session().particleEditor;
  if (!state.open) {
    return;
  }
  bool stillOpen = true;
  ImGui::SetNextWindowSize(ImVec2(editor_px(420.0F), editor_px(640.0F)),
                           ImGuiCond_FirstUseEver);
  const bool visible = ImGui::Begin("Particle System Editor", &stillOpen);
  track_asset_document_undo_target(state);
  // Taken before any widget can change the buffer, so a gesture records
  // where it truly began.
  const rt::ParticleSystemDesc beforeFrame = state.buffer;
  bool changed = false;
  bool anyItemActive = false;
  const bool drawFields = visible && state.found;
  if (visible && !state.found) {
    ImGui::TextColored(theme_tone_color(ThemeTone::Danger),
                       "Failed to load Particle System: %s", state.virtualPath);
  }
  if (drawFields) {
    changed = draw_document(state, ImGui::GetIO().DeltaTime);
    anyItemActive = ImGui::IsAnyItemActive();
  }
  ImGui::End();
  if (drawFields) {
    particle_editor_apply_frame(state, beforeFrame, changed, anyItemActive);
  }
  draw_asset_document_prompt(particle_editor_document(state),
                             "Unsaved Particle System Changes###"
                             "particle_unsaved_prompt");
  if (!stillOpen) {
    request_close_particle_editor(state);
  }
}

} // namespace engine::editor
