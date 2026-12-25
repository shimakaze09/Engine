// Implements the shadows row's setup, reload and release: loading the depth
// programs of the cascade and spot maps and of the point maps, one per kind
// of caster, re-resolving them after a shader reload, and destroying them.

#include "shadow_programs.h"

#include "command_buffer_init_internal.h"
#include "shader_defines.h"

#include "engine/core/logging.h"
#include "engine/renderer/shader_system.h"

#include <array>
#include <cstddef>
#include <cstdio>

namespace engine::renderer {

namespace {

/// The two stages a family's programs are built from, whether its maps hold
/// the distance to the light, and what the family draws.
struct FamilyStages final {
  const char *vertex;
  const char *fragment;
  bool point;
  const char *draws;
};
constexpr FamilyStages kDepthStages{"shadow_depth.vert", "shadow_depth.frag",
                                    false, "cascade and spot shadows"};
constexpr FamilyStages kPointStages{"shadow_depth_point.vert",
                                    "shadow_depth_point.frag", true,
                                    "point shadows"};

/// What sets a kind of caster apart from a plain one.
struct CasterTraits final {
  bool skinned = false;
  bool masked = false;
  bool listed = false;
};

/// A kind of caster beside the plain one: the program that draws it, and what
/// becomes of such casters without that.
struct CasterKind final {
  ShadowCasterProgram ShadowMapPrograms::*program;
  CasterTraits traits;
  const char *without;
};
constexpr std::array<CasterKind, 4> kCasterKinds = {{
    {&ShadowMapPrograms::skinned,
     {.skinned = true},
     "posed meshes cast their rest pose"},
    {&ShadowMapPrograms::masked,
     {.masked = true},
     "mask-mode materials cast full silhouettes"},
    {&ShadowMapPrograms::skinnedMasked,
     {.skinned = true, .masked = true},
     "posed meshes with mask-mode materials cast full silhouettes"},
    {&ShadowMapPrograms::listed,
     {.listed = true},
     "instance sets cast through draw commands"},
}};

/// Whether the device can draw such casters at all: a palette goes up as a
/// matrix array, and an instance set draws from the list its cull wrote.
bool device_draws(const RenderDevice *dev,
                  const CasterTraits &traits) noexcept {
  return (!traits.skinned || (dev->set_param_mat4_array != nullptr)) &&
         (!traits.listed || dev->caps.drawIndirect);
}

/// Finds what `program`'s linked shader reads: the parameters its family and
/// its kind of caster declare, each REQUIRED. False, the program invalid, when
/// it did not link or lacks one.
bool resolve_program(ShadowCasterProgram &program, const RenderDevice *dev,
                     const FamilyStages &stages,
                     const CasterTraits &traits) noexcept {
  const ShaderProgramHandle shader = program.shader;
  program = ShadowCasterProgram{};
  program.shader = shader;
  const DeviceProgramHandle linked = shader_device_program(shader);
  if (linked == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  const auto required = [&ok, dev, linked](const char *name) noexcept {
    return required_param(&ok, dev, linked, name);
  };
  program.viewProjection = required("u_lightViewProjection");
  if (traits.listed) {
    program.instanceList = required("u_instanceList");
  } else {
    // u_modelMatrix, not u_model: bgfx reserves the latter.
    program.model = required("u_modelMatrix");
    program.wind = required("u_casterWind");
  }
  if (traits.skinned) {
    program.bones = required("uBones");
  }
  if (traits.masked) {
    program.opacityMask = required("s_opacityMask");
    program.alphaCutoff = required("u_alphaCutoff");
    program.uvTiling = required("u_uvTiling");
    program.uvOffset = required("u_uvOffset");
  }
  if (stages.point) {
    program.lightPosition = required("u_lightPos");
    program.farPlane = required("u_farPlane");
  }
  program.program = ok ? linked : kInvalidDeviceProgram;
  return ok;
}

void release_program(ShadowCasterProgram &program) noexcept {
  if (program.shader != kInvalidShaderProgram) {
    destroy_shader_program(program.shader);
  }
  program = ShadowCasterProgram{};
}

/// Loads and resolves one program; on failure nothing of it is kept.
bool load_program(ShadowCasterProgram &program, const RenderDevice *dev,
                  const FamilyStages &stages,
                  const CasterTraits &traits) noexcept {
  std::array<ShaderDefine, 3> defines{};
  std::size_t count = 0U;
  if (traits.masked) {
    defines[count++] = kMaskedDefine;
  }
  if (traits.skinned) {
    defines[count++] = kSkinnedDefine;
  }
  if (traits.listed) {
    defines[count++] = kInstanceListDefine;
  }
  program.shader = load_configured_shader_variant(
      stages.vertex, stages.fragment, defines.data(), count);
  if (resolve_program(program, dev, stages, traits)) {
    return true;
  }
  release_program(program);
  return false;
}

/// Says which casters go without their program, and what they do instead.
void warn_without(const FamilyStages &stages, const CasterKind &kind) noexcept {
  char message[176] = {};
  std::snprintf(message, sizeof(message), "%s variant not available for %s: %s",
                stages.vertex, stages.draws, kind.without);
  core::log_message(core::LogLevel::Warning, "renderer", message);
}

void load_family(ShadowMapPrograms &family, const RenderDevice *dev,
                 const FamilyStages &stages) noexcept {
  family.available = load_program(family.plain, dev, stages, {});
  if (!family.available) {
    char message[128] = {};
    std::snprintf(message, sizeof(message), "%s not available: no %s",
                  stages.vertex, stages.draws);
    core::log_message(core::LogLevel::Warning, "renderer", message);
    return;
  }
  for (const CasterKind &kind : kCasterKinds) {
    if (device_draws(dev, kind.traits) &&
        !load_program(family.*kind.program, dev, stages, kind.traits)) {
      warn_without(stages, kind);
    }
  }
}

/// Re-resolves a family's loaded programs after a shader reload.
void refresh_family(ShadowMapPrograms &family, const RenderDevice *dev,
                    const FamilyStages &stages) noexcept {
  recompute_availability(&family.available,
                         (family.plain.shader != kInvalidShaderProgram) &&
                             resolve_program(family.plain, dev, stages, {}),
                         true, stages.draws);
  for (const CasterKind &kind : kCasterKinds) {
    ShadowCasterProgram &program = family.*kind.program;
    if ((program.shader != kInvalidShaderProgram) &&
        !resolve_program(program, dev, stages, kind.traits)) {
      warn_without(stages, kind);
    }
  }
}

void release_family(ShadowMapPrograms &family) noexcept {
  release_program(family.plain);
  for (const CasterKind &kind : kCasterKinds) {
    release_program(family.*kind.program);
  }
  family.available = false;
}

} // namespace

bool init_shadow_programs(ShadowPrograms &programs,
                          const RenderDevice *dev) noexcept {
  if (dev == nullptr) {
    return false;
  }
  load_family(programs.depth, dev, kDepthStages);
  load_family(programs.point, dev, kPointStages);
  return true;
}

bool resolve_shadow_programs(ShadowPrograms &programs,
                             const RenderDevice *dev) noexcept {
  if (dev == nullptr) {
    return false;
  }
  refresh_family(programs.depth, dev, kDepthStages);
  refresh_family(programs.point, dev, kPointStages);
  return true;
}

void release_shadow_programs(ShadowPrograms &programs,
                             const RenderDevice *) noexcept {
  release_family(programs.depth);
  release_family(programs.point);
  programs = ShadowPrograms{};
}

} // namespace engine::renderer
