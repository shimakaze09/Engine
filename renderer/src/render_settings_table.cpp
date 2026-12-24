// Implements the table of author-facing renderer settings the editor's
// Rendering panel draws.

#include "engine/renderer/render_settings_table.h"

#include <cstddef>
#include <cstring>

#include "engine/core/cvar.h"

namespace engine::renderer {

namespace {

constexpr const char *kFogModes[] = {"off", "linear", "exp", "exp2"};
constexpr const char *kFogModeLabels[] = {"None", "Linear", "Exponential",
                                          "Exponential Squared"};
constexpr const char *kFogSources[] = {"scene", "cvars", "off"};
constexpr const char *kFogSourceLabels[] = {"Fog Component", "These Settings",
                                            "None"};

/// Whether the fog is the one these settings describe.
bool fog_is_ours() noexcept {
  return std::strcmp(core::cvar_get_string("r_fog_source", "scene"), "cvars") ==
         0;
}

/// Whether distance fog of these settings is of `mode`.
bool distance_fog_is(const char *mode) noexcept {
  return fog_is_ours() &&
         (std::strcmp(core::cvar_get_string("r_fog_mode", "off"), mode) == 0);
}

bool distance_fog_is_linear() noexcept { return distance_fog_is("linear"); }

bool distance_fog_is_exponential() noexcept {
  return distance_fog_is("exp") || distance_fog_is("exp2");
}

bool height_fog_is_on() noexcept {
  return fog_is_ours() && core::cvar_get_bool("r_height_fog", false);
}

bool ambient_occlusion_is_on() noexcept {
  return core::cvar_get_bool("r_ssao", false);
}

constexpr const char *kNeedsOcclusion = "To use it, turn on Ambient Occlusion.";
constexpr const char *kNeedsSource = "To use it, set Source to These Settings.";
constexpr const char *kNeedsHeightFog =
    "To use it, set Source to These Settings and turn on Height Fog.";
constexpr const char *kNeedsLinear =
    "To use it, set Source to These Settings and Distance Fog to Linear.";
constexpr const char *kNeedsExponential =
    "To use it, set Source to These Settings and Distance Fog to one of the "
    "Exponential kinds.";

constexpr RenderSettingEntry toggle(const char *section, const char *label,
                                    const char *cvar,
                                    const char *tooltip) noexcept {
  RenderSettingEntry entry{};
  entry.section = section;
  entry.label = label;
  entry.cvar = cvar;
  entry.tooltip = tooltip;
  return entry;
}

constexpr RenderSettingEntry slider(const char *section, const char *label,
                                    const char *cvar, float minValue,
                                    float maxValue,
                                    const char *tooltip) noexcept {
  RenderSettingEntry entry = toggle(section, label, cvar, tooltip);
  entry.kind = RenderSettingKind::Slider;
  entry.minValue = minValue;
  entry.maxValue = maxValue;
  return entry;
}

/// A choice of `values`, called `labels` where they are shown.
template <std::size_t N>
constexpr RenderSettingEntry
choice(const char *section, const char *label, const char *cvar,
       const char *const (&values)[N], const char *const (&labels)[N],
       const char *tooltip) noexcept {
  RenderSettingEntry entry = toggle(section, label, cvar, tooltip);
  entry.kind = RenderSettingKind::Choice;
  entry.choices = values;
  entry.choiceCount = N;
  entry.choiceLabels = labels;
  return entry;
}

/// `entry`, which has an effect only while `applies` holds.
constexpr RenderSettingEntry only_while(RenderSettingEntry entry,
                                        bool (*applies)() noexcept,
                                        const char *needs) noexcept {
  entry.applies = applies;
  entry.needs = needs;
  return entry;
}

constexpr RenderSettingEntry kEntries[] = {
    toggle("Lighting", "Shadows", "r_shadows",
           "Shadows from the directional light."),
    toggle("Exposure", "Auto Exposure", "r_auto_exposure",
           "Brightens dark views and darkens bright ones, as an eye adapts."),
    slider("Exposure", "Exposure", "r_exposure", 0.1F, 8.0F,
           "How bright the picture is: 1 leaves it as it is, 2 doubles it, on "
           "top of what Auto Exposure settles on. A camera with a Post Profile "
           "uses the profile's exposure instead."),
    toggle("Effects", "Bloom", "r_bloom", "A glow around what is very bright."),
    toggle("Effects", "Ambient Occlusion", "r_ssao",
           "Darkens creases and corners, where little light gets in."),
    only_while(slider("Effects", "Direct Occlusion", "r_ssao_direct", 0.0F,
                      1.0F,
                      "How much of the occlusion also darkens what a light "
                      "shines on, so that things in full sun look settled on "
                      "the ground."),
               ambient_occlusion_is_on, kNeedsOcclusion),
    toggle("Effects", "Anti-Aliasing", "r_fxaa", "Smooths jagged edges."),
    choice("Fog", "Source", "r_fog_source", kFogSources, kFogSourceLabels,
           "Where the fog comes from: the scene's Fog component (no fog "
           "without one), the settings below in its place, or nowhere."),
    only_while(choice("Fog", "Distance Fog", "r_fog_mode", kFogModes,
                      kFogModeLabels,
                      "Fog that thickens with distance from the camera."),
               fog_is_ours, kNeedsSource),
    only_while(slider("Fog", "Distance Start", "r_fog_start", 0.0F, 500.0F,
                      "How far from the camera the fog begins, in meters."),
               distance_fog_is_linear, kNeedsLinear),
    only_while(slider("Fog", "Distance End", "r_fog_end", 0.0F, 500.0F,
                      "How far from the camera the fog hides everything, in "
                      "meters."),
               distance_fog_is_linear, kNeedsLinear),
    only_while(slider("Fog", "Distance Density", "r_fog_density", 0.0F, 0.1F,
                      "How fast the fog thickens with distance."),
               distance_fog_is_exponential, kNeedsExponential),
    only_while(toggle("Fog", "Height Fog", "r_height_fog",
                      "Fog that lies on the ground and thins with height."),
               fog_is_ours, kNeedsSource),
    only_while(slider("Fog", "Height Density", "r_height_fog_density", 0.0F,
                      0.2F, "How thick the fog is at its base."),
               height_fog_is_on, kNeedsHeightFog),
    only_while(slider("Fog", "Base Height", "r_height_fog_base", -50.0F, 50.0F,
                      "The height above the world's origin where the fog is "
                      "thickest, in meters."),
               height_fog_is_on, kNeedsHeightFog),
    only_while(slider("Fog", "Height Falloff", "r_height_fog_falloff", 0.0F,
                      1.0F, "How fast the fog thins above its base."),
               height_fog_is_on, kNeedsHeightFog),
};

} // namespace

const RenderSettingEntry *render_setting_entries(std::size_t *count) noexcept {
  if (count != nullptr) {
    *count = sizeof(kEntries) / sizeof(kEntries[0]);
  }
  return kEntries;
}

} // namespace engine::renderer
