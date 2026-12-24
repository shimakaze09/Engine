// Verifies the required-parameter reflection contract (issue #56) at the
// renderer/device seam with a fake RenderDevice whose shader_param can
// report chosen names as missing (invalid): a program that links but
// lacks a required parameter leaves its feature family unavailable at
// init, a hot reload that drops a required parameter downgrades the
// family (available → unavailable) through the production
// check_shader_reload + refresh_backend_program_state path, and a
// corrected reload restores it (unavailable → available). Covers a sky
// family (skybox), a shadow family (cascades), a post family (SSAO),
// and the program-id-gated FXAA pass. This closes the reload-regression
// gap acknowledged in PR #52's closure table. Also pins the deferred
// resolver's optional-uniform contract (issue #95): uniforms the lighting
// shader declares but never reads (uTileCountY, uScreenSize) may be
// optimized out by a conforming compiler and must not disable the
// deferred path, while a genuinely required uniform still does. And it
// pins the dx11 profile's sidecar contract (#301): DXBC uniform tables
// lose Load-only samplers to fxc stripping, so dx11 programs must link
// through the spirv-introspected entry, never the plain one. A device
// without texture arrays is never asked for one and still gets every
// shadow set.

#include "auto_exposure_pass.h"
#include "bloom_pass.h"
#include "command_buffer_capture.h"
#include "command_buffer_context.h"
#include "command_buffer_init_internal.h"
#include "debug_overlay_pass.h"
#include "deferred_lighting_pass.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/render_settings_table.h"
#include "engine/renderer/shader_system.h"
#include "forward_programs.h"
#include "fxaa_pass.h"
#include "gbuffer_pass.h"
#include "shadow_programs.h"
#include "ssao_pass.h"

#include "../fake_render_device.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace {

constexpr const char *kShaderDir = "cb_reload_contract_shaders";
constexpr const char *kShaderMount = "cbshdr";

// Every shader file initialize_backend loads, so no family soft-fails
// for a missing file; the fake device never inspects the source text.
constexpr const char *kShaderFiles[] = {
    "pbr.vert",
    "pbr.frag",
    "fullscreen.vert",
    "tonemap.frag",
    "skybox.vert",
    "skybox.frag",
    "preetham_sky.frag",
    "procedural_sky.frag",
    "prefilter_environment.frag",
    "irradiance_convolution.frag",
    "brdf_lut.frag",
    "gbuffer.vert",
    "gbuffer.frag",
    "deferred_lighting.frag",
    "depth_copy.frag",
    "gbuffer_debug.frag",
    "shadow_depth.vert",
    "shadow_depth.frag",
    "shadow_depth_point.vert",
    "shadow_depth_point.frag",
    "fxaa.frag",
    "bloom_threshold.frag",
    "bloom_downsample.frag",
    "bloom_upsample.frag",
    "ssao.frag",
    "ssao_blur.frag",
    "debug_line.vert",
    "debug_line.frag",
    "luminance.frag",
    "exposure_adapt.frag",
};

// The variants cooked beside a file's default one, as the cook manifest
// lists them: a program loads only from the variants of its own defines.
struct CookedVariant final {
  const char *fileName = nullptr;
  const char *key = nullptr;
};
constexpr CookedVariant kVariants[] = {
    {"pbr.vert", "INSTANCED"},
    {"pbr.vert", "INSTANCE_LIST"},
    {"pbr.vert", "SKINNED"},
    {"pbr.frag", "PBR_FULL"},
    {"pbr.frag", "ENGINE_SHADING_TOON"},
    {"pbr.frag", "ENGINE_SHADING_TOON-PBR_FULL"},
    {"pbr.frag", "ENGINE_SHADING_UNLIT"},
    {"pbr.frag", "ENGINE_SHADING_UNLIT-PBR_FULL"},
    {"gbuffer.vert", "INSTANCED"},
    {"gbuffer.vert", "INSTANCE_LIST"},
    {"gbuffer.vert", "SKINNED"},
    {"shadow_depth.vert", "SKINNED"},
    {"shadow_depth.vert", "INSTANCE_LIST"},
    {"shadow_depth.vert", "MASKED"},
    {"shadow_depth.vert", "MASKED-SKINNED"},
    {"shadow_depth.frag", "MASKED"},
    {"shadow_depth_point.vert", "MASKED"},
    {"shadow_depth_point.vert", "INSTANCE_LIST"},
    {"shadow_depth_point.frag", "MASKED"},
};

std::uint32_t g_nextProgram = 100U;

// Uniform names the fake reports as missing (-1), each scoped to
// programs linked after its marker so a reload's re-linked program loses
// the uniform while untouched programs keep theirs.
struct MissingUniform final {
  const char *name = nullptr;
  std::uint32_t afterProgram = 0U;
};
constexpr std::size_t kMaxMissing = 8U;
MissingUniform g_missing[kMaxMissing] = {};
std::size_t g_missingCount = 0U;

void clear_missing_uniforms() noexcept { g_missingCount = 0U; }

void add_missing_uniform(const char *name,
                         std::uint32_t afterProgram) noexcept {
  if (g_missingCount < kMaxMissing) {
    g_missing[g_missingCount] = MissingUniform{name, afterProgram};
    ++g_missingCount;
  }
}

const char *fake_cooked_profile() noexcept { return "spirv"; }
const char *fake_cooked_profile_dx11() noexcept { return "dx11"; }
const char *fake_cooked_profile_metal() noexcept { return "metal"; }
const char *fake_cooked_profile_dxil() noexcept { return "dxil"; }

// Link-entry counters for the dx11 sidecar scenario: plain links, links
// through the introspected entry, and introspected links whose spirv
// sidecar bytes were missing.
std::size_t g_plainLinks = 0U;
std::size_t g_introspectedLinks = 0U;
std::size_t g_introspectedMissingMeta = 0U;

void reset_link_counters() noexcept {
  g_plainLinks = 0U;
  g_introspectedLinks = 0U;
  g_introspectedMissingMeta = 0U;
}

engine::renderer::DeviceProgramHandle
fake_create_program_binary(const void *vs, std::ptrdiff_t,
                           const void *fs, std::ptrdiff_t) noexcept {
  if ((vs == nullptr) || (fs == nullptr)) {
    return engine::renderer::kInvalidDeviceProgram;
  }
  ++g_plainLinks;
  return engine::renderer::DeviceProgramHandle{++g_nextProgram};
}

engine::renderer::DeviceProgramHandle
fake_create_program_binary_introspected(
    const void *vs, std::ptrdiff_t, const void *fs, std::ptrdiff_t,
    const void *vsMeta, std::ptrdiff_t vsMetaSize, const void *fsMeta,
    std::ptrdiff_t fsMetaSize) noexcept {
  if ((vs == nullptr) || (fs == nullptr)) {
    return engine::renderer::kInvalidDeviceProgram;
  }
  ++g_introspectedLinks;
  if ((vsMeta == nullptr) || (vsMetaSize <= 0) || (fsMeta == nullptr) ||
      (fsMetaSize <= 0)) {
    ++g_introspectedMissingMeta;
  }
  return engine::renderer::DeviceProgramHandle{++g_nextProgram};
}

void fake_destroy_program(engine::renderer::DeviceProgramHandle) noexcept {}

engine::renderer::ShaderParam
fake_shader_param(engine::renderer::DeviceProgramHandle program,
                  const char *name) noexcept {
  for (std::size_t i = 0U; i < g_missingCount; ++i) {
    if ((std::strcmp(name, g_missing[i].name) == 0) &&
        (program.value > g_missing[i].afterProgram)) {
      return engine::renderer::kInvalidShaderParam;
    }
  }
  return engine::renderer::ShaderParam{3};
}

/// Installs the fake function table: the program/parameter seam plus the
/// resource creators the init paths need (skybox geometry, debug line
/// buffers, SSAO noise, shadow targets).
void configure_fake_device() noexcept {
  engine::tests::reset_fake_device();
  engine::renderer::RenderDevice &device = engine::tests::fake_device();
  // Enough sampler units that the deferred capability gate stays open —
  // this harness exercises the reload contract, not device limits.
  device.caps.maxTextureSamplers = 32U;
  device.caps.cookedPrograms = true;
  device.cooked_program_profile = &fake_cooked_profile;
  device.create_program_binary = &fake_create_program_binary;
  device.destroy_program = &fake_destroy_program;
  device.shader_param = &fake_shader_param;
  device.create_buffer = &engine::tests::fake::create_buffer;
  device.destroy_buffer = &engine::tests::fake::destroy_buffer;
  device.update_buffer = &engine::tests::fake::update_buffer;
  device.create_geometry = &engine::tests::fake::create_geometry;
  device.destroy_geometry = &engine::tests::fake::destroy_geometry;
  device.create_texture = &engine::tests::fake::create_texture;
  device.destroy_texture = &engine::tests::fake::destroy_texture;
  device.create_render_target = &engine::tests::fake::create_render_target;
  device.destroy_render_target = &engine::tests::fake::destroy_render_target;
}

/// The path of `fileName`'s variant `key` for `profile` in the cooked
/// layout (#296): the loader reads the bgfx cook's binaries.
std::string cooked_path(const char *fileName, const char *key,
                        const char *profile) {
  return std::string(kShaderDir) + "/bgfx/cooked/" + fileName + "." + key +
         "." + profile + ".bin";
}

/// Runs `visit` with the key of each variant `fileName` is cooked in;
/// false once a call fails.
template <typename Visit>
bool each_variant(const char *fileName, const Visit &visit) {
  if (!visit("default")) {
    return false;
  }
  for (const CookedVariant &variant : kVariants) {
    if ((std::strcmp(variant.fileName, fileName) == 0) && !visit(variant.key)) {
      return false;
    }
  }
  return true;
}

bool write_cooked_file(const char *path, const char *text) noexcept {
  FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "wb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "wb");
#endif
  if (file == nullptr) {
    return false;
  }
  const std::size_t len = std::strlen(text);
  const bool ok = std::fwrite(text, 1U, len, file) == len;
  std::fclose(file);
  return ok;
}

/// Writes `text` as every variant of `fileName` for `profile`.
bool write_profile_shader_file(const char *fileName, const char *profile,
                               const char *text) {
  return each_variant(fileName, [&](const char *key) {
    return write_cooked_file(cooked_path(fileName, key, profile).c_str(), text);
  });
}

bool write_shader_file(const char *fileName, const char *text) {
  return write_profile_shader_file(fileName, "spirv", text);
}

/// Advances the recorded mtime of each of the file's variants by a
/// strictly growing number of whole seconds so every edit is observably
/// newer than the previous one (a plain rewrite lands in the same second as
/// the prior bumped stamp) without any wall-clock sleep.
bool bump_shader_mtime(const char *fileName, int seconds) {
  return each_variant(fileName, [&](const char *key) {
    const std::string path = cooked_path(fileName, key, "spirv");
    std::error_code ec{};
    const auto current = std::filesystem::last_write_time(path, ec);
    if (ec) {
      return false;
    }
    std::filesystem::last_write_time(
        path, current + std::chrono::seconds(seconds), ec);
    return !ec;
  });
}

/// Rewrites the file's variants with fresh content, as a recook does, and
/// bumps their mtimes so the next check_shader_reload re-links its programs
/// through the fake device.
bool touch_shader_file(const char *fileName) {
  static int edit = 0;
  char text[64] = {};
  std::snprintf(text, sizeof(text), "// edit %d\n", ++edit);
  return write_shader_file(fileName, text) &&
         bump_shader_mtime(fileName, edit + 1);
}

/// Resets the backend singleton and shader system so initialize_backend
/// can run again from a clean slate within one process.
void reset_backend_harness() noexcept {
  engine::renderer::backend_state() = engine::renderer::BackendState{};
  engine::renderer::shutdown_shader_system();
}

/// EXPECTATION (#641): once the backend has registered its cvars, every
/// entry of the editor-facing settings table names a registered cvar of
/// the type its control writes, holding a value that control can show
/// (a slider's default within its range, a choice's default among its
/// choices), and height fog is off by default.
int check_settings_table_matches_registered_cvars() {
  using engine::renderer::RenderSettingKind;
  std::vector<engine::core::CVarInfo> infos(1024U);
  const std::size_t registered =
      engine::core::cvar_get_all(infos.data(), infos.size());
  std::size_t count = 0U;
  const engine::renderer::RenderSettingEntry *entries =
      engine::renderer::render_setting_entries(&count);
  if (count == 0U) {
    return 330;
  }
  for (std::size_t i = 0U; i < count; ++i) {
    const engine::renderer::RenderSettingEntry &entry = entries[i];
    const engine::core::CVarInfo *info = nullptr;
    for (std::size_t c = 0U; c < registered; ++c) {
      if (std::strcmp(infos[c].name, entry.cvar) == 0) {
        info = &infos[c];
      }
    }
    if (info == nullptr) {
      std::fprintf(stderr, "settings entry %s names no cvar\n", entry.cvar);
      return 331;
    }
    const engine::core::CVarType expected =
        (entry.kind == RenderSettingKind::Toggle) ? engine::core::CVarType::Bool
        : (entry.kind == RenderSettingKind::Slider)
            ? engine::core::CVarType::Float
            : engine::core::CVarType::String;
    if (info->type != expected) {
      std::fprintf(stderr, "settings entry %s has the wrong type\n",
                   entry.cvar);
      return 332;
    }
    if (entry.kind == RenderSettingKind::Slider) {
      const float value = engine::core::cvar_get_float(entry.cvar, -1.0e9F);
      if ((value < entry.minValue) || (value > entry.maxValue)) {
        std::fprintf(stderr, "%s defaults outside its slider\n", entry.cvar);
        return 333;
      }
    }
    if (entry.kind == RenderSettingKind::Choice) {
      const char *value = engine::core::cvar_get_string(entry.cvar, "");
      bool listed = false;
      for (std::size_t c = 0U; c < entry.choiceCount; ++c) {
        listed = listed || (std::strcmp(value, entry.choices[c]) == 0);
      }
      if (!listed) {
        std::fprintf(stderr, "%s defaults outside its choices\n", entry.cvar);
        return 334;
      }
    }
  }
  return engine::core::cvar_get_bool("r_height_fog", true) ? 335 : 0;
}

/// Builds the deferred lighting pass's state as the frame pass set does,
/// and says whether the pass is available.
bool deferred_lighting_builds() noexcept {
  using namespace engine::renderer;
  DeferredLightingResources light{};
  static_cast<void>(init_deferred_lighting_pass(light, render_device()));
  const bool available = light.available;
  release_deferred_lighting_pass(light, render_device());
  return available;
}

/// EXPECTATION: a program that links while missing a required uniform
/// leaves its family unavailable at init and cleans up its soft-fail
/// state, while unaffected families initialize normally.
int check_init_with_missing_required_uniform() {
  using namespace engine::renderer;

  clear_missing_uniforms();
  add_missing_uniform("u_skybox", 0U);
  add_missing_uniform("u_lightMVP", 0U);
  add_missing_uniform("u_noiseScale", 0U);

  if (!initialize_backend()) {
    return 301;
  }
  const BackendState &backend = backend_state();

  if (backend.skyboxAvailable) {
    return 302;
  }
  // The shadow programs are the shadows row's, built as the frame pass
  // set builds them.
  ShadowPrograms shadows{};
  static_cast<void>(init_shadow_programs(shadows, render_device()));
  const bool depthAvailable = shadows.depthAvailable;
  const ShaderProgramHandle depthShader = shadows.depth.shader;
  const bool pointAvailable = shadows.pointAvailable;
  release_shadow_programs(shadows, render_device());
  if (depthAvailable) {
    return 303;
  }
  if (depthShader != kInvalidShaderProgram) {
    return 304;
  }
  if (pointAvailable) {
    return 305;
  }
  // The frame pass set builds the SSAO pass; built here the same way,
  // beside the backend's families.
  SsaoPassResources ssao{};
  const bool ssaoAvailable = init_ssao_pass(ssao, render_device());
  const DeviceTextureHandle ssaoNoise = ssao.noiseTexture;
  release_ssao_pass(ssao, render_device());
  if (ssaoAvailable) {
    return 306;
  }
  if (ssaoNoise != kInvalidDeviceTexture) {
    return 307;
  }

  if (!backend.preethamSkyAvailable || !backend.hosekSkyAvailable) {
    return 308;
  }
  if (!backend.environmentPrefilter.available ||
      !backend.environmentIrradiance.available ||
      !backend.environmentBrdfLutAvailable) {
    return 309;
  }
  // The G-buffer's programs are its pass's, built as the frame pass set
  // builds them.
  GBufferPassResources gbuffer{};
  const bool gbufferAvailable = init_gbuffer_pass(gbuffer, render_device());
  release_gbuffer_pass(gbuffer, render_device());
  if (!deferred_lighting_builds() || !gbufferAvailable) {
    return 310;
  }
  // The frame pass set builds the bloom, auto exposure and FXAA passes'
  // programs; built here the same way, beside the backend's families.
  AutoExposurePassResources exposure{};
  const bool exposureAvailable =
      init_auto_exposure_pass(exposure, render_device());
  release_auto_exposure_pass(exposure, render_device());
  DebugOverlayPassResources overlay{};
  static_cast<void>(init_debug_overlay_pass(overlay, render_device()));
  const bool overlayAvailable = overlay.available;
  release_debug_overlay_pass(overlay, render_device());
  if (!overlayAvailable || !exposureAvailable) {
    return 311;
  }
  BloomPassResources bloom{};
  const bool bloomAvailable = init_bloom_pass(bloom, render_device());
  release_bloom_pass(bloom, render_device());
  FxaaPassResources fxaa{};
  const bool fxaaAvailable = init_fxaa_pass(fxaa, render_device());
  release_fxaa_pass(fxaa, render_device());
  if (!fxaaAvailable || !bloomAvailable) {
    return 312;
  }
  return 0;
}

/// EXPECTATION: after a healthy init, a reload that drops a required
/// uniform makes exactly the affected families unavailable on refresh,
/// and a corrected reload makes them available again — both directions
/// through check_shader_reload (epoch advances via the production swap)
/// and refresh_backend_program_state.
int check_reload_transitions() {
  using namespace engine::renderer;

  reset_backend_harness();
  clear_missing_uniforms();
  if (!initialize_backend()) {
    return 320;
  }

  BackendState &backend = backend_state();
  const RenderDevice *dev = render_device();
  // Built as the frame pass set builds them, and re-read on each reload
  // as the set's resolve does.
  AutoExposurePassResources exposure{};
  static_cast<void>(init_auto_exposure_pass(exposure, dev));
  FxaaPassResources fxaa{};
  static_cast<void>(init_fxaa_pass(fxaa, dev));
  SsaoPassResources ssao{};
  static_cast<void>(init_ssao_pass(ssao, dev));
  DeferredLightingResources light{};
  static_cast<void>(init_deferred_lighting_pass(light, dev));
  DebugOverlayPassResources overlay{};
  static_cast<void>(init_debug_overlay_pass(overlay, dev));
  ShadowPrograms shadows{};
  static_cast<void>(init_shadow_programs(shadows, dev));
  if (!backend.skyboxAvailable || !shadows.depthAvailable ||
      !shadows.pointAvailable || !ssao.available || !fxaa.available) {
    return 321;
  }

  const std::uint32_t reloadMarker = g_nextProgram;
  add_missing_uniform("u_skybox", reloadMarker);
  add_missing_uniform("u_lightMVP", reloadMarker);
  add_missing_uniform("u_noiseScale", reloadMarker);
  add_missing_uniform("u_texelSize", reloadMarker);

  if (!touch_shader_file("skybox.frag") ||
      !touch_shader_file("shadow_depth.vert") ||
      !touch_shader_file("ssao.frag") || !touch_shader_file("fxaa.frag")) {
    return 322;
  }
  const std::uint64_t epochBeforeBreak = shader_reload_epoch();
  check_shader_reload();
  if (shader_reload_epoch() == epochBeforeBreak) {
    return 323;
  }
  refresh_backend_program_state(backend, dev);

  if (backend.skyboxAvailable) {
    return 324;
  }
  static_cast<void>(resolve_shadow_programs(shadows, dev));
  if (shadows.depthAvailable) {
    return 325;
  }
  if (resolve_ssao_pass(ssao, dev)) {
    return 326;
  }
  if (resolve_fxaa_pass(fxaa, dev)) {
    return 327;
  }
  if (!shadows.pointAvailable) {
    return 328;
  }
  if (!backend.preethamSkyAvailable || !backend.hosekSkyAvailable ||
      !resolve_deferred_lighting_pass(light, dev) ||
      !(resolve_debug_overlay_pass(overlay, dev) && overlay.available) ||
      !resolve_auto_exposure_pass(exposure, dev)) {
    return 329;
  }
  if ((backend.skyboxShaderHandle == kInvalidShaderProgram) ||
      (shadows.depth.shader == kInvalidShaderProgram) ||
      (ssao.shader == kInvalidShaderProgram) ||
      (fxaa.shader == kInvalidShaderProgram)) {
    return 330;
  }

  clear_missing_uniforms();
  if (!touch_shader_file("skybox.frag") ||
      !touch_shader_file("shadow_depth.vert") ||
      !touch_shader_file("ssao.frag") || !touch_shader_file("fxaa.frag")) {
    return 331;
  }
  const std::uint64_t epochBeforeFix = shader_reload_epoch();
  check_shader_reload();
  if (shader_reload_epoch() == epochBeforeFix) {
    return 332;
  }
  refresh_backend_program_state(backend, dev);

  if (!backend.skyboxAvailable) {
    return 333;
  }
  static_cast<void>(resolve_shadow_programs(shadows, dev));
  if (!shadows.depthAvailable) {
    return 334;
  }
  if (!resolve_ssao_pass(ssao, dev)) {
    return 335;
  }
  if (!resolve_fxaa_pass(fxaa, dev)) {
    return 336;
  }
  if (!shadows.pointAvailable || !resolve_deferred_lighting_pass(light, dev)) {
    return 337;
  }
  release_ssao_pass(ssao, dev);
  release_fxaa_pass(fxaa, dev);
  release_auto_exposure_pass(exposure, dev);
  release_debug_overlay_pass(overlay, dev);
  release_deferred_lighting_pass(light, dev);
  release_shadow_programs(shadows, dev);
  return 0;
}

/// EXPECTATION (issue #95): a driver that strips the declared-but-unread
/// uTileCountY/uScreenSize uniforms (-1 from glGetUniformLocation) leaves
/// the deferred path available, while a missing genuinely required
/// deferred uniform (uTileCountX) still disables it.
int check_deferred_survives_optimized_out_uniforms() {
  using namespace engine::renderer;

  reset_backend_harness();
  clear_missing_uniforms();
  add_missing_uniform("uTileCountY", 0U);
  add_missing_uniform("uScreenSize", 0U);
  if (!initialize_backend()) {
    return 340;
  }
  if (!deferred_lighting_builds()) {
    return 341;
  }

  reset_backend_harness();
  clear_missing_uniforms();
  add_missing_uniform("uTileCountX", 0U);
  if (!initialize_backend()) {
    return 342;
  }
  if (deferred_lighting_builds()) {
    return 343;
  }
  return 0;
}

/// EXPECTATION (#647): the per-program table the passes bind through
/// follows a reload. Every other cached device program is re-read on
/// refresh; this table was not, so a recook left the flush binding
/// programs the shader system had already destroyed. All three shipped
/// variants cook from one source, so one edit to the fragment stage
/// relinks every one of them and staleness covers every forward draw in
/// the frame rather than one model's — including the physically-based
/// program, which the table holds a second reference to.
int check_shading_programs_follow_a_reload() {
  using namespace engine::renderer;

  reset_backend_harness();
  clear_missing_uniforms();
  if (!initialize_backend()) {
    return 370;
  }

  BackendState &backend = backend_state();
  const RenderDevice *dev = render_device();
  // Built as the frame pass set builds the forward path row's state, and
  // re-read on the reload as the set's resolve does.
  ForwardPrograms programs{};
  static_cast<void>(init_forward_programs(programs, dev));
  const std::uint8_t ids[3] = {shading_program_id(ShadingModel::Pbr),
                               shading_program_id(ShadingModel::Toon),
                               shading_program_id(ShadingModel::Unlit)};

  // The positive control. A build where the toon and unlit variants did
  // not register would pass every assertion below while proving nothing,
  // so an unregistered program is a failure of this test rather than a
  // case it skips.
  DeviceProgramHandle before[3] = {};
  for (std::size_t i = 0U; i < 3U; ++i) {
    before[i] = programs.shadingPrograms[ids[i]];
    if (before[i] == kInvalidDeviceProgram) {
      return 371;
    }
    if (programs.shadingShaders[ids[i]] == kInvalidShaderProgram) {
      return 372;
    }
  }
  // Three separate links, so three distinct device programs: if two ids
  // shared one program, a stale entry could read as refreshed.
  if ((before[0] == before[1]) || (before[1] == before[2]) ||
      (before[0] == before[2])) {
    return 373;
  }

  if (!touch_shader_file("pbr.frag")) {
    return 374;
  }
  const std::uint64_t epochBeforeReload = shader_reload_epoch();
  check_shader_reload();
  if (shader_reload_epoch() == epochBeforeReload) {
    return 375; // nothing relinked, so the refresh below proves nothing
  }
  refresh_backend_program_state(backend, dev);
  static_cast<void>(resolve_forward_programs(programs, dev));

  for (std::size_t i = 0U; i < 3U; ++i) {
    const DeviceProgramHandle now = programs.shadingPrograms[ids[i]];
    if (now == kInvalidDeviceProgram) {
      return 376;
    }
    // The failure this case exists for: the entry still names the
    // program the reload destroyed.
    if (now == before[i]) {
      return 377;
    }
    if (now != shader_device_program(programs.shadingShaders[ids[i]])) {
      return 378;
    }
  }
  // The physically-based entry and the program the forward rows bind
  // are one fact held twice; a refresh that moved only one of
  // them would shade the same material differently depending on which
  // the pass read.
  const bool shared =
      programs.shadingPrograms[shading_program_id(ShadingModel::Pbr)] ==
      programs.program;
  release_forward_programs(programs, dev);
  if (!shared) {
    return 379;
  }
  return 0;
}

/// EXPECTATION: an id past what a draw key can name is refused at
/// registration rather than stored somewhere a draw could reach. The
/// key's field is seven bits, so nothing a real key carries is
/// unaddressable; this pins the refusal for the authored programs #642
/// adds, where the id comes from a document rather than an enumerator.
int check_registration_refuses_what_cannot_be_drawn() {
  using namespace engine::renderer;

  reset_backend_harness();
  clear_missing_uniforms();
  if (!initialize_backend()) {
    return 380;
  }
  ForwardPrograms programs{};
  static_cast<void>(init_forward_programs(programs, render_device()));
  const ShaderProgramHandle loaded =
      programs.shadingShaders[shading_program_id(ShadingModel::Toon)];
  if (loaded == kInvalidShaderProgram) {
    return 381;
  }

  if (register_shading_program(
          programs, static_cast<std::uint8_t>(kMaxShadingPrograms), loaded) !=
      ShadingProgramRegistration::NotAddressable) {
    return 382;
  }
  if (register_shading_program(programs, 255U, loaded) !=
      ShadingProgramRegistration::NotAddressable) {
    return 383;
  }
  // The last id a key can carry, which is inside the table by one.
  if (register_shading_program(
          programs, static_cast<std::uint8_t>(kMaxShadingPrograms - 1U),
          loaded) != ShadingProgramRegistration::Registered) {
    return 384;
  }
  // A program that did not load leaves its id unregistered: an entry
  // holding nothing is how the flush knows to fall back, so claiming the
  // id with one would be indistinguishable from never registering.
  if (register_shading_program(programs, 5U, kInvalidShaderProgram) !=
      ShadingProgramRegistration::ProgramUnavailable) {
    return 385;
  }
  if (programs.shadingShaders[5] != kInvalidShaderProgram) {
    return 386;
  }
  // A second registration replaces, which is how a reauthored program
  // takes over its own id rather than needing a separate release.
  if (register_shading_program(programs, 5U, loaded) !=
      ShadingProgramRegistration::Registered) {
    return 387;
  }
  if (programs.shadingPrograms[5] != shader_device_program(loaded)) {
    return 388;
  }
  return 0;
}

/// EXPECTATION: the dx11 and dxil cooked profiles link every program
/// through the introspected entry with both spirv sidecars present, never
/// the plain entry. D3D uniform tables are incomplete — fxc and DXC both
/// strip the sampler of any texture read only via Load/texelFetch, which
/// silently disabled the deferred path on D3D (#301 hardware run) — so
/// the spirv table must stay the source of the parameter set.
int check_d3d_profile_links_with_spirv_sidecars(
    const char *profile, const char *(*profileFn)() noexcept) {
  using namespace engine::renderer;

  reset_backend_harness();
  clear_missing_uniforms();
  for (const char *fileName : kShaderFiles) {
    if (!write_profile_shader_file(fileName, profile, "// d3d stub\n")) {
      return 360;
    }
  }
  engine::tests::fake_device().cooked_program_profile = profileFn;
  engine::tests::fake_device().create_program_binary_introspected =
      &fake_create_program_binary_introspected;
  reset_link_counters();

  int result = 0;
  if (!initialize_backend()) {
    result = 361;
  } else if (!deferred_lighting_builds()) {
    result = 362;
  } else if (g_introspectedLinks == 0U) {
    result = 363; // D3D fell back to the plain, table-stripped entry
  } else if (g_introspectedMissingMeta != 0U) {
    result = 364; // a link ran without its spirv sidecar bytes
  } else if (g_plainLinks != 0U) {
    result = 365;
  }

  engine::tests::fake_device().cooked_program_profile = &fake_cooked_profile;
  engine::tests::fake_device().create_program_binary_introspected = nullptr;
  return result;
}

/// EXPECTATION: the metal cooked profile links through the plain entry.
/// A Metal binary's uniform table lists every sampler, the fetch-only ones
/// included (engine_unit_shader_cook checks the cooked bytes), so it needs
/// no spirv sidecar; linking it through the introspected entry would read
/// sidecars a metal-only install need not ship.
int check_metal_profile_links_without_sidecars() {
  using namespace engine::renderer;

  reset_backend_harness();
  clear_missing_uniforms();
  for (const char *fileName : kShaderFiles) {
    if (!write_profile_shader_file(fileName, "metal", "// msl stub\n")) {
      return 370;
    }
  }
  engine::tests::fake_device().cooked_program_profile =
      &fake_cooked_profile_metal;
  engine::tests::fake_device().create_program_binary_introspected =
      &fake_create_program_binary_introspected;
  reset_link_counters();

  int result = 0;
  if (!initialize_backend()) {
    result = 371;
  } else if (!deferred_lighting_builds()) {
    result = 372;
  } else if (g_plainLinks == 0U) {
    result = 373;
  } else if (g_introspectedLinks != 0U) {
    result = 374; // metal took the sidecar path
  }

  engine::tests::fake_device().cooked_program_profile = &fake_cooked_profile;
  engine::tests::fake_device().create_program_binary_introspected = nullptr;
  return result;
}

std::uint32_t g_arrayTextureRequests = 0U;

/// Counts Tex2DArray descriptors, then creates through the shared fake.
engine::renderer::DeviceTextureHandle
counting_create_texture(const engine::renderer::TextureDesc &desc) noexcept {
  if (desc.kind == engine::renderer::TextureKind::Tex2DArray) {
    ++g_arrayTextureRequests;
  }
  return engine::tests::fake::create_texture(desc);
}

/// The shadow families the backend's maps and the shadows row's programs,
/// built as the frame pass set builds them, let draw.
engine::renderer::ShadowFamilies shadow_families_drawn() noexcept {
  using namespace engine::renderer;
  ShadowPrograms shadows{};
  static_cast<void>(init_shadow_programs(shadows, render_device()));
  const ShadowFamilies ready = shadow_families_ready(shadows, backend_state());
  release_shadow_programs(shadows, render_device());
  return ready;
}

/// EXPECTATION (#690): a device without texture arrays (bgfx under
/// Emscripten) is never asked for one, and still gets cascade, spot and
/// point shadows: the cascade and spot sets are 2-D depth atlases. On base
/// both sets stayed off on such a device, so the web page drew none.
int check_no_texture_arrays_keeps_every_shadow_set() {
  using namespace engine::renderer;

  reset_backend_harness();
  clear_missing_uniforms();
  RenderDevice &device = engine::tests::fake_device();
  device.caps.textureArrays = false;
  device.create_texture = &counting_create_texture;
  g_arrayTextureRequests = 0U;

  int result = 0;
  if (!initialize_backend()) {
    result = 380;
  } else if (g_arrayTextureRequests != 0U) {
    result = 381;
  } else {
    const ShadowFamilies ready = shadow_families_drawn();
    if (!ready.directional || !ready.spot) {
      result = 382;
    } else if ((backend_state().shadowState.atlases[0].depthTexture ==
                kInvalidDeviceTexture) ||
               (backend_state().spotShadowState.depthAtlasTexture ==
                kInvalidDeviceTexture)) {
      result = 383;
    } else if (!ready.point) {
      result = 384;
    }
  }

  device.caps.textureArrays = true;
  device.create_texture = &engine::tests::fake::create_texture;
  return result;
}

} // namespace

namespace engine::renderer {

bool initialize_gpu_profiler() noexcept { return true; }

void shutdown_gpu_profiler() noexcept {}

void destroy_scene_capture_targets(BackendState &,
                                   const RenderDevice *) noexcept {}

void destroy_reflection_probe_resources(BackendState &) noexcept {}

} // namespace engine::renderer

/// Runs this executable or test program.
int main() {
  if (!engine::core::initialize_logging()) {
    return 400;
  }
  if (!engine::core::initialize_cvars()) {
    engine::core::shutdown_logging();
    return 401;
  }
  if (!engine::core::initialize_vfs()) {
    engine::core::shutdown_cvars();
    engine::core::shutdown_logging();
    return 402;
  }

  int result = 0;
  std::error_code ec{};
  std::filesystem::create_directories(std::string(kShaderDir) +
                                          "/bgfx/cooked",
                                      ec);
  if (ec) {
    result = 403;
  }
  if ((result == 0) && !engine::core::mount(kShaderMount, kShaderDir)) {
    result = 404;
  }
  if (result == 0) {
    for (const char *fileName : kShaderFiles) {
      if (!write_shader_file(fileName, "// stub\n")) {
        result = 405;
        break;
      }
    }
  }

  if (result == 0) {
    configure_fake_device();
    engine::renderer::set_shader_root_path(kShaderMount);
    result = check_init_with_missing_required_uniform();
  }
  if (result == 0) {
    result = check_settings_table_matches_registered_cvars();
  }
  if (result == 0) {
    result = check_reload_transitions();
  }
  if (result == 0) {
    result = check_deferred_survives_optimized_out_uniforms();
  }
  if (result == 0) {
    result = check_shading_programs_follow_a_reload();
  }
  if (result == 0) {
    result = check_registration_refuses_what_cannot_be_drawn();
  }
  if (result == 0) {
    result = check_d3d_profile_links_with_spirv_sidecars(
        "dx11", &fake_cooked_profile_dx11);
  }
  if (result == 0) {
    result = check_d3d_profile_links_with_spirv_sidecars(
        "dxil", &fake_cooked_profile_dxil);
  }
  if (result == 0) {
    result = check_metal_profile_links_without_sidecars();
  }
  if (result == 0) {
    result = check_no_texture_arrays_keeps_every_shadow_set();
  }

  std::filesystem::remove_all(kShaderDir, ec);
  engine::core::shutdown_vfs();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  // Every code in this suite is above 255 and a process exit status
  // carries only the low byte, so the status a runner reports is not the
  // code written here. Printing both keeps a failure greppable.
  if (result != 0) {
    std::fprintf(stderr,
                 "command_buffer_reload_contract_test: failed with code %d "
                 "(the exit status shows %d)\n",
                 result, result & 0xFF);
  }
  return result;
}
