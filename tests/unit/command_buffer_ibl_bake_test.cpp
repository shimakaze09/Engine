// Verifies the IBL bake helpers against a fake render device (audit
// M-05): every ensure_* bake restores the device to the ambient scene
// state (back buffer bound, opaque-scene render state), a failed
// per-face render-target creation aborts the bake, destroys the staged
// cubemap, and leaves no cached success state, successful bakes destroy
// every transient face target they created, no bake starts on a frame
// a swapchain reset applies to, a bake lets go of a run of faces once
// rather than after each, since each bind opens one of the bounded views a
// frame holds (#1434), and each face is drawn the way lookups read it,
// whichever end of a picture the device keeps first (#1670).

#include "command_buffer_context.h"
#include "command_buffer_ibl.h"
#include "cube_lookup.h"
#include "engine/core/cvar.h"
#include "engine/math/mat4.h"
#include "engine/math/vec3.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

#include "../fake_render_device.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace engine::renderer {

// Link stub for the one sibling symbol the IBL TU references; the bake
// helpers under test never reach it.
void destroy_shader_program(ShaderProgramHandle) noexcept {}

namespace {

// The render state the bake last applied; the shared fake records the rest.
RenderState g_renderState{};
/// Binds the bake made, back buffer included: each opens a device view.
int g_binds = 0;

void fake_apply_render_state(const RenderState &state) noexcept {
  g_renderState = state;
}

void counting_bind(RenderTargetHandle target) noexcept {
  ++g_binds;
  tests::fake::bind_render_target(target);
}

/// The params both bakes' view and projection matrices resolve to.
constexpr ShaderParam kViewParam{30};
constexpr ShaderParam kProjectionParam{31};

/// The faces a bake drew, in order, each with the camera uploaded for it.
struct DrawnFaces final {
  struct Face final {
    CubeFace face = CubeFace::None;
    math::Mat4 camera{};
  };
  std::array<Face, 64> faces{};
  std::size_t count = 0U;
  /// The face behind each render target, by handle value.
  std::array<CubeFace, 256> faceOfTarget{};
  math::Mat4 view{};
  math::Mat4 projection{};
};
DrawnFaces g_drawnFaces{};

RenderTargetHandle
recording_create_render_target(const RenderTargetDesc &desc) noexcept {
  const RenderTargetHandle target = tests::fake::create_render_target(desc);
  if (target.value < g_drawnFaces.faceOfTarget.size()) {
    g_drawnFaces.faceOfTarget[target.value] = desc.colors[0].face;
  }
  return target;
}

void recording_set_mat4(ShaderParam param, const float *value) noexcept {
  if (param == kViewParam) {
    std::memcpy(&g_drawnFaces.view, value, sizeof(math::Mat4));
  } else if (param == kProjectionParam) {
    std::memcpy(&g_drawnFaces.projection, value, sizeof(math::Mat4));
  }
}

void recording_draw(DeviceGeometryHandle geometry, PrimitiveTopology topology,
                    std::int32_t first, std::int32_t count) noexcept {
  const std::uint32_t target = tests::fake_log().boundRenderTarget;
  if ((g_drawnFaces.count < g_drawnFaces.faces.size()) &&
      (target < g_drawnFaces.faceOfTarget.size())) {
    g_drawnFaces.faces[g_drawnFaces.count] = {
        g_drawnFaces.faceOfTarget[target],
        math::mul(g_drawnFaces.projection, g_drawnFaces.view)};
  }
  ++g_drawnFaces.count;
  tests::fake::draw(geometry, topology, first, count);
}

} // namespace

/// Records the face and the camera of every draw from here on.
void record_drawn_faces() noexcept {
  g_drawnFaces = DrawnFaces{};
  RenderDevice &device = tests::fake_device();
  device.create_render_target = &recording_create_render_target;
  device.set_param_mat4 = &recording_set_mat4;
  device.draw = &recording_draw;
}

/// Installs the device the IBL TU resolves through the shared seam.
void reset_fake_device() noexcept {
  g_renderState = RenderState{};
  g_binds = 0;
  tests::reset_fake_device();
  RenderDevice &device = tests::fake_device();
  device.create_texture = &tests::fake::create_texture;
  device.destroy_texture = &tests::fake::destroy_texture;
  device.create_render_target = &tests::fake::create_render_target;
  device.destroy_render_target = &tests::fake::destroy_render_target;
  device.bind_render_target = &counting_bind;
  device.apply_render_state = &fake_apply_render_state;
  device.bind_texture_slot = &tests::fake::bind_texture_slot;
  device.bind_program = &tests::fake::bind_program;
  device.set_param_i32 = &tests::fake::set_param_i32;
  device.set_param_f32 = &tests::fake::set_param_f32;
  device.set_param_mat4 = &tests::fake::set_param_mat4;
  device.set_viewport = &tests::fake::set_viewport;
  device.draw = &tests::fake::draw;
}

} // namespace engine::renderer

namespace {

using namespace engine::renderer;

int g_failures = 0;

#define CHECK(cond, msg)                                                       \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::fprintf(stderr, "FAIL: %s (line %d)\n", (msg), __LINE__);           \
      ++g_failures;                                                            \
    }                                                                          \
  } while (false)

/// Resets the fake device and returns a backend whose prefilter,
/// irradiance, and BRDF-LUT pipelines report available.
BackendState make_bake_backend() noexcept {
  reset_fake_device();
  BackendState backend{};
  backend.environmentPrefilterAvailable = true;
  backend.environmentPrefilterProgram = DeviceProgramHandle{7U};
  backend.environmentIrradianceAvailable = true;
  backend.environmentIrradianceProgram = DeviceProgramHandle{8U};
  backend.environmentBrdfLutAvailable = true;
  backend.environmentBrdfLutProgram = DeviceProgramHandle{9U};
  backend.skyboxGeometry = DeviceGeometryHandle{3U};
  backend.emptyGeometry = DeviceGeometryHandle{4U};
  return backend;
}

/// Asserts the fake device is back in the ambient scene state.
/// A skybox-style source: texture handle `texture` on device texture 5.
IblBakeSource bake_source(std::uint32_t texture,
                          std::uint32_t version = 0U) noexcept {
  IblBakeSource source{};
  source.cubemap = DeviceTextureHandle{5U};
  source.texture = TextureHandle{texture};
  source.version = version;
  return source;
}

void check_state_restored(const char *what) noexcept {
  CHECK(engine::tests::fake_log().boundRenderTarget == 0U, what);
  CHECK(g_renderState.depthTest == DepthTest::Less, "depth test restored");
  CHECK(g_renderState.depthWrite, "depth write restored");
  CHECK(g_renderState.blend == BlendMode::Disabled, "blend restored");
  CHECK(g_renderState.cull == CullMode::Back, "face culling restored");
  CHECK(engine::tests::fake_alive(engine::tests::FakeKind::RenderTarget) == 0,
        "every transient face target destroyed");
}

/// EXPECTATION (audit M-05): a successful prefilter bake draws every
/// face/mip and leaves no bake state on the device.
void test_prefilter_restores_state() noexcept {
  BackendState backend = make_bake_backend();
  const DeviceTextureHandle tex = ensure_prefiltered_environment(
      backend, render_device(), backend.skyEnvironment, bake_source(3U),
      ReflectionProbeBakeSettings{});
  CHECK(tex != kInvalidDeviceTexture, "prefilter bake succeeds");
  CHECK(backend.skyEnvironment.prefilteredTexture == tex,
        "prefilter result cached");
  CHECK(engine::tests::fake_log().draws > 0, "prefilter bake drew");
  check_state_restored("prefilter leaves the back buffer bound");
}

/// EXPECTATION (audit M-05): a failed face render-target creation aborts
/// the bake, destroys the staged cubemap, caches nothing, and still
/// restores device state.
void test_prefilter_target_failure_fails_clean() noexcept {
  BackendState backend = make_bake_backend();
  engine::tests::fake_log().failKinds =
      engine::tests::fake_kind_bit(engine::tests::FakeKind::RenderTarget);
  const DeviceTextureHandle tex = ensure_prefiltered_environment(
      backend, render_device(), backend.skyEnvironment, bake_source(3U),
      ReflectionProbeBakeSettings{});
  CHECK(tex == kInvalidDeviceTexture,
        "failed face target fails the prefilter bake");
  CHECK(backend.skyEnvironment.prefilteredTexture == kInvalidDeviceTexture,
        "no prefilter texture cached on failure");
  CHECK(engine::tests::fake_destroys(engine::tests::FakeKind::Texture) == 1,
        "staged cubemap destroyed");
  CHECK(engine::tests::fake_log().draws == 0, "no draws without a face target");
  check_state_restored("failed prefilter leaves the back buffer bound");
}

/// EXPECTATION (audit M-05): the irradiance bake has the same success and
/// failure contracts as the prefilter bake.
void test_irradiance_contracts() noexcept {
  BackendState backend = make_bake_backend();
  const DeviceTextureHandle tex = ensure_irradiance_environment(
      backend, render_device(), backend.skyEnvironment, bake_source(3U),
      ReflectionProbeBakeSettings{});
  CHECK(tex != kInvalidDeviceTexture, "irradiance bake succeeds");
  check_state_restored("irradiance leaves the back buffer bound");

  BackendState failing = make_bake_backend();
  engine::tests::fake_log().failKinds =
      engine::tests::fake_kind_bit(engine::tests::FakeKind::RenderTarget);
  const DeviceTextureHandle failed = ensure_irradiance_environment(
      failing, render_device(), failing.skyEnvironment, bake_source(3U),
      ReflectionProbeBakeSettings{});
  CHECK(failed == kInvalidDeviceTexture,
        "failed face target fails the irradiance bake");
  CHECK(failing.skyEnvironment.irradianceTexture == kInvalidDeviceTexture,
        "no irradiance texture cached on failure");
  CHECK(engine::tests::fake_destroys(engine::tests::FakeKind::Texture) == 1,
        "staged irradiance destroyed");
  check_state_restored("failed irradiance leaves the back buffer bound");
}

/// EXPECTATION (audit M-05): the BRDF LUT bake restores the ambient state
/// after rendering and keeps only the LUT texture.
void test_brdf_lut_restores_state() noexcept {
  BackendState backend = make_bake_backend();
  const DeviceTextureHandle tex =
      ensure_brdf_lut(backend, render_device(), ReflectionProbeBakeSettings{});
  CHECK(tex != kInvalidDeviceTexture, "brdf lut bake succeeds");
  CHECK(backend.brdfLutTexture == tex, "brdf lut cached");
  check_state_restored("brdf lut leaves the back buffer bound");
}

bool g_resetFrame = false;
bool fake_frame_applies_reset() noexcept { return g_resetFrame; }

/// EXPECTATION (#1212): no bake starts on a frame a swapchain reset applies
/// to, since a bake is rendered once and kept: nothing is drawn or cached,
/// and the next frame bakes. On base the bake ran and was kept.
void test_no_bake_on_a_reset_frame() noexcept {
  BackendState backend = make_bake_backend();
  engine::tests::fake_device().frame_applies_reset = &fake_frame_applies_reset;
  g_resetFrame = true;
  CHECK((ensure_brdf_lut(backend, render_device(),
                         ReflectionProbeBakeSettings{}) ==
         kInvalidDeviceTexture) &&
            (ensure_prefiltered_environment(
                 backend, render_device(), backend.skyEnvironment,
                 bake_source(3U),
                 ReflectionProbeBakeSettings{}) == kInvalidDeviceTexture) &&
            (ensure_irradiance_environment(
                 backend, render_device(), backend.skyEnvironment,
                 bake_source(3U),
                 ReflectionProbeBakeSettings{}) == kInvalidDeviceTexture) &&
            (engine::tests::fake_log().draws == 0),
        "a reset frame bakes nothing");
  g_resetFrame = false;
  CHECK((ensure_brdf_lut(backend, render_device(),
                         ReflectionProbeBakeSettings{}) !=
         kInvalidDeviceTexture) &&
            (ensure_prefiltered_environment(
                 backend, render_device(), backend.skyEnvironment,
                 bake_source(3U),
                 ReflectionProbeBakeSettings{}) != kInvalidDeviceTexture) &&
            (ensure_irradiance_environment(
                 backend, render_device(), backend.skyEnvironment,
                 bake_source(3U),
                 ReflectionProbeBakeSettings{}) != kInvalidDeviceTexture),
        "the next frame bakes all three");
}

/// A new environment whose device texture reuses the handle of the one it
/// replaced (bgfx recycles destroyed handles) is baked again rather than
/// served the old bake; the same environment again is served from the
/// cache.
void test_bake_cache_follows_the_environment() noexcept {
  BackendState backend = make_bake_backend();
  const DeviceTextureHandle first = ensure_prefiltered_environment(
      backend, render_device(), backend.skyEnvironment, bake_source(3U),
      ReflectionProbeBakeSettings{});
  const DeviceTextureHandle firstIrradiance = ensure_irradiance_environment(
      backend, render_device(), backend.skyEnvironment, bake_source(3U),
      ReflectionProbeBakeSettings{});
  const int drawsAfterFirst = engine::tests::fake_log().draws;
  CHECK(ensure_prefiltered_environment(backend, render_device(),
                                       backend.skyEnvironment, bake_source(3U),
                                       ReflectionProbeBakeSettings{}) == first,
        "the same environment is served from the cache");
  CHECK(engine::tests::fake_log().draws == drawsAfterFirst,
        "a cached bake draws nothing");

  // The texture slot's next generation: same device handle, new texture.
  const DeviceTextureHandle second = ensure_prefiltered_environment(
      backend, render_device(), backend.skyEnvironment, bake_source(3U + 8192U),
      ReflectionProbeBakeSettings{});
  const DeviceTextureHandle secondIrradiance = ensure_irradiance_environment(
      backend, render_device(), backend.skyEnvironment, bake_source(3U + 8192U),
      ReflectionProbeBakeSettings{});
  CHECK((second != kInvalidDeviceTexture) && (second != first),
        "a new environment on a reused device handle is prefiltered again");
  CHECK((secondIrradiance != kInvalidDeviceTexture) &&
            (secondIrradiance != firstIrradiance),
        "and its irradiance is convolved again");
  CHECK(engine::tests::fake_log().draws > drawsAfterFirst,
        "the new bakes drew");

  // A cubemap re-rendered in place keeps its handles and bumps its version.
  const int drawsAfterSecond = engine::tests::fake_log().draws;
  const DeviceTextureHandle third = ensure_prefiltered_environment(
      backend, render_device(), backend.skyEnvironment,
      bake_source(3U + 8192U, 1U), ReflectionProbeBakeSettings{});
  CHECK((third != kInvalidDeviceTexture) && (third != second),
        "new contents under the same handles are prefiltered again");
  CHECK(engine::tests::fake_log().draws > drawsAfterSecond,
        "the re-rendered source's bake drew");
}

/// A bake binds each face it draws once and lets go of each run of six
/// faces once, then restores the scene state: on base every face was let
/// go of alone, which spent a view per face on drawing nothing (#1434).
void test_bakes_release_faces_together() noexcept {
  BackendState backend = make_bake_backend();
  const ReflectionProbeBakeSettings settings{};
  const int mips = static_cast<int>(settings.prefilteredMipLevels);
  CHECK(ensure_prefiltered_environment(backend, render_device(),
                                       backend.skyEnvironment, bake_source(3U),
                                       settings) != kInvalidDeviceTexture,
        "prefilter bake succeeds for the bind count");
  CHECK(engine::renderer::g_binds == (mips * 7) + 1,
        "a prefilter binds each face once, lets go of each mip's six "
        "together and restores once");
  check_state_restored("the counted prefilter leaves the back buffer bound");

  backend = make_bake_backend();
  CHECK(ensure_irradiance_environment(backend, render_device(),
                                      backend.skyEnvironment, bake_source(3U),
                                      settings) != kInvalidDeviceTexture,
        "irradiance bake succeeds for the bind count");
  CHECK(engine::renderer::g_binds == 6 + 1 + 1,
        "an irradiance bake binds six faces, lets go of them together and "
        "restores once");
  check_state_restored("the counted irradiance leaves the back buffer bound");
}

/// EXPECTATION (#1670): every face of every mip the prefilter draws, and
/// every face of the irradiance, is drawn the way a lookup reads it, on a
/// device that keeps a picture's bottom row first and on one that keeps its
/// top row first. On base each face was upside down on the second.
void test_faces_are_drawn_as_read(bool bottomLeft) noexcept {
  BackendState backend = make_bake_backend();
  engine::tests::fake_device().caps.textureOriginBottomLeft = bottomLeft;
  engine::renderer::record_drawn_faces();
  backend.environmentPrefilterViewLoc = engine::renderer::kViewParam;
  backend.environmentPrefilterProjectionLoc =
      engine::renderer::kProjectionParam;
  backend.environmentIrradianceViewLoc = engine::renderer::kViewParam;
  backend.environmentIrradianceProjectionLoc =
      engine::renderer::kProjectionParam;
  const ReflectionProbeBakeSettings settings{};
  CHECK((ensure_prefiltered_environment(backend, render_device(),
                                        backend.skyEnvironment, bake_source(3U),
                                        settings) != kInvalidDeviceTexture) &&
            (ensure_irradiance_environment(
                 backend, render_device(), backend.skyEnvironment,
                 bake_source(3U), settings) != kInvalidDeviceTexture),
        "both bakes succeed");
  const engine::renderer::DrawnFaces &drawn = engine::renderer::g_drawnFaces;
  const std::size_t runs =
      static_cast<std::size_t>(settings.prefilteredMipLevels) + 1U;
  CHECK((drawn.count == (runs * 6U)) && (drawn.count <= drawn.faces.size()),
        "six faces for each mip and for the irradiance");
  for (std::size_t i = 0U; (i < drawn.count) && (i < drawn.faces.size()); ++i) {
    CHECK(drawn.faces[i].face == static_cast<CubeFace>(i % 6U),
          "the faces are drawn in cube map order");
    CHECK(engine::tests::draws_face_as_read(drawn.faces[i].camera,
                                            engine::math::Vec3{}, i % 6U, 1.0F,
                                            bottomLeft),
          "a baked face is drawn the way it is read");
  }
}

/// Runs the three bakes over one source, as the sky does each frame; true
/// when every one gave a texture, false when none did, and a failure when
/// they disagree.
bool bake_all_three(BackendState &backend) noexcept {
  const ReflectionProbeBakeSettings settings{};
  const bool prefiltered =
      ensure_prefiltered_environment(backend, render_device(),
                                     backend.skyEnvironment, bake_source(3U),
                                     settings) != kInvalidDeviceTexture;
  const bool irradiance =
      ensure_irradiance_environment(backend, render_device(),
                                    backend.skyEnvironment, bake_source(3U),
                                    settings) != kInvalidDeviceTexture;
  const bool lut = ensure_brdf_lut(backend, render_device(), settings) !=
                   kInvalidDeviceTexture;
  CHECK((prefiltered == irradiance) && (irradiance == lut),
        "the three bakes agree");
  return prefiltered;
}

/// Each bake asks its own r_env_* switch: with all three off nothing is
/// drawn or given out, not even a texture baked before, and turning them
/// on by name serves the next frame.
void test_switches_stop_the_bakes() noexcept {
  BackendState backend = make_bake_backend();
  constexpr const char *kSwitches[] = {"r_env_prefilter", "r_env_irradiance",
                                       "r_env_brdf_lut"};
  for (const char *name : kSwitches) {
    CHECK(engine::core::cvar_register_bool(name, false, "test"),
          "the switch is registered");
  }
  CHECK(!bake_all_three(backend), "nothing is given out while switched off");
  CHECK(engine::tests::fake_log().draws == 0, "and nothing was drawn");
  for (const char *name : kSwitches) {
    CHECK(engine::core::cvar_set_bool(name, true), "the switch is set");
  }
  CHECK(bake_all_three(backend), "switched on, all three bake");
  const int drawsOnce = engine::tests::fake_log().draws;
  CHECK(drawsOnce > 0, "and drew");
  for (const char *name : kSwitches) {
    CHECK(engine::core::cvar_set_bool(name, false), "the switch is cleared");
  }
  CHECK(!bake_all_three(backend), "a kept bake is not given out either");
  CHECK(engine::tests::fake_log().draws == drawsOnce, "nor drawn again");
}

} // namespace

/// Runs this executable or test program.
int main() {
  std::printf("=== Command Buffer IBL Bake Unit Tests ===\n");

  engine::core::initialize_cvars();
  test_prefilter_restores_state();
  test_prefilter_target_failure_fails_clean();
  test_irradiance_contracts();
  test_brdf_lut_restores_state();
  test_bake_cache_follows_the_environment();
  test_no_bake_on_a_reset_frame();
  test_bakes_release_faces_together();
  for (const bool bottomLeft : {true, false}) {
    test_faces_are_drawn_as_read(bottomLeft);
  }
  // Last: it registers the switches the bakes above leave at their default.
  test_switches_stop_the_bakes();
  engine::core::shutdown_cvars();

  std::printf("\n%s (%d failure(s))\n",
              g_failures == 0 ? "ALL PASSED" : "FAILED", g_failures);
  return g_failures == 0 ? 0 : 1;
}
