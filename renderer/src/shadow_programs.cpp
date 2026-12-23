// Implements the shadows row's setup, reload and release: loading the
// cascade/spot and point depth programs, their skinned and MASKED
// variants, re-resolving them after a shader reload, and destroying them.

#include "shadow_programs.h"

#include "command_buffer_init_internal.h"

#include "engine/core/logging.h"
#include "engine/renderer/shader_system.h"

#include <cstdio>

namespace engine::renderer {

namespace {

bool resolve_depth(ShadowDepthProgram &depth,
                   const RenderDevice *dev) noexcept {
  depth.program = shader_device_program(depth.shader);
  if (depth.program == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  depth.lightMvpLoc = required_param(&ok, dev, depth.program, "u_lightMVP");
  // u_modelMatrix, not u_model: bgfx reserves the latter.
  depth.modelLoc = dev->shader_param(depth.program, "u_modelMatrix");
  return ok;
}

bool resolve_point(PointShadowDepthProgram &point,
                   const RenderDevice *dev) noexcept {
  point.program = shader_device_program(point.shader);
  const DeviceProgramHandle prog = point.program;
  if (prog == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  point.lightMvpLoc = required_param(&ok, dev, prog, "u_lightMVP");
  point.modelLoc = required_param(&ok, dev, prog, "u_modelMatrix");
  point.lightPosLoc = required_param(&ok, dev, prog, "u_lightPos");
  point.farPlaneLoc = required_param(&ok, dev, prog, "u_farPlane");
  return ok;
}

bool resolve_skinned(SkinnedShadowDepthProgram &skinned,
                     const RenderDevice *dev) noexcept {
  skinned.program = shader_device_program(skinned.shader);
  const DeviceProgramHandle prog = skinned.program;
  if (prog == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  skinned.lightMvpLoc = required_param(&ok, dev, prog, "u_lightMVP");
  skinned.bonesParam = dev->shader_param(prog, "uBones");
  ok = ok && skinned.bonesParam.valid();
  // A skinned caster checks the program, not a flag.
  if (!ok) {
    skinned.program = kInvalidDeviceProgram;
  }
  return ok;
}

/// One MASKED variant: the depth program it is built from, whether that
/// is the point one or SKINNED too, and the casters that keep full
/// silhouettes without it.
struct MaskedVariant final {
  const char *vert = nullptr;
  const char *frag = nullptr;
  bool point = false;
  bool skinned = false;
  const char *family = nullptr;
};

constexpr MaskedVariant kStaticMasked{"shadow_depth.vert", "shadow_depth.frag",
                                      false, false, "materials"};
constexpr MaskedVariant kSkinnedMasked{"shadow_depth.vert", "shadow_depth.frag",
                                       false, true, "skinned materials"};
constexpr MaskedVariant kPointMasked{"shadow_depth_point.vert",
                                     "shadow_depth_point.frag", true, false,
                                     "materials under point lights"};

/// Resolves one MASKED program's interface. REQUIRED: the light MVP and
/// the mask, cutoff and UV transform; the point variant's model matrix,
/// light position and far plane; the skinned variant's bone palette. No
/// OPTIONAL uniforms.
bool resolve_masked_program(MaskedShadowProgram &masked,
                            const RenderDevice *dev,
                            const MaskedVariant &variant) noexcept {
  masked.program = shader_device_program(masked.shaderHandle);
  const DeviceProgramHandle prog = masked.program;
  if (prog == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  masked.lightMvpLoc = required_param(&ok, dev, prog, "u_lightMVP");
  masked.opacityMaskLoc = required_param(&ok, dev, prog, "s_opacityMask");
  masked.alphaCutoffLoc = required_param(&ok, dev, prog, "u_alphaCutoff");
  masked.uvTilingLoc = required_param(&ok, dev, prog, "u_uvTiling");
  masked.uvOffsetLoc = required_param(&ok, dev, prog, "u_uvOffset");
  if (variant.point) {
    masked.modelLoc = required_param(&ok, dev, prog, "u_modelMatrix");
    masked.lightPosLoc = required_param(&ok, dev, prog, "u_lightPos");
    masked.farPlaneLoc = required_param(&ok, dev, prog, "u_farPlane");
  }
  if (variant.skinned) {
    masked.bonesParam = dev->shader_param(prog, "uBones");
    ok = ok && masked.bonesParam.valid();
  }
  if (!ok) {
    masked.program = kInvalidDeviceProgram;
  }
  return ok;
}

/// Loads and resolves one MASKED program; on failure nothing is kept and
/// the variant's family keeps casting full silhouettes.
void load_masked_program(MaskedShadowProgram &masked, const RenderDevice *dev,
                         const MaskedVariant &variant) noexcept {
  const ShaderDefine defines[] = {{"MASKED", "1"}, {"SKINNED", "1"}};
  masked.shaderHandle = load_configured_shader_variant(
      variant.vert, variant.frag, defines, variant.skinned ? 2U : 1U);
  if (resolve_masked_program(masked, dev, variant)) {
    return;
  }
  if (masked.shaderHandle != kInvalidShaderProgram) {
    destroy_shader_program(masked.shaderHandle);
  }
  masked = MaskedShadowProgram{};
  char message[160] = {};
  std::snprintf(message, sizeof(message),
                "alpha-mask shadow shader not available — mask-mode %s "
                "cast full-silhouette shadows",
                variant.family);
  core::log_message(core::LogLevel::Warning, "renderer", message);
}

/// Re-resolves one loaded MASKED program after a shader reload.
void refresh_masked_program(MaskedShadowProgram &masked,
                            const RenderDevice *dev,
                            const MaskedVariant &variant) noexcept {
  if ((masked.shaderHandle == kInvalidShaderProgram) ||
      resolve_masked_program(masked, dev, variant)) {
    return;
  }
  char message[176] = {};
  std::snprintf(message, sizeof(message),
                "alpha-mask shadow variant lost required state on shader "
                "reload — mask-mode %s cast full-silhouette shadows",
                variant.family);
  core::log_message(core::LogLevel::Warning, "renderer", message);
}

void release_masked_program(MaskedShadowProgram &masked) noexcept {
  if (masked.shaderHandle != kInvalidShaderProgram) {
    destroy_shader_program(masked.shaderHandle);
  }
  masked = MaskedShadowProgram{};
}

/// Loads `shader` from `vert` and `frag` and resolves it with `resolve`;
/// a program that loads but lacks a required parameter is destroyed, so
/// its handle reads invalid. False, with `missing` logged as a Warning
/// when the program did not load at all.
template <typename Program, bool (*Resolve)(Program &, const RenderDevice *)>
bool load_depth_program(Program &program, const RenderDevice *dev,
                        const char *vert, const char *frag,
                        const char *missing) noexcept {
  program.shader = load_configured_shader_program(vert, frag);
  if (program.shader == kInvalidShaderProgram) {
    core::log_message(core::LogLevel::Warning, "renderer", missing);
    return false;
  }
  if (Resolve(program, dev)) {
    return true;
  }
  destroy_shader_program(program.shader);
  program = Program{};
  return false;
}

/// The SKINNED depth variant, which only needs the depth family: a
/// skinned mesh casts from its pose whichever path lights it. Palettes
/// upload as plain mat4 arrays, so a device without them casts bind-pose
/// shadows.
void load_skinned(ShadowPrograms &programs, const RenderDevice *dev) noexcept {
  if (!programs.depthAvailable || (dev->set_param_mat4_array == nullptr)) {
    return;
  }
  const ShaderDefine skinnedDefine{"SKINNED", "1"};
  SkinnedShadowDepthProgram &skinned = programs.skinned;
  skinned.shader = load_configured_shader_variant(
      "shadow_depth.vert", "shadow_depth.frag", &skinnedDefine, 1U);
  if (resolve_skinned(skinned, dev)) {
    return;
  }
  if (skinned.shader != kInvalidShaderProgram) {
    destroy_shader_program(skinned.shader);
  }
  skinned = SkinnedShadowDepthProgram{};
  core::log_message(core::LogLevel::Warning, "renderer",
                    "skinned shadow shader not available — skinned "
                    "meshes cast bind-pose shadows");
}

/// Which INSTANCE_LIST program: its stages and whether it is the point
/// family's.
struct ListedVariant final {
  const char *vertex;
  const char *fragment;
  bool point;
};

constexpr ListedVariant kListedDepth{"shadow_depth.vert", "shadow_depth.frag",
                                     false};
constexpr ListedVariant kListedPoint{"shadow_depth_point.vert",
                                     "shadow_depth_point.frag", true};

/// Resolves an instance-list program's interface; false, the program
/// invalid, when a required parameter is gone.
bool resolve_listed(ListedShadowProgram &listed, const RenderDevice *dev,
                    const ListedVariant &variant) noexcept {
  listed.program = shader_device_program(listed.shader);
  if (listed.program == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  listed.lightMvpLoc = required_param(&ok, dev, listed.program, "u_lightMVP");
  listed.listLoc = required_param(&ok, dev, listed.program, "u_instanceList");
  if (variant.point) {
    listed.lightPosLoc = required_param(&ok, dev, listed.program, "u_lightPos");
    listed.farPlaneLoc = required_param(&ok, dev, listed.program, "u_farPlane");
  }
  if (!ok) {
    listed.program = kInvalidDeviceProgram;
  }
  return ok;
}

/// An INSTANCE_LIST variant, loaded where its family came up and the device
/// draws from the lists its culls write; without it a GPU instance set's
/// casters draw as draw commands into that family's maps.
void load_listed(ListedShadowProgram &listed, const RenderDevice *dev,
                 const ListedVariant &variant) noexcept {
  if (!dev->caps.drawIndirect) {
    return;
  }
  const ShaderDefine listDefine{"INSTANCE_LIST", "1"};
  listed.shader = load_configured_shader_variant(
      variant.vertex, variant.fragment, &listDefine, 1U);
  if ((listed.shader != kInvalidShaderProgram) &&
      resolve_listed(listed, dev, variant)) {
    return;
  }
  if (listed.shader != kInvalidShaderProgram) {
    destroy_shader_program(listed.shader);
  }
  listed = ListedShadowProgram{};
  core::log_message(core::LogLevel::Warning, "renderer",
                    "instance-list shadow shader not available — instance "
                    "sets cast through draw commands");
}

/// Re-resolves an instance-list variant after a shader reload.
void refresh_listed(ListedShadowProgram &listed, const RenderDevice *dev,
                    const ListedVariant &variant) noexcept {
  if (listed.shader != kInvalidShaderProgram) {
    static_cast<void>(resolve_listed(listed, dev, variant));
  }
}

/// The alpha-mask variants, for whichever families came up.
void load_masked(ShadowPrograms &programs, const RenderDevice *dev) noexcept {
  if (programs.depthAvailable) {
    load_masked_program(programs.masked, dev, kStaticMasked);
  }
  if (programs.skinned.program != kInvalidDeviceProgram) {
    load_masked_program(programs.skinnedMasked, dev, kSkinnedMasked);
  }
  if (programs.pointAvailable) {
    load_masked_program(programs.pointMasked, dev, kPointMasked);
  }
}

} // namespace

bool init_shadow_programs(ShadowPrograms &programs,
                          const RenderDevice *dev) noexcept {
  if (dev == nullptr) {
    return false;
  }
  programs.depthAvailable =
      load_depth_program<ShadowDepthProgram, &resolve_depth>(
          programs.depth, dev, "shadow_depth.vert", "shadow_depth.frag",
          "shadow depth shader not available — shadows disabled");
  programs.pointAvailable =
      load_depth_program<PointShadowDepthProgram, &resolve_point>(
          programs.point, dev, "shadow_depth_point.vert",
          "shadow_depth_point.frag",
          "point shadow shader not available — disabled");
  load_skinned(programs, dev);
  if (programs.depthAvailable) {
    load_listed(programs.listed, dev, kListedDepth);
  }
  if (programs.pointAvailable) {
    load_listed(programs.pointListed, dev, kListedPoint);
  }
  load_masked(programs, dev);
  return true;
}

bool resolve_shadow_programs(ShadowPrograms &programs,
                             const RenderDevice *dev) noexcept {
  if (dev == nullptr) {
    return false;
  }
  recompute_availability(&programs.depthAvailable,
                         (programs.depth.shader != kInvalidShaderProgram) &&
                             resolve_depth(programs.depth, dev),
                         true, "cascade and spot shadows");
  recompute_availability(&programs.pointAvailable,
                         (programs.point.shader != kInvalidShaderProgram) &&
                             resolve_point(programs.point, dev),
                         true, "point shadows");
  refresh_listed(programs.listed, dev, kListedDepth);
  refresh_listed(programs.pointListed, dev, kListedPoint);
  if ((programs.skinned.shader != kInvalidShaderProgram) &&
      !resolve_skinned(programs.skinned, dev)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "skinned shadow variant lost required state on shader "
                      "reload — skinned meshes cast bind-pose shadows");
  }
  refresh_masked_program(programs.masked, dev, kStaticMasked);
  refresh_masked_program(programs.skinnedMasked, dev, kSkinnedMasked);
  refresh_masked_program(programs.pointMasked, dev, kPointMasked);
  return true;
}

void release_shadow_programs(ShadowPrograms &programs,
                             const RenderDevice *) noexcept {
  for (const ShaderProgramHandle shader :
       {programs.depth.shader, programs.point.shader, programs.skinned.shader,
        programs.listed.shader, programs.pointListed.shader}) {
    if (shader != kInvalidShaderProgram) {
      destroy_shader_program(shader);
    }
  }
  release_masked_program(programs.masked);
  release_masked_program(programs.skinnedMasked);
  release_masked_program(programs.pointMasked);
  programs = ShadowPrograms{};
}

} // namespace engine::renderer
