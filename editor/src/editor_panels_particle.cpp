// Implements the Particle System Editor panel declared in
// editor_panels_particle.h: the window every asset editor shares, a preview
// of the asset simulated as it is edited, which stays in view, and under it
// the asset's fields in Emission, Shape, Motion, Color over Life, Size over
// Life, Rendering and Collision sections. Every frame's edits go through
// clamp_particle_system, so the buffer is always an asset the runtime
// accepts; the decisions are editor_particle_edit.cpp's.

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

constexpr AssetEditorWindow kWindow{
    "Particle System Editor", ImVec2(420.0F, 700.0F),
    "Emitters play the saved file, from the next Play."};

// In ParticleShape's and ParticleBlend's value order.
constexpr const char *kShapeNames[] = {"Point", "Sphere", "Cone", "Box"};
constexpr const char *kBlendNames[] = {"Alpha", "Additive"};

/// The preview's height, in unscaled pixels, and the most of the window it
/// takes, so a low window keeps room for the fields.
constexpr float kPreviewHeight = 190.0F;
constexpr float kPreviewShare = 0.4F;
/// How fast the preview's framing follows the particles, per second.
constexpr float kViewEase = 3.0F;
/// The least height from its middle the preview shows, in metres, and how
/// much more than what it frames, so that nothing touches its edge.
constexpr float kLeastExtent = 0.5F;
constexpr float kViewMargin = 1.15F;

/// A row of `value` with its explanation; the clamp that follows each frame
/// keeps a count in range.
bool count_field(const char *label, std::uint32_t *value,
                 const char *tooltip) noexcept {
  const bool changed = inspector_drag_uint(label, value);
  explain_row(tooltip);
  return changed;
}

/// One number's row: how a drag moves it, how it reads, and what it is for.
struct NumberRow final {
  const char *label = "";
  DragRange range{};
  const char *format = "%.2f";
  const char *tooltip = "";
};

bool number_row(const NumberRow &row, float *value) noexcept {
  const bool changed =
      inspector_drag_float(row.label, value, row.range.speed, row.range.min,
                           row.range.max, row.format);
  explain_row(row.tooltip);
  return changed;
}

/// A random range's row: its two ends in one field.
bool range_row(const NumberRow &row, rt::ParticleRange *range) noexcept {
  float ends[2] = {range->min, range->max};
  const bool changed = inspector_drag_floats(
      row.label, ends, 2, ComponentLetters::Range, row.range, row.format);
  range->min = ends[0];
  range->max = ends[1];
  explain_row(row.tooltip);
  return changed;
}

/// A slider's row from 0 to `most`, with its explanation.
bool share_row(const char *label, float *value, float most, const char *format,
               const char *tooltip) noexcept {
  const bool changed = inspector_slider_float(label, value, 0.0F, most, format);
  explain_row(tooltip);
  return changed;
}

bool draw_bursts(rt::ParticleSystemDesc &desc) noexcept {
  const NumberRow time{"Time",
                       {0.01F, 0.0F, desc.duration},
                       "%.2f s",
                       "When in the cycle it happens."};
  bool changed = false;
  ImGui::PushID("bursts");
  for (std::uint32_t i = 0U; i < desc.burstCount; ++i) {
    ImGui::PushID(static_cast<int>(i));
    char label[32] = {};
    std::snprintf(label, sizeof(label), "Burst %u", i + 1U);
    const bool removed = item_heading(label, "Remove this burst");
    changed |= number_row(time, &desc.bursts[i].time);
    changed |= count_field("Count", &desc.bursts[i].count,
                           "Particles it spawns at once.");
    if (removed) {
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
  bool changed = count_field("Max Particles", &desc.maxParticles,
                             "The most alive at once; one spawned past it "
                             "replaces the oldest.");
  changed |= number_row({"Duration",
                         {0.05F, 0.05F, 3600.0F},
                         "%.2f s",
                         "How long one cycle of emission lasts."},
                        &desc.duration);
  changed |= switch_row("Looping", &desc.looping);
  explain_row("Starts the cycle over when it ends.");
  changed |= number_row({"Rate",
                         {0.5F, 0.0F, 10000.0F},
                         "%.1f /s",
                         "Particles spawned each second."},
                        &desc.rate);
  return draw_bursts(desc) || changed;
}

bool draw_shape(rt::ParticleSystemDesc &desc) noexcept {
  int shape = static_cast<int>(desc.shape);
  bool changed = inspector_combo("Shape", &shape, kShapeNames,
                                 static_cast<int>(std::size(kShapeNames)));
  explain_row("Where particles start, and the way they set off.");
  desc.shape = static_cast<rt::ParticleShape>(shape);
  if ((desc.shape == rt::ParticleShape::Sphere) ||
      (desc.shape == rt::ParticleShape::Cone)) {
    changed |= number_row({"Radius",
                           {0.01F, 0.0F, 1000.0F},
                           "%.2f m",
                           "The sphere's radius, or that of the cone's base."},
                          &desc.radius);
  }
  if (desc.shape == rt::ParticleShape::Cone) {
    changed |= share_row("Angle", &desc.angle, 90.0F, "%.1f\xC2\xB0",
                         "How far the cone opens from its axis.");
  }
  if (desc.shape == rt::ParticleShape::Box) {
    changed |= inspector_drag_float3("Box Size", &desc.boxSize.x, 0.01F, 0.0F,
                                     1000.0F, "%.2f");
    explain_row("The box's whole width, height and depth, in meters.");
  }
  return changed;
}

bool draw_motion(rt::ParticleSystemDesc &desc) noexcept {
  bool changed = range_row({"Lifetime",
                            {0.01F, 0.01F, 3600.0F},
                            "%.2f s",
                            "How long each particle lives, picked at random "
                            "between the two."},
                           &desc.lifetime);
  changed |= range_row({"Speed",
                        {0.05F, -1000.0F, 1000.0F},
                        "%.2f m/s",
                        "How fast each sets off, along the shape's direction."},
                       &desc.speed);
  changed |= range_row({"Size",
                        {0.01F, 0.0F, 1000.0F},
                        "%.2f m",
                        "How wide each is when it starts."},
                       &desc.size);
  changed |= range_row({"Rotation",
                        {1.0F, -360.0F, 360.0F},
                        "%.1f\xC2\xB0",
                        "How far each is turned when it starts."},
                       &desc.rotation);
  changed |= range_row({"Spin",
                        {1.0F, -3600.0F, 3600.0F},
                        "%.1f\xC2\xB0/s",
                        "How far each turns every second."},
                       &desc.angularVelocity);
  changed |= number_row({"Gravity",
                         {0.01F, -100.0F, 100.0F},
                         "%.2f x",
                         "How strongly gravity pulls: 1 falls as anything "
                         "does, less than 0 rises."},
                        &desc.gravity);
  changed |= number_row({"Drag",
                         {0.01F, 0.0F, 100.0F},
                         "%.2f /s",
                         "The share of its speed each loses every second."},
                        &desc.drag);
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

/// The colour curve as a bar across the card, each key a tick under it.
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

/// The heading over key `index` of a curve; true when its button asks for
/// the key to go.
bool key_heading(std::uint32_t index) noexcept {
  char label[32] = {};
  std::snprintf(label, sizeof(label), "Key %u", index + 1U);
  return item_heading(label, "Remove this key");
}

/// The row of where in a particle's life a key stands.
bool key_time_row(float *t) noexcept {
  return share_row("Time", t, 1.0F, "%.2f",
                   "When in the particle's life: 0 is its start, 1 its end.");
}

bool draw_color_keys(rt::ParticleSystemDesc &desc) noexcept {
  bool changed = false;
  ImGui::PushID("color keys");
  for (std::uint32_t i = 0U; i < desc.colorKeyCount; ++i) {
    ImGui::PushID(static_cast<int>(i));
    rt::ParticleColorKey &key = desc.colorKeys[i];
    const bool removed = key_heading(i);
    changed |= key_time_row(&key.t);
    changed |= inspector_linear_color3("Color", &key.color.x,
                                       ImGuiColorEditFlags_HDR |
                                           ImGuiColorEditFlags_Float);
    explain_row("The particle's color then; past 1 it glows.");
    changed |= share_row("Opacity", &key.color.w, 1.0F, "%.2f",
                         "How solid the particle is then.");
    if (removed) {
      remove_key(desc.colorKeys, &desc.colorKeyCount, i);
      changed = true;
    }
    ImGui::PopID();
  }
  if ((desc.colorKeyCount < rt::kMaxParticleCurveKeys) &&
      dashed_button("Add Color Key")) {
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
    const bool removed = key_heading(i);
    changed |= key_time_row(&key.t);
    changed |= number_row({"Scale",
                           {0.01F, 0.0F, 1000.0F},
                           "%.2f x",
                           "The particle's size then, against its start size."},
                          &key.scale);
    if (removed) {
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
  explain_row("What each particle shows; None is a soft round dot.");
  int blend = static_cast<int>(desc.blend);
  changed |= inspector_combo("Blend", &blend, kBlendNames,
                             static_cast<int>(std::size(kBlendNames)));
  explain_row("Alpha covers what is behind it, as smoke does; Additive adds "
              "its light, as fire does.");
  desc.blend = static_cast<rt::ParticleBlend>(blend);
  changed |= number_row({"Softness",
                         {0.01F, 0.0F, 100.0F},
                         "%.2f m",
                         "Over what distance a particle fades out where it "
                         "meets a surface; 0 cuts it off."},
                        &desc.softness);
  changed |= count_field("Sheet Columns", &desc.sheetColumns,
                         "How many pictures the texture holds side by side.");
  changed |= count_field("Sheet Rows", &desc.sheetRows,
                         "How many rows of pictures the texture holds.");
  changed |= number_row({"Sheet Frame Rate",
                         {0.5F, 0.0F, 240.0F},
                         "%.1f fps",
                         "How fast the pictures change; 0 shows them all "
                         "once over the particle's life."},
                        &desc.sheetFrameRate);
  return changed;
}

bool draw_collision(rt::ParticleSystemDesc &desc) noexcept {
  bool changed = switch_row("Ground Collision", &desc.groundCollision);
  explain_row("Particles bounce off a level plane, not off the scene.");
  const char *why =
      desc.groundCollision ? nullptr : "To use it, turn on Ground Collision.";
  ImGui::BeginDisabled(!desc.groundCollision);
  changed |= inspector_drag_float("Ground Height", &desc.groundHeight, 0.05F,
                                  -100000.0F, 100000.0F, "%.2f m");
  explain_row("How high the plane lies in the world.", why);
  changed |= inspector_slider_float("Bounce", &desc.bounce, 0.0F, 1.0F, "%.2f");
  explain_row("The share of its falling speed a particle keeps.", why);
  ImGui::EndDisabled();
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
  if (section_header("Color over Life", Symbol::Paint)) {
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

/// Eases the preview's framing toward the emitter and its particles, which
/// may all be to one side of it, in a canvas `aspect` times as wide as it is
/// tall.
void frame_preview(ParticlePreview &preview, float aspect,
                   float seconds) noexcept {
  const runtime::ParticlePool &pool = preview.pool;
  float low = 0.0F;
  float high = 0.0F;
  float side = 0.0F;
  for (std::uint32_t i = 0U; i < pool.alive_count(); ++i) {
    const math::Vec3 &p = pool.particles()[i].position;
    low = std::min(low, p.y);
    high = std::max(high, p.y);
    side = std::max(side, std::fabs(p.x));
  }
  const float extent =
      std::max({kLeastExtent, (high - low) * 0.5F, side / aspect}) *
      kViewMargin;
  const float blend = std::min(1.0F, seconds * kViewEase);
  preview.viewExtent += (extent - preview.viewExtent) * blend;
  preview.viewCentre += (((high + low) * 0.5F) - preview.viewCentre) * blend;
}

/// The preview's particles in `size` pixels, seen from the front with +Y
/// up, over a line at the emitter's height.
void draw_preview_canvas(const ParticleEditorState &state,
                         ImVec2 size) noexcept {
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const ImVec2 end(origin.x + size.x, origin.y + size.y);
  ImDrawList *list = ImGui::GetWindowDrawList();
  const ThemeTokens &tokens = current_theme_tokens();
  list->AddRectFilled(origin, end, theme_color_u32(tokens.canvas),
                      ImGui::GetStyle().FrameRounding);
  const float scale = (size.y * 0.5F) / state.preview.viewExtent;
  // Where the emitter is on the canvas.
  const ImVec2 emitter(origin.x + (size.x * 0.5F),
                       origin.y + (size.y * 0.5F) +
                           (state.preview.viewCentre * scale));
  list->PushClipRect(origin, end, true);
  list->AddLine(ImVec2(origin.x, emitter.y), ImVec2(end.x, emitter.y),
                theme_color_u32(tokens.hairlineStrong));
  const runtime::ParticleEmitterPlacement placement{};
  const runtime::ParticlePool &pool = state.preview.pool;
  for (std::uint32_t i = 0U; i < pool.alive_count(); ++i) {
    const runtime::ParticleLook look = pool.look(state.buffer, placement, i);
    list->AddCircleFilled(ImVec2(emitter.x + (look.position.x * scale),
                                 emitter.y - (look.position.y * scale)),
                          std::max(1.0F, look.size * 0.5F * scale),
                          srgb_color(look.color));
  }
  list->PopClipRect();
  ImGui::Dummy(size);
}

/// Play or Pause, Restart and how many particles are alive, on one capsule
/// at the cursor that is as wide whatever the count.
void draw_preview_controls(ParticlePreview &preview) noexcept {
  begin_capsule();
  SymbolButton play{};
  play.id = "##play";
  play.symbol = preview.playing ? Symbol::Pause : Symbol::Play;
  play.tooltip = preview.playing ? "Pause" : "Play";
  if (symbol_button(play)) {
    preview.playing = !preview.playing;
  }
  ImGui::SameLine(0.0F, 0.0F);
  SymbolButton restart{};
  restart.id = "##restart";
  restart.symbol = Symbol::Loop;
  restart.tooltip = "Restart";
  if (symbol_button(restart)) {
    preview.restartPending = true;
    preview.playing = true;
  }
  ImGui::SameLine(0.0F, editor_px(6.0F));
  char most[32] = {};
  std::snprintf(most, sizeof(most), "%u particles",
                rt::kMaxParticlesPerEmitter);
  const float room = ImGui::CalcTextSize(most).x + editor_px(6.0F);
  const std::uint32_t alive = preview.pool.alive_count();
  const float left = ImGui::GetCursorPosX();
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme_tone_color(ThemeTone::Secondary), "%u particle%s",
                     alive, (alive == 1U) ? "" : "s");
  ImGui::SameLine(0.0F, 0.0F);
  ImGui::Dummy(
      ImVec2(std::max(left + room - ImGui::GetCursorPosX(), editor_px(1.0F)),
             ImGui::GetFrameHeight()));
  end_capsule();
}

/// The preview across the window, its controls over its lower left.
void draw_preview(ParticleEditorState &state, float seconds) noexcept {
  const ImVec2 at = ImGui::GetCursorPos();
  const ImVec2 size(ImGui::GetContentRegionAvail().x,
                    std::min(editor_px(kPreviewHeight),
                             ImGui::GetWindowHeight() * kPreviewShare));
  particle_editor_advance_preview(state, seconds);
  frame_preview(state.preview, size.x / size.y, seconds);
  draw_preview_canvas(state, size);
  const ImVec2 below = ImGui::GetCursorPos();
  const float inset = editor_px(11.0F);
  ImGui::SetCursorPos(
      ImVec2(at.x + inset, at.y + size.y - inset - ImGui::GetFrameHeight()));
  draw_preview_controls(state.preview);
  ImGui::SetCursorPos(below);
}

/// The window's contents under its bar while its asset is loaded; true when
/// a field changed this frame.
bool draw_document(ParticleEditorState &state, float seconds) noexcept {
  draw_preview(state, seconds);
  begin_asset_editor_body(state);
  const bool changed = draw_sections(state.buffer);
  end_asset_editor_body();
  // Whatever a field let through, the buffer stays an asset the runtime
  // accepts.
  rt::clamp_particle_system(&state.buffer);
  return changed;
}

} // namespace

void draw_particle_editor_panel() noexcept {
  ParticleEditorState &state = editor_session().particleEditor;
  if (!state.open) {
    return;
  }
  bool stayOpen = true;
  const bool drawFields =
      begin_asset_editor(kWindow, particle_editor_document(state), &stayOpen);
  // Taken before any field can change the buffer, so a gesture records
  // where it truly began.
  const rt::ParticleSystemDesc beforeFrame = state.buffer;
  bool changed = false;
  bool anyItemActive = false;
  if (drawFields) {
    changed = draw_document(state, ImGui::GetIO().DeltaTime);
    anyItemActive = ImGui::IsAnyItemActive();
  }
  end_asset_editor();
  if (drawFields) {
    particle_editor_apply_frame(state, beforeFrame, changed, anyItemActive);
  }
  draw_asset_document_prompt(particle_editor_document(state),
                             "Unsaved Particle System Changes###"
                             "particle_unsaved_prompt");
  if (!stayOpen) {
    request_close_particle_editor(state);
  }
}

} // namespace engine::editor
