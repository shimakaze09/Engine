// Verifies pass resource lifetime behavior without requiring a real GL device.

#include "engine/renderer/pass_resources.h"
#include "engine/renderer/render_device.h"
#include "view_textures.h"

#include "../fake_render_device.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace engine::renderer {

namespace {

// Textures created with a mip chain; pass resources never ask for one.
int g_mipChainTextures = 0;

// The bytes the device has been asked for, from each texture's format
// and size.
std::uint64_t g_requestedBytes = 0U;

std::uint64_t bytes_per_texel(TextureFormat format) noexcept {
  switch (format) {
  case TextureFormat::RGBA16F:
    return 8U;
  case TextureFormat::RGBA8:
  case TextureFormat::R32F:
  case TextureFormat::Depth24:
  case TextureFormat::Depth24Stencil8:
    return 4U;
  default:
    return 0U;
  }
}

// The format each created texture was asked for, by handle.
constexpr std::size_t kMaxRecordedTextures = 64U;
std::uint32_t g_recordedHandles[kMaxRecordedTextures] = {};
TextureFormat g_recordedFormats[kMaxRecordedTextures] = {};
std::size_t g_recordedCount = 0U;

DeviceTextureHandle count_mip_chains(const TextureDesc &desc) noexcept {
  if (desc.mipLevels != 1) {
    ++g_mipChainTextures;
  }
  g_requestedBytes += bytes_per_texel(desc.format) *
                      static_cast<std::uint64_t>(desc.width) *
                      static_cast<std::uint64_t>(desc.height);
  const DeviceTextureHandle handle = tests::fake::create_texture(desc);
  if (g_recordedCount < kMaxRecordedTextures) {
    g_recordedHandles[g_recordedCount] = handle.value;
    g_recordedFormats[g_recordedCount] = desc.format;
    ++g_recordedCount;
  }
  return handle;
}

/// Whether `handle` was created with `format`.
bool created_with_format(DeviceTextureHandle handle,
                         TextureFormat format) noexcept {
  for (std::size_t i = g_recordedCount; i > 0U; --i) {
    if (g_recordedHandles[i - 1U] == handle.value) {
      return g_recordedFormats[i - 1U] == format;
    }
  }
  return false;
}

void reset_device() noexcept {
  shutdown_pass_resources();

  tests::reset_fake_device();
  g_mipChainTextures = 0;
  g_recordedCount = 0U;
  g_requestedBytes = 0U;
  RenderDevice &device = tests::fake_device();
  device.create_texture = &count_mip_chains;
  device.destroy_texture = &tests::fake::destroy_texture;
  device.create_render_target = &tests::fake::create_render_target;
  device.destroy_render_target = &tests::fake::destroy_render_target;
  device.bind_render_target = &tests::fake::bind_render_target;
}

int alive_textures() noexcept {
  return tests::fake_alive(tests::FakeKind::Texture);
}

int alive_render_targets() noexcept {
  return tests::fake_alive(tests::FakeKind::RenderTarget);
}

bool no_live_resources() noexcept {
  return (alive_textures() == 0) && (alive_render_targets() == 0);
}

} // namespace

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

void test_success_shutdown_releases_all() noexcept {
  reset_device();

  CHECK(initialize_pass_resources(640, 480), "initialize succeeds");
  const PassResources &resources = get_pass_resources();
  CHECK(pass_resource_texture(resources.sceneColor) !=
            kInvalidDeviceTexture,
        "scene color texture is assigned");
  // Scene colour and depth, final colour, the G-buffer's albedo, normal,
  // emissive, render layers and depth, and the two occlusion textures.
  CHECK(alive_textures() == 10, "all textures tracked alive");
  // The scene, final, G-buffer, its albedo alone for the decals, and the
  // two occlusion targets.
  CHECK(alive_render_targets() == 6, "all render targets tracked alive");
  CHECK((pass_resource_texture(resources.gbufferDecals) ==
         pass_resource_texture(resources.gbufferAlbedo)) &&
            (pass_resource_target(resources.gbufferDecals) !=
             RenderTargetHandle{}) &&
            (pass_resource_target(resources.gbufferDecals) !=
             pass_resource_target(resources.gbufferAlbedo)),
        "the decal target draws into the G-buffer's albedo alone");
  // Issue #229: only mip 0 is ever rendered, so no pass texture may ask
  // for a mip chain that would hold stale data forever.
  CHECK(g_mipChainTextures == 0,
        "no pass texture requests a generated mip chain");
  // Emission above 1 feeds bloom, so the deferred path keeps
  // it in a float target, as the forward path's scene target does.
  CHECK(created_with_format(pass_resource_texture(resources.gbufferEmissive),
                            TextureFormat::RGBA16F),
        "the G-buffer's emissive target holds values above 1");
  CHECK(created_with_format(pass_resource_texture(resources.sceneColor),
                            TextureFormat::RGBA16F),
        "the forward path's scene target holds values above 1");

  shutdown_pass_resources();
  CHECK(no_live_resources(), "shutdown releases all resources");
}

void test_partial_failure_releases_created_resources() noexcept {
  reset_device();
  engine::tests::fake_log().failCreateCall = 7U;

  CHECK(!initialize_pass_resources(640, 480), "mid-creation failure rejected");
  CHECK(no_live_resources(), "partial failure releases created resources");
  CHECK(pass_resource_texture(PassResourceId{1U}) == kInvalidDeviceTexture,
        "failed initialize does not commit global state");
}

void test_incomplete_framebuffer_releases_created_resources() noexcept {
  reset_device();
  // Completeness is validated at creation under the device contract, so a
  // scripted incomplete target is a creation failure.
  engine::tests::fake_log().failKinds =
      engine::tests::fake_kind_bit(engine::tests::FakeKind::RenderTarget);

  CHECK(!initialize_pass_resources(640, 480), "incomplete render target fails");
  CHECK(no_live_resources(), "completeness failure releases resources");
}

void test_resize_failure_keeps_existing_resources() noexcept {
  reset_device();

  CHECK(initialize_pass_resources(640, 480), "initial resources created");
  const PassResources resources = get_pass_resources();
  const DeviceTextureHandle oldSceneColor =
      pass_resource_texture(resources.sceneColor);
  const int oldTextureCount = alive_textures();
  const int oldRenderTargetCount = alive_render_targets();

  engine::tests::fake_log().failCreateCall =
      engine::tests::fake_log().createCalls + 1U;
  resize_pass_resources(800, 600);

  CHECK(pass_resource_texture(resources.sceneColor) == oldSceneColor,
        "resize failure keeps old scene color");
  CHECK(alive_textures() == oldTextureCount,
        "resize failure keeps old textures alive");
  CHECK(alive_render_targets() == oldRenderTargetCount,
        "resize failure keeps old render targets alive");

  shutdown_pass_resources();
  CHECK(no_live_resources(), "shutdown releases resources after resize failure");
}

/// EXPECTATION (audit H-12): resize reports its outcome — true for a
/// same-size no-op and a successful swap (which destroys exactly the old
/// target set), false for a failed recreation — so the flush can retry
/// instead of recording a size the targets never reached.
void test_resize_reports_status_and_swaps() noexcept {
  reset_device();

  CHECK(initialize_pass_resources(640, 480), "initial resources created");
  const PassResources resources = get_pass_resources();
  const DeviceTextureHandle oldSceneColor =
      pass_resource_texture(resources.sceneColor);
  const int oldTextureCount = alive_textures();
  const int oldRenderTargetCount = alive_render_targets();

  CHECK(resize_pass_resources(640, 480), "same-size resize reports success");
  CHECK(pass_resource_texture(resources.sceneColor) == oldSceneColor,
        "same-size resize keeps targets");

  engine::tests::fake_log().failCreateCall =
      engine::tests::fake_log().createCalls + 3U;
  CHECK(!resize_pass_resources(1024, 768), "failed resize reports false");
  CHECK(pass_resource_texture(resources.sceneColor) == oldSceneColor,
        "failed resize keeps old targets");

  engine::tests::fake_log().failCreateCall = 0U;
  CHECK(resize_pass_resources(1024, 768), "retried resize reports success");
  CHECK(pass_resource_texture(resources.sceneColor) != oldSceneColor,
        "successful resize swaps to new targets");
  CHECK(alive_textures() == oldTextureCount,
        "successful resize destroys exactly the old textures");
  CHECK(alive_render_targets() == oldRenderTargetCount,
        "successful resize destroys exactly the old render targets");

  shutdown_pass_resources();
  CHECK(no_live_resources(), "shutdown releases resources after retry");
}

/// The engine table's lifetimes of the frame resources a view's own
/// targets hold (frame_resource_lifetime over engine_frame_passes): the
/// G-buffer from its row to the deferred lighting, the occlusion within
/// them, the scene from the lighting on, and the view's image through the
/// end of the flush.
constexpr PassResourceLifetimes kEngineLifetimes{
    .sceneColor = {4U, 19U, true},
    .sceneDepth = {4U, 12U, true},
    .finalColor = {16U, 19U, true},
    .gbuffer = {2U, 4U, true},
    .ambientOcclusion = {3U, 4U, true}};

/// EXPECTATION (#1443): with the final colour sharing the G-buffer's
/// albedo, the view asks the device for one RGBA8 texture fewer, its
/// width x height x 4 bytes, and draws the final colour into the albedo
/// texture; shutdown and a failed creation release the shared texture
/// once.
void test_final_color_shares_gbuffer_albedo() noexcept {
  reset_device();
  CHECK(initialize_pass_resources(640, 480), "unshared targets created");
  const std::uint64_t unsharedBytes = g_requestedBytes;
  shutdown_pass_resources();

  reset_device();
  CHECK(initialize_pass_resources(640, 480, 0U, kEngineLifetimes),
        "shared targets created");
  const PassResources &resources = get_pass_resources();
  CHECK(pass_resource_texture(resources.finalColor) ==
            pass_resource_texture(resources.gbufferAlbedo),
        "the final colour is the G-buffer's albedo texture");
  CHECK(alive_textures() == 9, "one texture fewer");
  CHECK(alive_render_targets() == 6, "every target still exists");
  CHECK(unsharedBytes - g_requestedBytes == 640U * 480U * 4U,
        "the device is asked for one RGBA8 view-sized texture fewer");
  CHECK(pass_resource_target(resources.finalColor) !=
            pass_resource_target(resources.gbufferAlbedo),
        "the final colour keeps a target of its own");
  shutdown_pass_resources();
  CHECK(no_live_resources(), "shutdown releases the shared texture once");

  // A failure after the final target exists: the shared albedo is
  // released with the G-buffer, not twice.
  reset_device();
  engine::tests::fake_log().failCreateCall = 11U;
  CHECK(!initialize_pass_resources(640, 480, 0U, kEngineLifetimes),
        "a failure past the final target is refused");
  CHECK(no_live_resources(), "a failed shared creation releases everything");
}

/// EXPECTATION (#1470): a pass's view-sized RGBA16F target held for the
/// post input's lifetime takes the G-buffer normal's texture, a second
/// one overlapping the first takes the emissive's, and a third gets a
/// texture of its own; giving them back destroys only the third, and
/// shutdown leaves nothing.
void test_pass_targets_share_the_gbuffer() noexcept {
  reset_device();
  CHECK(initialize_pass_resources(640, 480, 0U, kEngineLifetimes),
        "the view's targets are created");
  const PassResources &resources = get_pass_resources();
  const DeviceTextureHandle normal =
      pass_resource_texture(resources.gbufferNormal);
  const DeviceTextureHandle emissive =
      pass_resource_texture(resources.gbufferEmissive);
  TextureDesc desc{};
  desc.format = TextureFormat::RGBA16F;
  desc.width = 640;
  desc.height = 480;
  constexpr FrameResourceLifetime kPostInput{11U, 16U, true};
  const DeviceTextureHandle first = acquire_view_texture(0U, desc, kPostInput);
  const DeviceTextureHandle second = acquire_view_texture(0U, desc, kPostInput);
  const DeviceTextureHandle third = acquire_view_texture(0U, desc, kPostInput);
  CHECK((first == normal) && (second == emissive),
        "two resolves take the G-buffer's textures");
  CHECK((third != kInvalidDeviceTexture) && (third != first) &&
            (third != second) &&
            (third != pass_resource_texture(resources.sceneColor)),
        "a third, overlapping both, gets a texture of its own");
  CHECK(view_texture_count(0U) == 10U, "the view holds one texture more");
  constexpr FrameResourceLifetime kUnknown{};
  CHECK(acquire_view_texture(0U, desc, kUnknown) != normal,
        "a hold whose lifetime is unknown shares with nothing");
  release_view_texture(0U, third, kPostInput);
  release_view_texture(0U, second, kPostInput);
  release_view_texture(0U, first, kPostInput);
  CHECK(view_texture_count(0U) == 10U,
        "giving the resolves back destroys only the one of their own");
  shutdown_pass_resources();
  CHECK(no_live_resources(), "shutdown leaves no texture or target");
}

} // namespace

int main() {
  std::printf("=== Pass Resources Unit Tests ===\n");

  test_success_shutdown_releases_all();
  test_partial_failure_releases_created_resources();
  test_incomplete_framebuffer_releases_created_resources();
  test_resize_failure_keeps_existing_resources();
  test_resize_reports_status_and_swaps();
  test_final_color_shares_gbuffer_albedo();
  test_pass_targets_share_the_gbuffer();

  std::printf("\n%s (%d failure(s))\n",
              g_failures == 0 ? "ALL PASSED" : "FAILED", g_failures);
  return g_failures == 0 ? 0 : 1;
}
