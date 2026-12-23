// Implements the velocity pass's setup, reload and release, declared in
// velocity_pass.h; the pass itself is velocity_pass_flush.cpp.

#include "velocity_pass.h"

#include "command_buffer_init_internal.h"
#include "shader_defines.h"

#include "engine/core/logging.h"

namespace engine::renderer {

namespace {

/// Which parameters a program takes beyond the rigid set.
struct ProgramKind final {
  bool skinned = false;
  bool masked = false;
};

bool resolve_program(VelocityProgram &program, const RenderDevice *dev,
                     ProgramKind kind) noexcept {
  program.program = shader_device_program(program.shader);
  if (program.program == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  const DeviceProgramHandle p = program.program;
  program.model = required_param(&ok, dev, p, "uModel");
  program.view = required_param(&ok, dev, p, "uView");
  program.projection = required_param(&ok, dev, p, "uProjection");
  program.previousModel =
      required_param(&ok, dev, p, "u_velocityPreviousModel");
  program.viewProjection =
      required_param(&ok, dev, p, "u_velocityViewProjection");
  program.previousViewProjection =
      required_param(&ok, dev, p, "u_velocityPreviousViewProjection");
  program.foliage = required_param(&ok, dev, p, "u_velocityFoliage");
  program.time = required_param(&ok, dev, p, "u_velocityTime");
  program.inverseProjection =
      required_param(&ok, dev, p, "u_velocityInverseProjection");
  program.texel = required_param(&ok, dev, p, "u_velocityTexel");
  program.depthSampler = required_param(&ok, dev, p, "u_velocityDepth");
  if (kind.skinned) {
    program.bones = required_param(&ok, dev, p, "u_velocityBones");
  }
  if (kind.masked) {
    program.mask = required_param(&ok, dev, p, "s_velocityMask");
    program.alphaCutoff = required_param(&ok, dev, p, "u_alphaCutoff");
    program.uvTiling = required_param(&ok, dev, p, "u_uvTiling");
    program.uvOffset = required_param(&ok, dev, p, "u_uvOffset");
  }
  if (!ok) {
    program.program = kInvalidDeviceProgram;
  }
  return ok;
}

void release_program(VelocityProgram &program) noexcept {
  if (program.shader != kInvalidShaderProgram) {
    destroy_shader_program(program.shader);
  }
  program = VelocityProgram{};
}

} // namespace

bool init_velocity_pass(VelocityPassResources &pass,
                        const RenderDevice *dev) noexcept {
  pass.rigid.shader =
      load_configured_shader_program("velocity.vert", "velocity.frag");
  pass.skinned.shader = load_configured_shader_variant(
      "velocity.vert", "velocity.frag", &kSkinnedDefine, 1U);
  pass.rigidMasked.shader = load_configured_shader_variant(
      "velocity.vert", "velocity.frag", &kMaskedDefine, 1U);
  const ShaderDefine both[] = {kMaskedDefine, kSkinnedDefine};
  pass.skinnedMasked.shader = load_configured_shader_variant(
      "velocity.vert", "velocity.frag", both, 2U);
  static_cast<void>(resolve_velocity_pass(pass, dev));
  if (!pass.available) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "velocity pass: its program is unavailable; temporal "
                      "AA reprojects depth alone");
  } else if (pass.skinned.program == kInvalidDeviceProgram) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "velocity pass: its skinned program is unavailable; "
                      "temporal AA reprojects posed meshes by depth alone");
  }
  return true;
}

bool resolve_velocity_pass(VelocityPassResources &pass,
                           const RenderDevice *dev) noexcept {
  // A missing skinned or MASKED program only leaves the draws it would
  // have drawn to the depth reprojection; it does not take the pass down.
  static_cast<void>(resolve_program(pass.skinned, dev, {true, false}));
  static_cast<void>(resolve_program(pass.rigidMasked, dev, {false, true}));
  static_cast<void>(resolve_program(pass.skinnedMasked, dev, {true, true}));
  pass.available = resolve_program(pass.rigid, dev, {});
  return true;
}

void release_velocity_pass(VelocityPassResources &pass,
                           const RenderDevice *) noexcept {
  release_program(pass.rigid);
  release_program(pass.skinned);
  release_program(pass.rigidMasked);
  release_program(pass.skinnedMasked);
  pass = VelocityPassResources{};
}

void release_velocity_target(VelocityViewTarget &target,
                             const RenderDevice *dev) noexcept {
  if ((dev != nullptr) && (target.target.value != 0U)) {
    dev->destroy_render_target(target.target);
  }
  if ((dev != nullptr) && (target.texture != kInvalidDeviceTexture)) {
    dev->destroy_texture(target.texture);
  }
  target = VelocityViewTarget{};
}

} // namespace engine::renderer
