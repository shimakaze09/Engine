// Verifies the IBL bake helpers against a fake render device (audit
// M-05): every ensure_* bake restores the device to the ambient scene
// state (back buffer bound, opaque-scene render state), a failed
// per-face render-target creation aborts the bake, destroys the staged
// cubemap, and leaves no cached success state, successful bakes destroy
// every transient face target they created, no bake starts on a frame
// a swapchain reset applies to, a bake lets go of a run of faces once
// rather than after each, since each bind opens one of the bounded views a
// frame holds (#1434), each face is drawn the way lookups read it,
// whichever end of a picture the device keeps first (#1670), and each map
// is drawn from its source and two strips of it, made first and let go of
// after, for the roughness each level is for (#1671).

#include "command_buffer_context.h"
#include "command_buffer_ibl.h"
#include "cube_lookup.h"
#include "engine/core/cvar.h"
#include "engine/math/mat4.h"
#include "engine/math/vec3.h"
#include "engine/math/vec4.h"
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

/// The programs and params the bake's resolve to.
constexpr DeviceProgramHandle kStripsProgram{7U};
constexpr DeviceProgramHandle kLobeProgram{8U};
constexpr ShaderParam kStripsSizeParam{28};
constexpr ShaderParam kLobeSizeParam{29};
constexpr ShaderParam kViewParam{30};
constexpr ShaderParam kProjectionParam{31};
constexpr ShaderParam kRoughnessParam{32};

/// One draw of a bake: into which texture, face and level, and with what.
struct RecordedDraw final {
  RenderTargetAttachment into{};
  DeviceProgramHandle program{};
  std::array<DeviceTextureHandle, 2> textures{};
  std::array<float, 4> sizes{};
  float roughness = -1.0F;
  math::Mat4 view{};
  math::Mat4 projection{};
};

/// Every draw since record_draws(), and what the next one would use.
struct DrawRecord final {
  std::array<RecordedDraw, 64> draws{};
  std::size_t count = 0U;
  RecordedDraw next{};
  /// The texture behind each render target and the shape of each texture,
  /// by handle value.
  std::array<RenderTargetAttachment, 256> targets =
      std::array<RenderTargetAttachment, 256>();
  std::array<TextureDesc, 256> textures = std::array<TextureDesc, 256>();
};
DrawRecord g_record{};

DeviceTextureHandle recording_create_texture(const TextureDesc &desc) noexcept {
  const DeviceTextureHandle texture = tests::fake::create_texture(desc);
  if (texture.value < g_record.textures.size()) {
    g_record.textures[texture.value] = desc;
  }
  return texture;
}

RenderTargetHandle
recording_create_render_target(const RenderTargetDesc &desc) noexcept {
  const RenderTargetHandle target = tests::fake::create_render_target(desc);
  if (target.value < g_record.targets.size()) {
    g_record.targets[target.value] = desc.colors[0];
  }
  return target;
}

void recording_bind_program(DeviceProgramHandle program) noexcept {
  g_record.next.program = program;
}

void recording_bind_texture(std::uint32_t slot,
                            DeviceTextureHandle texture) noexcept {
  if (slot < g_record.next.textures.size()) {
    g_record.next.textures[slot] = texture;
  }
}

void recording_set_f32(ShaderParam param, float value) noexcept {
  if (param == kRoughnessParam) {
    g_record.next.roughness = value;
  }
}

void recording_set_vec4(ShaderParam param, const float *value) noexcept {
  if ((param == kStripsSizeParam) || (param == kLobeSizeParam)) {
    std::memcpy(g_record.next.sizes.data(), value, sizeof(g_record.next.sizes));
  }
}

/// The matrix an upload's sixteen numbers hold, column after column.
math::Mat4 uploaded_matrix(const float *value) noexcept {
  math::Mat4 matrix{};
  for (math::Vec4 &column : matrix.columns) {
    column = math::Vec4(value[0], value[1], value[2], value[3]);
    value += 4;
  }
  return matrix;
}

void recording_set_mat4(ShaderParam param, const float *value) noexcept {
  if (param == kViewParam) {
    g_record.next.view = uploaded_matrix(value);
  } else if (param == kProjectionParam) {
    g_record.next.projection = uploaded_matrix(value);
  }
}

void recording_draw(DeviceGeometryHandle geometry, PrimitiveTopology topology,
                    std::int32_t first, std::int32_t count) noexcept {
  const std::uint32_t target = tests::fake_log().boundRenderTarget;
  if ((g_record.count < g_record.draws.size()) &&
      (target < g_record.targets.size())) {
    g_record.next.into = g_record.targets[target];
    g_record.draws[g_record.count] = g_record.next;
  }
  ++g_record.count;
  tests::fake::draw(geometry, topology, first, count);
}

} // namespace

/// Records every draw from here on (g_record).
void record_draws() noexcept {
  g_record = DrawRecord{};
  RenderDevice &device = tests::fake_device();
  device.create_texture = &recording_create_texture;
  device.create_render_target = &recording_create_render_target;
  device.bind_program = &recording_bind_program;
  device.bind_texture_slot = &recording_bind_texture;
  device.set_param_f32 = &recording_set_f32;
  device.set_param_vec4 = &recording_set_vec4;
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
  device.set_param_vec4 = &tests::fake::set_param_vec4;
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

/// Resets the fake device and returns a backend whose environment and
/// BRDF-LUT bakes report available.
BackendState make_bake_backend() noexcept {
  reset_fake_device();
  BackendState backend{};
  backend.environmentBake.available = true;
  backend.environmentBake.stripsProgram = engine::renderer::kStripsProgram;
  backend.environmentBake.stripsSize = engine::renderer::kStripsSizeParam;
  backend.environmentBake.lobeProgram = engine::renderer::kLobeProgram;
  backend.environmentBake.lobeView = engine::renderer::kViewParam;
  backend.environmentBake.lobeProjection = engine::renderer::kProjectionParam;
  backend.environmentBake.lobeSize = engine::renderer::kLobeSizeParam;
  backend.environmentBake.lobeRoughness = engine::renderer::kRoughnessParam;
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
  CHECK(backend.skyEnvironment.prefiltered.texture == tex,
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
  CHECK(backend.skyEnvironment.prefiltered.texture == kInvalidDeviceTexture,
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
  CHECK(failing.skyEnvironment.irradiance.texture == kInvalidDeviceTexture,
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
/// The strips the faces are drawn from are bound and let go of before them.
void test_bakes_release_faces_together() noexcept {
  BackendState backend = make_bake_backend();
  const ReflectionProbeBakeSettings settings{};
  const int mips = static_cast<int>(settings.prefilteredMipLevels);
  CHECK(ensure_prefiltered_environment(backend, render_device(),
                                       backend.skyEnvironment, bake_source(3U),
                                       settings) != kInvalidDeviceTexture,
        "prefilter bake succeeds for the bind count");
  CHECK(engine::renderer::g_binds == 2 + (mips * 7) + 1,
        "a prefilter binds each face once, lets go of each mip's six "
        "together and restores once");
  check_state_restored("the counted prefilter leaves the back buffer bound");

  backend = make_bake_backend();
  CHECK(ensure_irradiance_environment(backend, render_device(),
                                      backend.skyEnvironment, bake_source(3U),
                                      settings) != kInvalidDeviceTexture,
        "irradiance bake succeeds for the bind count");
  CHECK(engine::renderer::g_binds == 2 + 6 + 1 + 1,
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
  engine::renderer::record_draws();
  const ReflectionProbeBakeSettings settings{};
  CHECK((ensure_prefiltered_environment(backend, render_device(),
                                        backend.skyEnvironment, bake_source(3U),
                                        settings) != kInvalidDeviceTexture) &&
            (ensure_irradiance_environment(
                 backend, render_device(), backend.skyEnvironment,
                 bake_source(3U), settings) != kInvalidDeviceTexture),
        "both bakes succeed");
  const engine::renderer::DrawRecord &record = engine::renderer::g_record;
  std::size_t faces = 0U;
  for (std::size_t i = 0U; (i < record.count) && (i < record.draws.size());
       ++i) {
    const engine::renderer::RecordedDraw &draw = record.draws[i];
    if (draw.into.face == CubeFace::None) {
      continue;
    }
    CHECK(draw.into.face == static_cast<CubeFace>(faces % 6U),
          "the faces are drawn in cube map order");
    CHECK(engine::tests::draws_face_as_read(
              engine::math::mul(draw.projection, draw.view),
              engine::math::Vec3{}, faces % 6U, 1.0F, bottomLeft),
          "a baked face is drawn the way it is read");
    ++faces;
  }
  const std::size_t runs =
      static_cast<std::size_t>(settings.prefilteredMipLevels) + 1U;
  CHECK((faces == (runs * 6U)) && (record.count <= record.draws.size()),
        "six faces for each mip and for the irradiance");
}

/// Texels along a side of a face in every bake's coarse strip.
constexpr int kCoarseStrip = 16;

/// Whether `draw` made the strips of `source`: its six faces side by side,
/// `fine` texels wide, over the same six in the coarse size, in one image
/// drawn from it alone.
bool draws_strips(const engine::renderer::RecordedDraw &draw,
                  const IblBakeSource &source, int fine) noexcept {
  const std::uint32_t image = draw.into.texture.value;
  const auto &textures = engine::renderer::g_record.textures;
  if ((image == 0U) || (image >= textures.size())) {
    return false;
  }
  const TextureDesc &shape = textures[image];
  const std::array<float, 4> sizes = {static_cast<float>(source.faceSize),
                                      static_cast<float>(fine),
                                      static_cast<float>(kCoarseStrip), 0.0F};
  return (shape.kind == TextureKind::Tex2D) && (shape.width == (6 * fine)) &&
         (shape.height == (fine + kCoarseStrip)) &&
         (draw.into.face == CubeFace::None) &&
         (draw.program == engine::renderer::kStripsProgram) &&
         (draw.textures[0] == source.cubemap) && (draw.sizes == sizes);
}

/// One map a bake draws: its faces' size at the first of its levels, and
/// the roughness of the surfaces that level is for, up to 1 at the last.
struct WantedMap final {
  DeviceTextureHandle texture{};
  int faceSize = 0;
  int levels = 0;
  float roughness = 0.0F;
};

/// Checks the draws of `map` from `first` on: the strips, the fine one's
/// faces `fine` texels wide, then six faces for each level. Returns the draw
/// after them.
std::size_t check_map_draws(std::size_t first, const IblBakeSource &source,
                            const WantedMap &map, int fine) noexcept {
  const auto &draws = engine::renderer::g_record.draws;
  CHECK(draws_strips(draws[first], source, fine),
        "a bake starts with the strips");
  const DeviceTextureHandle strips = draws[first].into.texture;
  const auto [texture, faceSize, levels, roughness] = map;
  std::size_t next = first + 1U;
  for (int level = 0; level < levels; ++level) {
    const float along = (levels > 1) ? static_cast<float>(level) /
                                           static_cast<float>(levels - 1)
                                     : 0.0F;
    for (int face = 0; face < 6; ++face, ++next) {
      const engine::renderer::RecordedDraw &draw = draws[next];
      CHECK((draw.into.texture == texture) && (draw.into.mipLevel == level) &&
                (draw.into.face == static_cast<CubeFace>(face)) &&
                (draw.program == engine::renderer::kLobeProgram),
            "then come its faces, level by level");
      CHECK((draw.textures[0] == source.cubemap) &&
                (draw.textures[1] == strips),
            "each drawn from the source and its strips");
      std::array<float, 4> sizes = draws[first].sizes;
      sizes[3] = static_cast<float>(faceSize >> level);
      CHECK(draw.sizes == sizes,
            "with the source's, the strips' and the level's own size");
      CHECK(draw.roughness == (roughness + ((1.0F - roughness) * along)),
            "for the level's roughness");
    }
  }
  return next;
}

/// EXPECTATION (#1671): each map is drawn from its source and from the
/// strips a bake makes of it first: the reflections' levels for a mirror up
/// to the roughest surface, the irradiance for the roughest alone, whose lobe
/// is the cosine. Both maps stay and the strips do not. On base neither bake
/// made any and the irradiance had a program of its own.
void test_maps_are_drawn_from_strips() noexcept {
  BackendState backend = make_bake_backend();
  engine::renderer::record_draws();
  const ReflectionProbeBakeSettings settings{};
  IblBakeSource source = bake_source(3U);
  source.faceSize = 256;
  const DeviceTextureHandle prefiltered = ensure_prefiltered_environment(
      backend, render_device(), backend.skyEnvironment, source, settings);
  const DeviceTextureHandle irradiance = ensure_irradiance_environment(
      backend, render_device(), backend.skyEnvironment, source, settings);
  CHECK((prefiltered != kInvalidDeviceTexture) &&
            (irradiance != kInvalidDeviceTexture),
        "both bakes succeed");
  const WantedMap reflections{
      prefiltered, static_cast<int>(settings.prefilteredFaceSize),
      static_cast<int>(settings.prefilteredMipLevels), 0.0F};
  const WantedMap matt{irradiance,
                       static_cast<int>(settings.irradianceFaceSize), 1, 1.0F};
  std::size_t next = check_map_draws(0U, source, reflections, 32);
  next = check_map_draws(next, source, matt, kCoarseStrip);
  CHECK(engine::renderer::g_record.count == next, "and nothing else is drawn");
  CHECK(engine::tests::fake_alive(engine::tests::FakeKind::Texture) == 2,
        "only the two maps are kept");
  check_state_restored("the strips leave the back buffer bound");
}

/// EXPECTATION: the more levels a map of reflections has, the less the first
/// blurred one blurs and the finer the strip it is summed from: its narrowest
/// lobe never falls to fewer than 2.75 texels, or the strip stops at 128
/// texels a face. A map for mirrors alone sums nothing.
void test_a_narrower_lobe_asks_for_a_finer_strip() noexcept {
  struct Row final {
    std::uint32_t levels;
    int fine;
  };
  // The first blurred level's roughness is 1 / (levels - 1).
  constexpr std::array<Row, 9> kRows = {{{1U, 16},
                                         {2U, 16},
                                         {4U, 16},
                                         {5U, 32},
                                         {6U, 64},
                                         {7U, 64},
                                         {8U, 128},
                                         {9U, 128},
                                         {11U, 128}}};
  for (const Row &row : kRows) {
    BackendState backend = make_bake_backend();
    engine::renderer::record_draws();
    ReflectionProbeBakeSettings settings{};
    settings.prefilteredFaceSize = 1024U;
    settings.prefilteredMipLevels = row.levels;
    const IblBakeSource source = bake_source(3U);
    CHECK(ensure_prefiltered_environment(backend, render_device(),
                                         backend.skyEnvironment, source,
                                         settings) != kInvalidDeviceTexture,
          "the bake succeeds");
    CHECK(draws_strips(engine::renderer::g_record.draws[0], source, row.fine),
          "the fine strip fits the narrowest lobe");
  }
}

/// EXPECTATION: whichever texture or target of a bake the device refuses,
/// the strips', the map's or that of any of its faces, the bake gives
/// nothing out, keeps nothing and restores the scene state.
void test_a_refusal_leaves_nothing() noexcept {
  const ReflectionProbeBakeSettings settings{};
  const auto levels = static_cast<std::uint32_t>(settings.prefilteredMipLevels);
  for (const bool reflections : {true, false}) {
    // The strips and their target, the map, and a target per face.
    const std::uint32_t creates = 3U + (6U * (reflections ? levels : 1U));
    for (std::uint32_t refused = 1U; refused <= (creates + 1U); ++refused) {
      BackendState backend = make_bake_backend();
      engine::tests::fake_log().failCreateCall = refused;
      const DeviceTextureHandle map =
          reflections
              ? ensure_prefiltered_environment(backend, render_device(),
                                               backend.skyEnvironment,
                                               bake_source(3U), settings)
              : ensure_irradiance_environment(backend, render_device(),
                                              backend.skyEnvironment,
                                              bake_source(3U), settings);
      const BakedCube &kept = reflections ? backend.skyEnvironment.prefiltered
                                          : backend.skyEnvironment.irradiance;
      const int alive =
          engine::tests::fake_alive(engine::tests::FakeKind::Texture);
      if (refused <= creates) {
        CHECK((map == kInvalidDeviceTexture) &&
                  (kept.texture == kInvalidDeviceTexture) && (alive == 0),
              "a refused bake gives out and keeps nothing");
      } else {
        CHECK((map != kInvalidDeviceTexture) && (kept.texture == map) &&
                  (alive == 1),
              "a bake makes no more than these");
      }
      check_state_restored("a refused bake leaves the back buffer bound");
    }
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
  test_maps_are_drawn_from_strips();
  test_a_narrower_lobe_asks_for_a_finer_strip();
  test_a_refusal_leaves_nothing();
  // Last: it registers the switches the bakes above leave at their default.
  test_switches_stop_the_bakes();
  engine::core::shutdown_cvars();

  std::printf("\n%s (%d failure(s))\n",
              g_failures == 0 ? "ALL PASSED" : "FAILED", g_failures);
  return g_failures == 0 ? 0 : 1;
}
