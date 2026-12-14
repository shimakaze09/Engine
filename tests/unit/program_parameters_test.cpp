// Verifies shading programs' declared parameters and materials' parameter
// blocks (renderer/include/engine/renderer/program_parameters.h, #899): a
// program declares values and a texture outside the physically based
// set; a block holds a material's values for them; and the forward
// flush's material upload (upload_forward_material) sends each declared
// value, the block's or else the default, and binds each declared
// texture on its material unit, for that program's draws only. A
// declaration past either cap, an empty or repeated name, or an
// unaddressable program is refused, naming why, with the earlier
// declaration kept; a released block's handle goes stale.

#include "engine/renderer/program_parameters.h"

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "engine/core/logging.h"
#include "engine/renderer/command_buffer_builder.h"
#include "engine/renderer/render_device.h"
#include "forward_programs_state.h"

#include "../fake_render_device.h"
#include "../test_harness.h"

#include <array>
#include <cstring>
#include <string>
#include <vector>

namespace {

namespace r = engine::renderer;
using engine::math::Vec4;

engine::tests::TestContext g_tests;

std::vector<std::string> g_errors;

void capture(engine::core::LogLevel level, const char *, const char *message,
             void *) noexcept {
  if (level == engine::core::LogLevel::Error) {
    g_errors.emplace_back(message);
  }
}

constexpr std::uint8_t kRimProgram = 5U;
constexpr r::DeviceProgramHandle kRimDeviceProgram{55U};

/// Each name the rim program declares resolves to a token of its own.
const char *const kNames[] = {"u_rimColor", "u_rimPower", "u_ramp"};

r::ShaderParam fake_shader_param(r::DeviceProgramHandle program,
                                 const char *name) noexcept {
  if (program != kRimDeviceProgram) {
    return r::ShaderParam{};
  }
  for (std::uint16_t i = 0U; i < 3U; ++i) {
    if (std::strcmp(kNames[i], name) == 0) {
      return r::ShaderParam{static_cast<std::uint16_t>(100U + i)};
    }
  }
  return r::ShaderParam{};
}

/// What the device was sent through the rim program's tokens.
struct Sent final {
  Vec4 rimColor = Vec4(-1.0F, -1.0F, -1.0F, -1.0F);
  float rimPower = -1.0F;
  int rampUnit = -1;
  r::DeviceTextureHandle unit0{};
  int uploads = 0;
};
Sent g_sent{};

void fake_vec4(r::ShaderParam param, const float *v) noexcept {
  if (param == r::ShaderParam{100U}) {
    g_sent.rimColor = Vec4(v[0], v[1], v[2], v[3]);
    ++g_sent.uploads;
  }
}
void fake_f32(r::ShaderParam param, float v) noexcept {
  if (param == r::ShaderParam{101U}) {
    g_sent.rimPower = v;
    ++g_sent.uploads;
  }
}
void fake_i32(r::ShaderParam param, int v) noexcept {
  if (param == r::ShaderParam{102U}) {
    g_sent.rampUnit = v;
    ++g_sent.uploads;
  }
}
void fake_bind_texture(std::uint32_t slot,
                       r::DeviceTextureHandle texture) noexcept {
  if (slot == 0U) {
    g_sent.unit0 = texture;
  }
}

void install_device() noexcept {
  engine::tests::reset_fake_device();
  r::RenderDevice &device = engine::tests::fake_device();
  device.shader_param = &fake_shader_param;
  device.set_param_vec4 = &fake_vec4;
  device.set_param_f32 = &fake_f32;
  device.set_param_i32 = &fake_i32;
  device.bind_texture_slot = &fake_bind_texture;
}

void check_registration() noexcept {
  const std::array<r::ProgramParameter, 3> rim{{
      {"u_rimColor", r::ProgramParameterType::Vec4, Vec4(1.0F, 1.0F, 1.0F, 1.0F)},
      {"u_rimPower", r::ProgramParameterType::Float, Vec4(2.0F, 0.0F, 0.0F, 0.0F)},
      {"u_ramp", r::ProgramParameterType::Texture, Vec4()},
  }};
  g_tests.check(r::register_program_parameters(r::program_parameter_store(), kRimProgram, rim) ==
                        r::ProgramParametersResult::Registered &&
                    (r::program_parameter_count(r::program_parameter_store(), kRimProgram) == 3U),
                "a program declares a value, a scalar and a texture");

  std::array<r::ProgramParameter, r::kMaxProgramParameters + 1U> tooMany{};
  std::array<std::string, r::kMaxProgramParameters + 1U> names{};
  for (std::size_t i = 0U; i < tooMany.size(); ++i) {
    names[i] = "u_p" + std::to_string(i);
    tooMany[i].name = names[i].c_str();
  }
  g_errors.clear();
  g_tests.check(r::register_program_parameters(r::program_parameter_store(), kRimProgram, tooMany) ==
                        r::ProgramParametersResult::TooManyParameters &&
                    !g_errors.empty() &&
                    (g_errors.back().find("more parameters") !=
                     std::string::npos),
                "one parameter past the cap is refused and reported");
  g_tests.check(r::register_program_parameters(r::program_parameter_store(), 
                    kRimProgram, std::span(tooMany).first(
                                     r::kMaxProgramParameters)) ==
                    r::ProgramParametersResult::Registered,
                "exactly the cap registers");
  g_tests.check(r::register_program_parameters(r::program_parameter_store(), kRimProgram, rim) ==
                    r::ProgramParametersResult::Registered,
                "and the rim declaration registers again over it");

  std::array<r::ProgramParameter, r::kMaxProgramTextures + 1U> textures{};
  for (std::size_t i = 0U; i < textures.size(); ++i) {
    textures[i].name = names[i].c_str();
    textures[i].type = r::ProgramParameterType::Texture;
  }
  const std::array<r::ProgramParameter, 2> repeated{{
      {"u_a", r::ProgramParameterType::Float, Vec4()},
      {"u_a", r::ProgramParameterType::Vec2, Vec4()},
  }};
  const std::array<r::ProgramParameter, 1> unnamed{{
      {"", r::ProgramParameterType::Float, Vec4()},
  }};
  g_tests.check((r::register_program_parameters(r::program_parameter_store(), kRimProgram, textures) ==
                 r::ProgramParametersResult::TooManyTextures) &&
                    (r::register_program_parameters(r::program_parameter_store(), kRimProgram, repeated) ==
                     r::ProgramParametersResult::DuplicateName) &&
                    (r::register_program_parameters(r::program_parameter_store(), kRimProgram, unnamed) ==
                     r::ProgramParametersResult::BadName) &&
                    (r::register_program_parameters(r::program_parameter_store(), 200U, rim) ==
                     r::ProgramParametersResult::NotAddressable),
                "too many textures, a repeated or empty name and an "
                "unaddressable program are refused");
  g_tests.check(r::program_parameter_count(r::program_parameter_store(), kRimProgram) == 3U,
                "a refusal keeps the earlier declaration");
}

/// An authored surface's textures (#1488) take units 5 and 6 in
/// declaration order, not the material units its wrapped pass samples,
/// and a third is refused.
void check_authored_surface_units() noexcept {
  constexpr std::uint8_t kAuthoredProgram = 40U;
  const std::array<r::ProgramParameter, 3> surface{{
      {"s_ramp", r::ProgramParameterType::Texture, Vec4()},
      {"u_band", r::ProgramParameterType::Float, Vec4()},
      {"s_tint", r::ProgramParameterType::Texture, Vec4()},
  }};
  r::ProgramParameterStore &store = r::program_parameter_store();
  g_tests.check(
      r::register_program_parameters(store, kAuthoredProgram, surface,
                                     r::kAuthoredSurfaceTextureUnits) ==
          r::ProgramParametersResult::Registered,
      "an authored surface's two textures register");
  const r::ProgramParameterLayout &layout = store.layouts[kAuthoredProgram];
  g_tests.check((layout.parameters[0].textureUnit == 5U) &&
                    (layout.parameters[2].textureUnit == 6U),
                "they take units 5 and 6 in declaration order");
  const std::array<r::ProgramParameter, 3> three{{
      {"s_a", r::ProgramParameterType::Texture, Vec4()},
      {"s_b", r::ProgramParameterType::Texture, Vec4()},
      {"s_c", r::ProgramParameterType::Texture, Vec4()},
  }};
  g_tests.check(
      r::register_program_parameters(store, kAuthoredProgram, three,
                                     r::kAuthoredSurfaceTextureUnits) ==
          r::ProgramParametersResult::TooManyTextures,
      "a third texture is refused");
  static_cast<void>(r::register_program_parameters(
      store, kAuthoredProgram, std::span<const r::ProgramParameter>{}));
}

/// One draw of program `programId` with `material`, through the forward
/// flush's material upload.
void upload(std::uint8_t programId, const r::Material &material) noexcept {
  r::BackendState backend{};
  r::ForwardPrograms programs{};
  programs.shadingPrograms[kRimProgram] = kRimDeviceProgram;
  backend.fallbackTexture2D = r::DeviceTextureHandle{7U};
  r::DrawCommand command{};
  command.sortKey.value =
      (static_cast<std::uint64_t>(programId) & r::kDrawKeyShadingModelMask)
      << r::kDrawKeyShadingModelShift;
  command.material = material;
  r::ForwardDrawBindings bindings{};
  g_sent = Sent{};
  r::upload_forward_material(r::pbr_forward_draw_program(programs), backend,
                             &engine::tests::fake_device(), command, &bindings);
}

void check_upload() noexcept {
  const r::MaterialParametersHandle block =
      r::create_material_parameters(r::program_parameter_store(), kRimProgram);
  g_tests.check(block.value != 0U, "a block is made for the program");
  g_tests.check(r::set_material_parameter(r::program_parameter_store(), block, "u_rimColor",
                                          Vec4(0.2F, 0.4F, 0.6F, 0.8F)) &&
                    !r::set_material_parameter(r::program_parameter_store(), block, "u_missing", Vec4()),
                "a declared value is set; an undeclared one is refused");
  r::Material material{};
  material.parameters = block;

  upload(kRimProgram, material);
  g_tests.check((g_sent.rimColor.x == 0.2F) && (g_sent.rimColor.y == 0.4F) &&
                    (g_sent.rimColor.z == 0.6F) && (g_sent.rimColor.w == 0.8F),
                "the block's value is uploaded");
  g_tests.check(g_sent.rimPower == 2.0F, "an unset value uploads its default");
  g_tests.check((g_sent.rampUnit == 0) &&
                    (g_sent.unit0 == r::DeviceTextureHandle{7U}),
                "an unset texture binds the fallback on its unit");

  upload(0U, material);
  g_tests.check(g_sent.uploads == 0,
                "a draw of another program uploads none of them");

  r::release_material_parameters(r::program_parameter_store(), block);
  g_tests.check((r::material_parameters(r::program_parameter_store(), block) == nullptr) &&
                    !r::set_material_parameter(r::program_parameter_store(), block, "u_rimColor", Vec4()),
                "a released block's handle is stale");
  upload(kRimProgram, material);
  g_tests.check((g_sent.rimColor.x == 1.0F) && (g_sent.rimPower == 2.0F),
                "a draw holding a stale block uploads the defaults");
}

} // namespace

int main() {
  static_cast<void>(engine::core::initialize_logging());
  if (!engine::core::log_register_sink(&capture, nullptr)) {
    return 2;
  }
  install_device();
  check_registration();
  check_authored_surface_units();
  check_upload();
  engine::core::log_unregister_sink(&capture, nullptr);
  engine::core::shutdown_logging();
  return g_tests.finish("program_parameters");
}
