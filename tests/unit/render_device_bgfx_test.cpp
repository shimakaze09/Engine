// Verifies the bgfx render device backend (#138 Phases B/C) on the Noop
// renderer: initialization/shutdown/re-initialization lifecycle, honest
// capability flags, buffer/texture/geometry/render-target creation with
// stale-handle and dropped-operation behavior, attachment mip/face/extent
// bounds, the program-less draw
// contract, per-draw transient data for stream-access buffers (#523),
// cooked-binary program linking with parameter/sampler
// resolution (when the build cooked the proving shaders), and the pure
// engine-to-bgfx translation (renderer types, state bits, formats, sampler
// flags, vertex layouts) pinned exactly, and the device's count of its
// textures and buffers and their bytes, which follows every create and
// destroy.

#include "command_buffer_post_resources.h"
#include "engine/renderer/pass_resources.h"
#include "engine/renderer/render_device.h"
#include "frame_pass.h"
#include "render_device_bgfx_buffers_test_hooks.h"
#include "render_device_bgfx_internal.h"
#include "shader_defines.h"
#include "vfs_test_hooks.h"
#include "view_textures.h"

#include "../test_harness.h"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

#include "engine/core/vfs.h"
#include "engine/renderer/shader_system.h"

namespace {

using namespace engine::renderer;
using engine::tests::TestContext;

/// Current dropped-operation count from the active device.
std::uint64_t dropped(const RenderDevice *dev) noexcept {
  return dev->debug_stats().droppedOperations;
}

/// Lifecycle: init succeeds headlessly, caps are the bgfx contract,
/// shutdown invalidates, re-init starts clean.
void test_lifecycle(TestContext &t) {
  present_render_device(); // defined no-op before initialization
  t.check(initialize_render_device(), "initialize succeeds on Noop");
  present_render_device(); // presentation entry drives the frame hook
  t.check(initialize_render_device(), "initialize is idempotent");
  const RenderDevice *dev = render_device();
  t.check(dev != nullptr, "device table published");
  t.check(dev->caps.instancing, "caps: instancing available");
  t.check(!dev->caps.timestampQueries, "caps: timestamp queries unavailable");

  shutdown_render_device();
  t.check(render_device() == nullptr, "shutdown unpublishes the table");
  t.check(initialize_render_device(), "re-initialize after shutdown");
  t.check(render_device() != nullptr, "table republished");
  t.check(dropped(render_device()) == 0U, "re-init starts with zero drops");
}

/// A vertex buffer is staged in CPU memory until a geometry first realizes
/// it on the GPU. One never realized when the device shuts down used to
/// lose its staging block with the table (#573 row 1): the slot table
/// clears its payloads without looking inside them.
void test_shutdown_frees_unrealized_staging(TestContext &t) {
  const RenderDevice *dev = render_device();
  const std::size_t before = render_device_bgfx_live_staging_blocks();
  const float vertices[12] = {};
  BufferDesc desc{};
  desc.usage = BufferUsage::Vertex;
  desc.sizeBytes = sizeof(vertices);
  desc.data = vertices;
  const DeviceBufferHandle staged = dev->create_buffer(desc);
  t.check(staged.value != 0U, "an unrealized vertex buffer is created");
  t.check(render_device_bgfx_live_staging_blocks() == before + 1U,
          "it holds one staging block");
  const float more[24] = {};
  dev->update_buffer(staged, more, sizeof(more));
  t.check(render_device_bgfx_live_staging_blocks() == before + 1U,
          "larger contents take a block in place of the first, not beside it");

  shutdown_render_device();
  t.check(render_device_bgfx_live_staging_blocks() == 0U,
          "shutdown frees the staging block of a buffer never realized");
  t.check(initialize_render_device(), "re-initialize after the sweep");
}

/// A vertex buffer created with a size but no data, then partially written
/// before a geometry realizes it (#550). Its staging block used to be sized
/// to the first update rather than the buffer: a second, larger update
/// overflowed it and realization read the buffer's full size out of it.
/// Under ASAN the base build reports both; here every read and write stays
/// inside the block and the unwritten tail uploads as zeros.
void test_partial_updates_before_realization(TestContext &t) {
  const RenderDevice *dev = render_device();
  const std::uint64_t dropsBefore = dropped(dev);
  BufferDesc desc{};
  desc.usage = BufferUsage::Vertex;
  desc.sizeBytes = 48; // four float3 positions
  desc.data = nullptr;
  const DeviceBufferHandle vertex = dev->create_buffer(desc);
  t.check(vertex.value != 0U, "a data-less vertex buffer is created");

  const float first[4] = {1.0F, 2.0F, 3.0F, 4.0F};
  dev->update_buffer_range(vertex, first, sizeof(first)); // 16 of 48 bytes
  const float second[8] = {};
  dev->update_buffer_range(vertex, second, sizeof(second)); // 32 of 48
  t.check(render_device_bgfx_live_staging_blocks() > 0U,
          "the unrealized buffer stages its data");

  GeometryDesc geometryDesc{};
  geometryDesc.vertexBuffer = vertex;
  geometryDesc.layout.strideBytes = 12;
  geometryDesc.layout.attributeCount = 1U;
  geometryDesc.layout.attributes[0] = {VertexSemantic::Position, 3, 0};
  const DeviceGeometryHandle geometry = dev->create_geometry(geometryDesc);
  t.check(geometry.value != 0U, "a geometry realizes the partly written "
                                "buffer");
  t.check(dropped(dev) == dropsBefore, "no operation was dropped");
  dev->destroy_geometry(geometry);
  dev->destroy_buffer(vertex);
}

/// Buffers: create/update/destroy, range overflow, stale handles,
/// idempotent destroy.
void test_buffers(TestContext &t) {
  const RenderDevice *dev = render_device();
  const float vertices[12] = {};
  BufferDesc vertexDesc{};
  vertexDesc.usage = BufferUsage::Vertex;
  vertexDesc.sizeBytes = sizeof(vertices);
  vertexDesc.data = vertices;
  const DeviceBufferHandle vertex = dev->create_buffer(vertexDesc);
  t.check(vertex.value != 0U, "vertex buffer created");

  const std::uint32_t indices[3] = {0U, 1U, 2U};
  BufferDesc indexDesc{};
  indexDesc.usage = BufferUsage::Index;
  indexDesc.sizeBytes = sizeof(indices);
  indexDesc.data = indices;
  const DeviceBufferHandle index = dev->create_buffer(indexDesc);
  t.check(index.value != 0U, "index buffer created");

  const std::uint64_t before = dropped(dev);
  dev->update_buffer(vertex, vertices, sizeof(vertices));
  t.check(dropped(dev) == before, "full update accepted");
  dev->update_buffer_range(vertex, vertices, sizeof(vertices) * 2);
  t.check(dropped(dev) == before + 1U,
          "range update beyond allocation dropped");

  dev->destroy_buffer(vertex);
  dev->destroy_buffer(vertex); // idempotent
  const std::uint64_t afterDestroy = dropped(dev);
  dev->update_buffer(vertex, vertices, sizeof(vertices));
  t.check(dropped(dev) == afterDestroy + 1U, "stale buffer update dropped");
  dev->destroy_buffer(index);
}

/// Textures: creation with texels, the RGB16F widening path, partial
/// updates, encoding mismatches, depth rules, the empty-creation
/// render-target signal, and stale binds.
/// The device counts each texture it makes and the bytes its storage
/// takes: a 64x64 RGBA8 image (16,384), the same size of RGBA16F render
/// target with its whole mip chain (8 x (4,096 + 1,024 + ... + 1) =
/// 43,688) and a 16-texel RGBA8 cube (6 x 1,024 = 6,144); destroying them
/// gives every byte back.
void test_texture_memory(TestContext &t) {
  const RenderDevice *dev = render_device();
  const DeviceDebugStats before = dev->debug_stats();
  static const std::uint8_t pixels[64 * 64 * 4] = {};
  TextureDesc image{};
  image.width = 64;
  image.height = 64;
  image.pixels = pixels;
  TextureDesc target{};
  target.format = TextureFormat::RGBA16F;
  target.width = 64;
  target.height = 64;
  target.mipLevels = 0;
  TextureDesc cube{};
  cube.kind = TextureKind::Cube;
  cube.width = 16;
  const DeviceTextureHandle made[3] = {dev->create_texture(image),
                                       dev->create_texture(target),
                                       dev->create_texture(cube)};
  t.check((made[0].value != 0U) && (made[1].value != 0U) &&
              (made[2].value != 0U),
          "the three textures are made");
  const DeviceDebugStats live = dev->debug_stats();
  t.check(live.liveTextures == before.liveTextures + 3U,
          "each texture is counted");
  t.check(live.textureBytes ==
              before.textureBytes + 16384U + 43688U + 6144U,
          "each texture's storage is counted at its size");
  for (const DeviceTextureHandle texture : made) {
    dev->destroy_texture(texture);
  }
  const DeviceDebugStats after = dev->debug_stats();
  t.check((after.liveTextures == before.liveTextures) &&
              (after.textureBytes == before.textureBytes),
          "destroying them gives the count and bytes back");
}

/// EXPECTATION (#1443): a view's targets take 50 bytes a pixel of the
/// device's texture memory, the two DEPTH24 targets at 3 bytes each and
/// the G-buffer's RGBA8 render layers (#1492) among them, and 46 with the
/// engine table's lifetimes, which let the final colour share
/// the G-buffer's albedo: one RGBA8 view-sized texture
/// fewer, counted by the device itself.
void test_view_target_sharing_bytes(TestContext &t) {
  const RenderDevice *dev = render_device();
  constexpr int kWidth = 64;
  constexpr int kHeight = 32;
  constexpr std::uint64_t kPixels = kWidth * kHeight;
  const auto bytes_for = [dev](const PassResourceLifetimes &lifetimes) {
    const std::uint64_t before = dev->debug_stats().textureBytes;
    const bool made = initialize_pass_resources(kWidth, kHeight, 0U, lifetimes);
    const std::uint64_t taken = dev->debug_stats().textureBytes - before;
    shutdown_pass_resources();
    return made ? taken : 0U;
  };
  // The engine table's lifetimes, as the view flush passes them.
  const auto engine = engine_frame_passes();
  const PassResourceLifetimes lifetimes{
      .sceneColor = frame_resource_lifetime(engine, FrameResource::SceneColor),
      .sceneDepth = frame_resource_lifetime(engine, FrameResource::SceneDepth),
      .finalColor = frame_resource_lifetime(engine, FrameResource::FinalColor),
      .gbuffer = frame_resource_lifetime(engine, FrameResource::GBuffer),
      .ambientOcclusion =
          frame_resource_lifetime(engine, FrameResource::AmbientOcclusion)};
  const std::uint64_t unshared = bytes_for(PassResourceLifetimes{});
  const std::uint64_t shared = bytes_for(lifetimes);
  t.check(unshared == 50U * kPixels,
          "a view's own targets take 50 bytes a pixel");
  t.check(shared == 46U * kPixels,
          "sharing the final colour with the albedo takes 46");
  t.check(unshared - shared == 4U * kPixels,
          "the saving is the final colour's RGBA8 texture");
}

/// EXPECTATION (#1470): with the engine table's lifetimes, the
/// depth-of-field and motion-blur resolves, view-sized RGBA16F targets held
/// for the post input's lifetime, take no device memory of their own: they
/// take the G-buffer normal's and emissive's textures. A third such target
/// costs its 8 bytes a pixel.
void test_pass_resolves_share_bytes(TestContext &t) {
  const RenderDevice *dev = render_device();
  constexpr int kWidth = 64;
  constexpr int kHeight = 32;
  constexpr std::uint64_t kPixels = kWidth * kHeight;
  const auto engine = engine_frame_passes();
  const PassResourceLifetimes lifetimes{
      .sceneColor = frame_resource_lifetime(engine, FrameResource::SceneColor),
      .sceneDepth = frame_resource_lifetime(engine, FrameResource::SceneDepth),
      .finalColor = frame_resource_lifetime(engine, FrameResource::FinalColor),
      .gbuffer = frame_resource_lifetime(engine, FrameResource::GBuffer),
      .ambientOcclusion =
          frame_resource_lifetime(engine, FrameResource::AmbientOcclusion)};
  const FrameResourceLifetime postInput =
      frame_resource_lifetime(engine, FrameResource::PostInput);
  if (!initialize_pass_resources(kWidth, kHeight, 0U, lifetimes)) {
    t.check(false, "the view's targets are made");
    return;
  }
  const std::uint64_t before = dev->debug_stats().textureBytes;
  const TextureDesc resolve = post_chain_texture_desc(kWidth, kHeight);
  const DeviceTextureHandle dof = acquire_view_texture(0U, resolve, postInput);
  const DeviceTextureHandle blur = acquire_view_texture(0U, resolve, postInput);
  t.check(dev->debug_stats().textureBytes == before,
          "the two resolves take the G-buffer's textures, no new memory");
  const DeviceTextureHandle third =
      acquire_view_texture(0U, resolve, postInput);
  t.check(dev->debug_stats().textureBytes == before + (8U * kPixels),
          "a third resolve takes its own 8 bytes a pixel");
  for (const DeviceTextureHandle texture : {third, blur, dof}) {
    release_view_texture(0U, texture, postInput);
  }
  shutdown_pass_resources();
}

/// The device counts each buffer it makes and the bytes its GPU storage
/// takes: a 48-byte index buffer holds 48 from creation and 96 once an
/// update grows it; a 48-byte vertex buffer holds nothing while it stages
/// on the CPU and 48 once a geometry realizes it at a 12-byte stride; a
/// stream buffer, whose data bgfx copies per draw, holds nothing.
/// Destroying them gives every byte back.
void test_buffer_memory(TestContext &t) {
  const RenderDevice *dev = render_device();
  const DeviceDebugStats before = dev->debug_stats();
  static const float data[24] = {};
  BufferDesc index{};
  index.usage = BufferUsage::Index;
  index.sizeBytes = 48;
  index.data = data;
  BufferDesc vertex{};
  vertex.usage = BufferUsage::Vertex;
  vertex.sizeBytes = 48;
  vertex.data = data;
  BufferDesc stream = vertex;
  stream.access = BufferAccess::Stream;
  const DeviceBufferHandle made[3] = {dev->create_buffer(index),
                                      dev->create_buffer(vertex),
                                      dev->create_buffer(stream)};
  DeviceDebugStats live = dev->debug_stats();
  t.check((live.liveBuffers == before.liveBuffers + 3U) &&
              (live.bufferBytes == before.bufferBytes + 48U),
          "each buffer is counted, the index buffer's storage at its size");
  dev->update_buffer(made[0], data, 96);
  GeometryDesc geometry{};
  geometry.vertexBuffer = made[1];
  geometry.layout.strideBytes = 12;
  geometry.layout.attributeCount = 1U;
  geometry.layout.attributes[0] = {VertexSemantic::Position, 3, 0};
  const DeviceGeometryHandle realized = dev->create_geometry(geometry);
  geometry.vertexBuffer = made[2];
  const DeviceGeometryHandle streamed = dev->create_geometry(geometry);
  live = dev->debug_stats();
  t.check(live.bufferBytes == before.bufferBytes + 96U + 48U,
          "a grown index buffer and a realized vertex buffer count their "
          "storage, and a stream buffer none");
  dev->destroy_geometry(realized);
  dev->destroy_geometry(streamed);
  for (const DeviceBufferHandle buffer : made) {
    dev->destroy_buffer(buffer);
  }
  const DeviceDebugStats after = dev->debug_stats();
  t.check((after.liveBuffers == before.liveBuffers) &&
              (after.bufferBytes == before.bufferBytes),
          "destroying them gives the count and bytes back");
}

void test_textures(TestContext &t) {
  const RenderDevice *dev = render_device();
  const std::uint8_t pixels[4 * 4 * 4] = {};
  TextureDesc desc{};
  desc.format = TextureFormat::RGBA8;
  desc.width = 4;
  desc.height = 4;
  desc.pixels = pixels;
  const DeviceTextureHandle texture = dev->create_texture(desc);
  t.check(texture.value != 0U, "RGBA8 texture created");

  // Contract migration: updates target cpu-updatable textures now —
  // the old contract accepted updates on pixel-created textures, but
  // bgfx marks those immutable and silently discarded every update
  // (per-frame tile/light data froze at first-frame contents), so the
  // acceptance the old test pinned never actually landed texels.
  TextureDesc updatableDesc = desc;
  updatableDesc.pixels = nullptr;
  updatableDesc.cpuUpdatable = true;
  const DeviceTextureHandle updatable = dev->create_texture(updatableDesc);
  t.check(updatable.value != 0U, "cpu-updatable RGBA8 created");
  const std::uint64_t before = dropped(dev);
  dev->update_texture(updatable, pixels, 4, 2);
  t.check(dropped(dev) == before, "partial row update accepted");
  dev->update_texture(updatable, pixels, 8, 8);
  t.check(dropped(dev) == before + 1U, "oversized update dropped");

  const float hdr[2 * 2 * 3] = {1.0f, 0.5f, 0.25f, 0.0f, 0.0f, 0.0f,
                                0.0f, 0.0f, 0.0f,  0.0f, 0.0f, 0.0f};
  TextureDesc hdrDesc{};
  hdrDesc.format = TextureFormat::RGB16F;
  hdrDesc.pixelData = TexelData::F32;
  hdrDesc.width = 2;
  hdrDesc.height = 2;
  hdrDesc.pixels = hdr;
  t.check(dev->create_texture(hdrDesc).value != 0U,
          "RGB16F texture widens to RGBA16F");

  TextureDesc mismatch{};
  mismatch.format = TextureFormat::R16F;
  mismatch.pixelData = TexelData::U8;
  mismatch.width = 2;
  mismatch.height = 2;
  mismatch.pixels = pixels;
  t.check(dev->create_texture(mismatch).value == 0U,
          "format/texel encoding mismatch rejected on upload");
  mismatch.pixels = nullptr;
  t.check(dev->create_texture(mismatch).value != 0U,
          "empty creation ignores the texel encoding");

  TextureDesc depthWithPixels{};
  depthWithPixels.format = TextureFormat::Depth24;
  depthWithPixels.width = 4;
  depthWithPixels.height = 4;
  depthWithPixels.pixels = pixels;
  t.check(dev->create_texture(depthWithPixels).value == 0U,
          "depth texture rejects client texels");

  dev->destroy_texture(updatable);
  dev->destroy_texture(texture);
  dev->destroy_texture(texture); // idempotent
  const std::uint64_t afterDestroy = dropped(dev);
  dev->bind_texture_slot(0U, texture);
  t.check(dropped(dev) == afterDestroy + 1U, "stale texture bind dropped");
}

/// Wide uploads (regression test for #348): rows of exactly 65536 bytes,
/// RGBA8 at 16384 wide and F32-staged RGBA16F at 8192 wide, go through
/// texel creation, cpu-updatable creation, and a full-row update without
/// a dropped operation. The Noop renderer cannot read texels back, so the
/// row stride itself is not observable here; what this pins is that the
/// device accepts the widths the loader admits and that every staged
/// upload reaches bgfx (a wrapped 16-bit stride never rejected them, it
/// corrupted them on a real backend).
void test_wide_texture_uploads(TestContext &t) {
  const RenderDevice *dev = render_device();
  constexpr std::int32_t kWideRgba8 = 16384;
  constexpr std::int32_t kWideRgba16f = 8192;
  const std::vector<std::uint8_t> rgba8(
      static_cast<std::size_t>(kWideRgba8) * 4U, 0x7FU);
  const std::vector<float> rgba16f(static_cast<std::size_t>(kWideRgba16f) * 4U,
                                   0.5f);

  TextureDesc wide8{};
  wide8.format = TextureFormat::RGBA8;
  wide8.width = kWideRgba8;
  wide8.height = 1;
  wide8.pixels = rgba8.data();
  const std::uint64_t before = dropped(dev);
  const DeviceTextureHandle texels8 = dev->create_texture(wide8);
  t.check(texels8.value != 0U, "16384-wide RGBA8 created with texels");

  TextureDesc wide16{};
  wide16.format = TextureFormat::RGBA16F;
  wide16.pixelData = TexelData::F32;
  wide16.width = kWideRgba16f;
  wide16.height = 1;
  wide16.pixels = rgba16f.data();
  const DeviceTextureHandle texels16 = dev->create_texture(wide16);
  t.check(texels16.value != 0U, "8192-wide RGBA16F created with texels");

  TextureDesc updatable8 = wide8;
  updatable8.pixels = nullptr;
  updatable8.cpuUpdatable = true;
  const DeviceTextureHandle updatable = dev->create_texture(updatable8);
  t.check(updatable.value != 0U, "16384-wide cpu-updatable RGBA8 created");
  dev->update_texture(updatable, rgba8.data(), kWideRgba8, 1);
  t.check(dropped(dev) == before,
          "65536-byte-row creations and update all reached bgfx");

  dev->destroy_texture(texels8);
  dev->destroy_texture(texels16);
  dev->destroy_texture(updatable);
}

/// Render targets: empty-created color+depth attachments compose, as does
/// a depth-only target, and a sampled (texel-created) texture is rejected
/// as an attachment.
void test_render_targets(TestContext &t) {
  const RenderDevice *dev = render_device();
  TextureDesc colorDesc{};
  colorDesc.format = TextureFormat::RGBA16F;
  colorDesc.pixelData = TexelData::F32;
  colorDesc.width = 8;
  colorDesc.height = 8;
  const DeviceTextureHandle color = dev->create_texture(colorDesc);
  TextureDesc depthDesc{};
  depthDesc.format = TextureFormat::Depth24;
  depthDesc.width = 8;
  depthDesc.height = 8;
  const DeviceTextureHandle depth = dev->create_texture(depthDesc);
  t.check((color.value != 0U) && (depth.value != 0U),
          "attachment textures created empty");

  RenderTargetDesc targetDesc{};
  targetDesc.colorCount = 1U;
  targetDesc.colors[0].texture = color;
  targetDesc.depth.texture = depth;
  const RenderTargetHandle target = dev->create_render_target(targetDesc);
  t.check(target.value != 0U, "render target created");

  TextureDesc depth2Desc = depthDesc;
  const DeviceTextureHandle depth2 = dev->create_texture(depth2Desc);
  RenderTargetDesc target2Desc{};
  target2Desc.depth.texture = depth2;
  const RenderTargetHandle target2 = dev->create_render_target(target2Desc);
  t.check(target2.value != 0U, "depth-only target created");

  const std::uint64_t before = dropped(dev);
  dev->bind_render_target(target);
  dev->set_viewport(0, 0, 8, 8);
  dev->clear(ClearFlags::ColorDepth, 0.0f, 0.0f, 0.0f, 1.0f);
  t.check(dropped(dev) == before, "bind/viewport/clear accepted");

  const std::uint8_t texels[4] = {};
  TextureDesc sampledDesc{};
  sampledDesc.format = TextureFormat::RGBA8;
  sampledDesc.width = 1;
  sampledDesc.height = 1;
  sampledDesc.pixels = texels;
  const DeviceTextureHandle sampled = dev->create_texture(sampledDesc);
  RenderTargetDesc badDesc{};
  badDesc.colorCount = 1U;
  badDesc.colors[0].texture = sampled;
  t.check(dev->create_render_target(badDesc).value == 0U,
          "sampled texture rejected as attachment");

  dev->destroy_render_target(target);
  dev->destroy_render_target(target2);
  dev->destroy_texture(color);
  dev->destroy_texture(depth);
  dev->destroy_texture(depth2);
  dev->destroy_texture(sampled);
  present_render_device();
}

/// EXPECTATION: the device holds a render target for each slot of its
/// table, and as many again in the frame that destroys them, since bgfx
/// keeps a destroyed frame buffer until the frame ends and a resize makes a
/// view's targets anew within one. One target more is refused and counted.
void test_render_target_capacity(TestContext &t) {
  const RenderDevice *dev = render_device();
  TextureDesc colorDesc{};
  colorDesc.format = TextureFormat::RGBA8;
  colorDesc.width = 4;
  colorDesc.height = 4;
  const DeviceTextureHandle color = dev->create_texture(colorDesc);
  RenderTargetDesc targetDesc{};
  targetDesc.colorCount = 1U;
  targetDesc.colors[0].texture = color;
  targetDesc.firstPassWritesAll = true; // so none takes a pass to clear it
  std::vector<RenderTargetHandle> targets(255U); // 256 less the invalid slot
  for (int round = 0; round < 2; ++round) {
    std::size_t made = 0U;
    for (RenderTargetHandle &target : targets) {
      target = dev->create_render_target(targetDesc);
      made += (target.value != 0U) ? 1U : 0U;
    }
    t.check(made == targets.size(),
            (round == 0) ? "every slot of the target table can be filled"
                         : "and again in the frame that emptied it");
    const std::uint64_t before = dropped(dev);
    t.check((dev->create_render_target(targetDesc).value == 0U) &&
                (dropped(dev) == before + 1U),
            "a target past the table is refused and counted");
    for (const RenderTargetHandle target : targets) {
      dev->destroy_render_target(target);
    }
  }
  dev->destroy_texture(color);
  present_render_device();
}

/// EXPECTATION: a frame starts with its whole pass budget free, each bind
/// takes one pass of it, and with none free the next is dropped.
void test_frame_passes_free(TestContext &t) {
  const RenderDevice *dev = render_device();
  const std::uint32_t budget = dev->caps.maxFramePasses;
  present_render_device();
  t.check((budget != 0U) && (dev->frame_passes_free() == budget),
          "a new frame has its whole pass budget free");
  dev->bind_render_target(kBackBufferTarget);
  t.check(dev->frame_passes_free() == budget - 1U, "a bind takes one pass");
  const std::uint64_t before = dropped(dev);
  for (std::uint32_t pass = 1U; pass < budget; ++pass) {
    dev->bind_render_target(kBackBufferTarget);
  }
  t.check((dev->frame_passes_free() == 0U) && (dropped(dev) == before),
          "every pass counted free could be opened");
  dev->bind_render_target(kBackBufferTarget);
  t.check((dev->frame_passes_free() == 0U) && (dropped(dev) == before + 1U),
          "and the next is dropped");
  present_render_device();
  t.check(dev->frame_passes_free() == budget,
          "the frame after it has them all again");
}

/// target_formats reports the formats a target was made with: every
/// colour in attachment order and the depth, a depth-only target with no
/// colour, and nothing for the back buffer or a destroyed target.
void test_target_formats(TestContext &t) {
  const RenderDevice *dev = render_device();
  t.check(dev->target_formats != nullptr, "target_formats entry installed");
  const auto make = [dev](TextureFormat format) {
    TextureDesc desc{};
    desc.format = format;
    desc.width = 8;
    desc.height = 8;
    return dev->create_texture(desc);
  };
  const DeviceTextureHandle albedo = make(TextureFormat::RGBA8);
  const DeviceTextureHandle normal = make(TextureFormat::RGBA16F);
  const DeviceTextureHandle occlusion = make(TextureFormat::R32F);
  const DeviceTextureHandle depth = make(TextureFormat::Depth24);
  RenderTargetDesc mrtDesc{};
  mrtDesc.colorCount = 3U;
  mrtDesc.colors[0].texture = albedo;
  mrtDesc.colors[1].texture = normal;
  mrtDesc.colors[2].texture = occlusion;
  mrtDesc.depth.texture = depth;
  const RenderTargetHandle mrt = dev->create_render_target(mrtDesc);
  RenderTargetDesc depthOnlyDesc{};
  depthOnlyDesc.depth.texture = depth;
  const RenderTargetHandle depthOnly = dev->create_render_target(depthOnlyDesc);

  constexpr TargetFormats kMrt{.colorCount = 3U,
                               .colors = {TextureFormat::RGBA8,
                                          TextureFormat::RGBA16F,
                                          TextureFormat::R32F},
                               .hasDepth = true,
                               .depth = TextureFormat::Depth24};
  TargetFormats reported{};
  t.check(dev->target_formats(mrt, &reported) && (reported == kMrt),
          "an MRT target reports its colours in order and its depth");
  constexpr TargetFormats kDepthOnly{.hasDepth = true,
                                     .depth = TextureFormat::Depth24};
  t.check(dev->target_formats(depthOnly, &reported) && (reported == kDepthOnly),
          "a depth-only target reports no colour");
  t.check(!dev->target_formats(kBackBufferTarget, &reported),
          "the back buffer reports no formats");
  dev->destroy_render_target(mrt);
  t.check(!dev->target_formats(mrt, &reported),
          "a destroyed target reports no formats");

  dev->destroy_render_target(depthOnly);
  for (const DeviceTextureHandle texture : {albedo, normal, occlusion, depth}) {
    dev->destroy_texture(texture);
  }
  present_render_device();
}

/// CPU-updatable textures: created empty but mutable — updates are
/// accepted; a texture created WITH pixels is immutable (bgfx would
/// silently discard its updates, which froze the per-frame tile/light
/// culling data), so its update drops visibly; a cpu-updatable texture
/// is never a render target.
void test_cpu_updatable_textures(TestContext &t) {
  const RenderDevice *dev = render_device();
  TextureDesc dynDesc{};
  dynDesc.format = TextureFormat::R32F;
  dynDesc.width = 4;
  dynDesc.height = 4;
  dynDesc.pixelData = TexelData::F32;
  dynDesc.cpuUpdatable = true;
  const DeviceTextureHandle dynamic = dev->create_texture(dynDesc);
  t.check(dynamic.value != 0U, "cpu-updatable texture created empty");

  const float texels[16] = {};
  const std::uint64_t before = dropped(dev);
  dev->update_texture(dynamic, texels, 4, 4);
  t.check(dropped(dev) == before, "cpu-updatable update accepted");

  RenderTargetDesc rtDesc{};
  rtDesc.colorCount = 1U;
  rtDesc.colors[0].texture = dynamic;
  t.check(dev->create_render_target(rtDesc).value == 0U,
          "cpu-updatable texture rejected as attachment");

  TextureDesc immutableDesc = dynDesc;
  immutableDesc.cpuUpdatable = false;
  immutableDesc.pixels = texels;
  const DeviceTextureHandle immutable = dev->create_texture(immutableDesc);
  t.check(immutable.value != 0U, "pixel-created texture created");
  const std::uint64_t beforeImmutable = dropped(dev);
  dev->update_texture(immutable, texels, 4, 4);
  t.check(dropped(dev) == beforeImmutable + 1U,
          "immutable update drops visibly");

  TextureDesc conflicted = dynDesc;
  conflicted.pixels = texels;
  t.check(dev->create_texture(conflicted) == kInvalidDeviceTexture,
          "cpu-updatable with pixels rejected");

  dev->destroy_texture(dynamic);
  dev->destroy_texture(immutable);
  present_render_device();
}

/// Texture arrays (#301): layered depth targets attach per layer, layer
/// bounds are validated, non-array attachments reject a layer index,
/// and client uploads to arrays are refused.
void test_texture_arrays(TestContext &t) {
  const RenderDevice *dev = render_device();
  TextureDesc arrayDesc{};
  arrayDesc.kind = TextureKind::Tex2DArray;
  arrayDesc.format = TextureFormat::Depth24;
  arrayDesc.width = 8;
  arrayDesc.height = 8;
  arrayDesc.layers = 4;
  const DeviceTextureHandle array = dev->create_texture(arrayDesc);
  t.check(array.value != 0U, "depth array created empty");

  RenderTargetHandle layerTargets[4] = {};
  bool layersOk = true;
  for (std::int32_t layer = 0; layer < 4; ++layer) {
    RenderTargetDesc layerDesc{};
    layerDesc.depth.texture = array;
    layerDesc.depth.layer = layer;
    layerTargets[layer] = dev->create_render_target(layerDesc);
    layersOk = layersOk && (layerTargets[layer].value != 0U);
  }
  t.check(layersOk, "one depth-only target per array layer");

  RenderTargetDesc outOfRange{};
  outOfRange.depth.texture = array;
  outOfRange.depth.layer = 4;
  t.check(dev->create_render_target(outOfRange).value == 0U,
          "layer past the array bound rejected");

  TextureDesc plainDepthDesc{};
  plainDepthDesc.format = TextureFormat::Depth24;
  plainDepthDesc.width = 8;
  plainDepthDesc.height = 8;
  const DeviceTextureHandle plainDepth = dev->create_texture(plainDepthDesc);
  RenderTargetDesc layerOn2D{};
  layerOn2D.depth.texture = plainDepth;
  layerOn2D.depth.layer = 1;
  t.check(dev->create_render_target(layerOn2D).value == 0U,
          "layer index on a non-array texture rejected");

  const float texel = 0.0F;
  TextureDesc uploadedArray = arrayDesc;
  uploadedArray.format = TextureFormat::R32F;
  uploadedArray.pixelData = TexelData::F32;
  uploadedArray.pixels = &texel;
  t.check(dev->create_texture(uploadedArray) == kInvalidDeviceTexture,
          "client upload to an array rejected");

  for (RenderTargetHandle &layerTarget : layerTargets) {
    dev->destroy_render_target(layerTarget);
  }
  dev->destroy_texture(plainDepth);
  dev->destroy_texture(array);
  present_render_device();
}

/// Attachment bounds (regression test for #456): a mip level the texture
/// does not hold (negative, past the single level, past an explicit
/// chain) and a cube face cast from outside the enumeration are refused
/// at the engine boundary as dropped operations, while the last level of
/// an explicit chain and every named face attach; attachments whose
/// addressed levels differ in extent are refused, and a mip whose extent
/// matches a smaller sibling composes. The Noop renderer never sees the
/// refused descriptors, so each refusal is observable only as the
/// invalid handle plus the drop count.
void test_attachment_bounds(TestContext &t) {
  const RenderDevice *dev = render_device();

  TextureDesc flatDesc{};
  flatDesc.format = TextureFormat::RGBA8;
  flatDesc.width = 8;
  flatDesc.height = 8;
  const DeviceTextureHandle flat = dev->create_texture(flatDesc);
  TextureDesc chainDesc = flatDesc;
  chainDesc.mipLevels = 3; // 8x8, 4x4, 2x2
  const DeviceTextureHandle chain = dev->create_texture(chainDesc);
  TextureDesc cubeDesc{};
  cubeDesc.kind = TextureKind::Cube;
  cubeDesc.format = TextureFormat::RGBA8;
  cubeDesc.width = 8;
  const DeviceTextureHandle cube = dev->create_texture(cubeDesc);
  TextureDesc smallDepthDesc{};
  smallDepthDesc.format = TextureFormat::Depth24;
  smallDepthDesc.width = 4;
  smallDepthDesc.height = 4;
  const DeviceTextureHandle smallDepth = dev->create_texture(smallDepthDesc);
  t.check((flat.value != 0U) && (chain.value != 0U) && (cube.value != 0U) &&
              (smallDepth.value != 0U),
          "bounds fixtures created empty");

  const auto refused = [&](const RenderTargetDesc &desc) noexcept -> bool {
    const std::uint64_t before = dropped(dev);
    const RenderTargetHandle target = dev->create_render_target(desc);
    return (target.value == 0U) && (dropped(dev) == before + 1U);
  };
  const auto accepted = [&](const RenderTargetDesc &desc) noexcept -> bool {
    const std::uint64_t before = dropped(dev);
    const RenderTargetHandle target = dev->create_render_target(desc);
    const bool ok = (target.value != 0U) && (dropped(dev) == before);
    dev->destroy_render_target(target);
    return ok;
  };

  RenderTargetDesc desc{};
  desc.colorCount = 1U;
  desc.colors[0].texture = flat;
  desc.colors[0].mipLevel = -1;
  t.check(refused(desc), "negative mip level refused");
  desc.colors[0].mipLevel = 1;
  t.check(refused(desc), "mip past a single-level texture refused");
  desc.colors[0].mipLevel = 0;
  t.check(accepted(desc), "level 0 of a single-level texture attaches");

  desc.colors[0].texture = chain;
  desc.colors[0].mipLevel = 3;
  t.check(refused(desc), "mip past an explicit chain refused");
  desc.colors[0].mipLevel = 2;
  t.check(accepted(desc), "the last level of an explicit chain attaches");

  desc.colors[0].texture = cube;
  desc.colors[0].mipLevel = 0;
  bool facesOk = true;
  for (int face = 0; face < 6; ++face) {
    desc.colors[0].face = static_cast<CubeFace>(face);
    facesOk = facesOk && accepted(desc);
  }
  t.check(facesOk, "every named cube face attaches");
  desc.colors[0].face = static_cast<CubeFace>(6);
  t.check(refused(desc), "cube face past NegativeZ refused");
  desc.colors[0].face = static_cast<CubeFace>(-2);
  t.check(refused(desc), "cube face below the enumeration refused");

  // Extents: the addressed levels must agree; the chain's 4x4 level
  // matches the 4x4 depth texture, its 8x8 base does not.
  desc.colors[0].texture = chain;
  desc.colors[0].face = CubeFace::None;
  desc.colors[0].mipLevel = 0;
  desc.depth.texture = smallDepth;
  t.check(refused(desc), "attachments of different extents refused");
  desc.colors[0].mipLevel = 1;
  t.check(accepted(desc), "a mip matching the depth extent composes");

  dev->destroy_texture(smallDepth);
  dev->destroy_texture(cube);
  dev->destroy_texture(chain);
  dev->destroy_texture(flat);
  present_render_device();
}

/// Programs and draws: runtime source compilation no longer exists on
/// the contract (#296), parameter tokens are defined no-ops, and
/// program-less draws drop visibly.
void test_programs_and_draws(TestContext &t) {
  const RenderDevice *dev = render_device();
  const ShaderParam param = dev->shader_param(kInvalidDeviceProgram, "u_x");
  t.check(!param.valid(), "shader params resolve invalid");
  dev->set_param_f32(param, 1.0f); // defined no-op
  t.check(dev->create_timestamp_query().value == 0U,
          "timestamp queries unavailable");

  const float vertices[9] = {};
  BufferDesc vertexDesc{};
  vertexDesc.usage = BufferUsage::Vertex;
  vertexDesc.sizeBytes = sizeof(vertices);
  vertexDesc.data = vertices;
  const DeviceBufferHandle vertex = dev->create_buffer(vertexDesc);
  GeometryDesc geometryDesc{};
  geometryDesc.vertexBuffer = vertex;
  geometryDesc.layout.strideBytes = 12;
  geometryDesc.layout.attributeCount = 1U;
  geometryDesc.layout.attributes[0] = {VertexSemantic::Position, 3, 0};
  const DeviceGeometryHandle geometry = dev->create_geometry(geometryDesc);
  t.check(geometry.value != 0U, "geometry created");

  const std::uint64_t before = dropped(dev);
  dev->draw(geometry, PrimitiveTopology::Triangles, 0, 3);
  t.check(dropped(dev) == before + 1U,
          "program-less draw drops (pending Phase C)");

  dev->destroy_buffer(vertex);
  const std::uint64_t afterDestroy = dropped(dev);
  dev->draw(geometry, PrimitiveTopology::Triangles, 0, 3);
  t.check(dropped(dev) == afterDestroy + 1U, "stale vertex buffer dropped");
  dev->destroy_geometry(geometry);
  present_render_device();
}

/// Stream-access buffers (#523): every draw carries its own transient
/// copy of the CPU stream, so two batches that update one engine buffer
/// in one frame each draw their own data instead of both drawing the
/// last update. Observed through the device's transient-upload count on
/// the Noop renderer (the draws themselves drop for want of a cooked
/// program, after the stream data was already bound).
void test_stream_buffers(TestContext &t) {
  const RenderDevice *dev = render_device();
  const float vertices[9] = {};
  BufferDesc vertexDesc{};
  vertexDesc.usage = BufferUsage::Vertex;
  vertexDesc.sizeBytes = sizeof(vertices);
  vertexDesc.data = vertices;
  const DeviceBufferHandle vertex = dev->create_buffer(vertexDesc);
  const std::uint32_t indices[3] = {0U, 1U, 2U};
  BufferDesc indexDesc{};
  indexDesc.usage = BufferUsage::Index;
  indexDesc.sizeBytes = sizeof(indices);
  indexDesc.data = indices;
  const DeviceBufferHandle index = dev->create_buffer(indexDesc);
  GeometryDesc geometryDesc{};
  geometryDesc.vertexBuffer = vertex;
  geometryDesc.indexBuffer = index;
  geometryDesc.layout.strideBytes = 12;
  geometryDesc.layout.attributeCount = 1U;
  geometryDesc.layout.attributes[0] = {VertexSemantic::Position, 3, 0};
  const DeviceGeometryHandle geometry = dev->create_geometry(geometryDesc);
  t.check(geometry.value != 0U, "indexed geometry created");

  BufferDesc streamDesc{};
  streamDesc.usage = BufferUsage::Vertex;
  streamDesc.access = BufferAccess::Stream;
  const DeviceBufferHandle stream = dev->create_buffer(streamDesc);
  t.check(stream.value != 0U, "stream buffer created empty");
  VertexLayout instanceLayout{};
  instanceLayout.strideBytes = 16;
  instanceLayout.attributeCount = 1U;
  instanceLayout.attributes[0] = {VertexSemantic::InstanceModel0, 4, 0};
  t.check(dev->set_geometry_instance_stream(geometry, stream, instanceLayout),
          "stream attaches as the instance stream");

  const std::uint64_t uploadsBefore = dev->debug_stats().transientStreamUploads;
  const std::uint64_t droppedBefore = dropped(dev);
  const float batchA[8] = {1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F};
  const float batchB[4] = {2.0F, 2.0F, 2.0F, 2.0F};
  dev->update_buffer(stream, batchA, sizeof(batchA));
  dev->draw_indexed_instanced(geometry, 0, 3, 2);
  dev->update_buffer(stream, batchB, sizeof(batchB));
  dev->draw_indexed_instanced(geometry, 0, 3, 1);
  t.check(dev->debug_stats().transientStreamUploads == uploadsBefore + 2U,
          "each instanced batch bound its own transient instance data");
  t.check(dropped(dev) == droppedBefore + 2U,
          "only the program-less submits dropped");

  // An instance count past the staged bytes is refused, never read past.
  dev->draw_indexed_instanced(geometry, 0, 3, 3);
  t.check(dropped(dev) == droppedBefore + 3U,
          "instance range past the staged data dropped");
  t.check(dev->debug_stats().transientStreamUploads == uploadsBefore + 2U,
          "no transient upload for the refused range");

  // A stream-access buffer as a geometry's own vertex stream (the debug
  // line path) also draws from a per-draw transient copy.
  BufferDesc lineDesc{};
  lineDesc.usage = BufferUsage::Vertex;
  lineDesc.access = BufferAccess::Stream;
  const DeviceBufferHandle lines = dev->create_buffer(lineDesc);
  GeometryDesc lineGeometryDesc{};
  lineGeometryDesc.vertexBuffer = lines;
  lineGeometryDesc.layout.strideBytes = 12;
  lineGeometryDesc.layout.attributeCount = 1U;
  lineGeometryDesc.layout.attributes[0] = {VertexSemantic::Position, 3, 0};
  const DeviceGeometryHandle lineGeometry =
      dev->create_geometry(lineGeometryDesc);
  t.check(lineGeometry.value != 0U, "stream vertex geometry created");
  const float segment[6] = {0.0F, 0.0F, 0.0F, 1.0F, 1.0F, 1.0F};
  dev->update_buffer(lines, segment, sizeof(segment));
  const std::uint64_t lineDropped = dropped(dev);
  dev->draw(lineGeometry, PrimitiveTopology::Lines, 0, 2);
  t.check(dev->debug_stats().transientStreamUploads == uploadsBefore + 3U,
          "stream vertex draw bound transient vertices");
  t.check(dropped(dev) == lineDropped + 1U,
          "only the program-less submit dropped");
  dev->draw(lineGeometry, PrimitiveTopology::Lines, 0, 4);
  t.check(dropped(dev) == lineDropped + 2U,
          "vertex range past the staged data dropped");

  dev->destroy_geometry(lineGeometry);
  dev->destroy_buffer(lines);
  dev->destroy_geometry(geometry);
  dev->destroy_buffer(stream);
  dev->destroy_buffer(index);
  dev->destroy_buffer(vertex);
  present_render_device();
}

#ifdef ENGINE_TEST_COOKED_SHADER_DIR
/// Whole-file byte read; empty on failure (ifstream: clang-cl flags
/// fopen behind -Wdeprecated-declarations under -Werror).
std::vector<char> read_cooked(const char *name) {
  const std::string path =
      std::string(ENGINE_TEST_COOKED_SHADER_DIR) + "/" + name;
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    return {};
  }
  return std::vector<char>((std::istreambuf_iterator<char>(file)),
                           std::istreambuf_iterator<char>());
}

/// Cooked programs (#138 Phase C): binary linking, parameter and
/// sampler resolution, submitting draws, and malformed-input rejection.
void test_cooked_programs(TestContext &t) {
  const RenderDevice *dev = render_device();
  t.check(dev->caps.cookedPrograms, "caps: cooked programs available");
  t.check(dev->cooked_program_profile != nullptr &&
              (dev->cooked_program_profile()[0] != '\0'),
          "cooked profile tag published");

  const std::vector<char> vsBin =
      read_cooked("debug_line.vert.default.spirv.bin");
  const std::vector<char> fsBin =
      read_cooked("debug_line.frag.default.spirv.bin");
  t.check(!vsBin.empty() && !fsBin.empty(), "cooked proving binaries read");

  const char garbage[16] = "not-a-shader";
  t.check(dev->create_program_binary(
                 garbage, sizeof(garbage), garbage, sizeof(garbage))
                  .value == 0U,
          "malformed binaries rejected");

  const DeviceProgramHandle program = dev->create_program_binary(
      vsBin.data(), static_cast<std::ptrdiff_t>(vsBin.size()), fsBin.data(),
      static_cast<std::ptrdiff_t>(fsBin.size()));
  t.check(program.value != 0U, "cooked program linked");

  const ShaderParam viewProj = dev->shader_param(program, "uViewProjection");
  t.check(viewProj.valid(), "uniform resolved from cooked program");
  t.check(!dev->shader_param(program, "u_absent").valid(),
          "absent uniform resolves invalid");

  // Global uniform registry: bgfx uniforms are global by name, so two
  // programs declaring the same name share one token, and setting
  // through either token is correct regardless of which program is
  // bound — the cross-program token hazard (a token from program A
  // silently indexing program B's table) cannot occur.
  {
    const DeviceProgramHandle second = dev->create_program_binary(
        vsBin.data(), static_cast<std::ptrdiff_t>(vsBin.size()),
        fsBin.data(), static_cast<std::ptrdiff_t>(fsBin.size()));
    t.check(second.value != 0U, "second cooked program linked");
    const ShaderParam viewProjSecond =
        dev->shader_param(second, "uViewProjection");
    t.check(viewProjSecond.valid() &&
                (viewProjSecond.value == viewProj.value),
            "same uniform name shares one global token across programs");
    dev->bind_program(second);
    const std::uint64_t dropsBefore = dropped(dev);
    const float scale[16] = {2.0f, 0.0f, 0.0f, 0.0f, 0.0f, 2.0f,
                             0.0f, 0.0f, 0.0f, 0.0f, 2.0f, 0.0f,
                             0.0f, 0.0f, 0.0f, 1.0f};
    // Set through the FIRST program's token while the SECOND is bound.
    dev->set_param_mat4(viewProj, scale);
    t.check(dropped(dev) == dropsBefore,
            "cross-program set through a shared token is accepted");
    dev->bind_program(kInvalidDeviceProgram);
    dev->destroy_program(second);
    // Registry tokens survive the destruction of one referencing
    // program: the first program still resolves and accepts sets.
    t.check(dev->shader_param(program, "uViewProjection").valid(),
            "token survives destroying a sibling program");
  }

  dev->bind_program(program);
  const float identity[16] = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f,
                              0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f,
                              0.0f, 0.0f, 0.0f, 1.0f};
  dev->set_param_mat4(viewProj, identity);

  // A draw with a bound cooked program submits instead of dropping.
  const float vertices[21] = {};
  BufferDesc vertexDesc{};
  vertexDesc.usage = BufferUsage::Vertex;
  vertexDesc.sizeBytes = sizeof(vertices);
  vertexDesc.data = vertices;
  const DeviceBufferHandle vertex = dev->create_buffer(vertexDesc);
  GeometryDesc geometryDesc{};
  geometryDesc.vertexBuffer = vertex;
  geometryDesc.layout.strideBytes = 28;
  geometryDesc.layout.attributeCount = 2U;
  geometryDesc.layout.attributes[0] = {VertexSemantic::Position, 3, 0};
  geometryDesc.layout.attributes[1] = {VertexSemantic::Color, 4, 12};
  const DeviceGeometryHandle geometry = dev->create_geometry(geometryDesc);
  const std::uint64_t before = dropped(dev);
  dev->draw(geometry, PrimitiveTopology::Lines, 0, 3);
  t.check(dropped(dev) == before, "draw with cooked program submits");
  present_render_device();

  // Sampler resolution on the tonemap program.
  const std::vector<char> fsVs =
      read_cooked("fullscreen.vert.default.spirv.bin");
  const std::vector<char> toneFs =
      read_cooked("tonemap.frag.default.spirv.bin");
  t.check(!fsVs.empty() && !toneFs.empty(), "tonemap binaries read");
  const DeviceProgramHandle tonemap = dev->create_program_binary(
      fsVs.data(), static_cast<std::ptrdiff_t>(fsVs.size()), toneFs.data(),
      static_cast<std::ptrdiff_t>(toneFs.size()));
  t.check(tonemap.value != 0U, "tonemap program linked");
  const ShaderParam scene = dev->shader_param(tonemap, "u_sceneColor");
  const ShaderParam exposure = dev->shader_param(tonemap, "u_exposure");
  t.check(scene.valid() && exposure.valid(),
          "sampler and vec4 uniforms resolved");
  dev->bind_program(tonemap);
  dev->set_param_i32(scene, 0);
  dev->set_param_f32(exposure, 1.5f);

  dev->destroy_program(tonemap);
  dev->destroy_program(tonemap); // idempotent
  const std::uint64_t afterDestroy = dropped(dev);
  dev->bind_program(tonemap);
  t.check(dropped(dev) == afterDestroy + 1U, "stale program bind dropped");

  dev->bind_program(kInvalidDeviceProgram);
  dev->destroy_program(program);
  dev->destroy_buffer(vertex);
  dev->destroy_geometry(geometry);
  present_render_device();
}

/// How many pipelines a frame of these draws of `geometry` uses, each with
/// the bound program, culling one side while front faces wind one way. The
/// way they wind is set before the state, which must leave it as it is.
std::uint32_t culled_draw_pipelines(
    const RenderDevice *dev, DeviceGeometryHandle geometry,
    std::initializer_list<std::pair<CullMode, FrontFace>> draws) {
  for (const auto &[cull, face] : draws) {
    dev->set_front_face(face);
    dev->apply_render_state(
        RenderState{DepthTest::Disabled, false, BlendMode::Disabled, cull});
    dev->draw(geometry, PrimitiveTopology::Triangles, 0, 3);
  }
  dev->set_front_face(FrontFace::CounterClockwise);
  present_render_device();
  return dev->debug_stats().framePipelines;
}

/// Culling a side while front faces wind clockwise is culling the other
/// while they wind counter-clockwise, down to the pipeline.
void check_front_face_pipelines(TestContext &t, const RenderDevice *dev,
                                DeviceGeometryHandle geometry) {
  constexpr FrontFace kUsual = FrontFace::CounterClockwise;
  constexpr FrontFace kTurned = FrontFace::Clockwise;
  t.check(culled_draw_pipelines(
              dev, geometry,
              {{CullMode::Back, kUsual}, {CullMode::Back, kTurned}}) == 2U,
          "turned front faces cull another side of the triangles");
  t.check(culled_draw_pipelines(
              dev, geometry,
              {{CullMode::Back, kUsual}, {CullMode::Front, kTurned}}) == 1U,
          "which is the side their back is on");
  t.check(culled_draw_pipelines(
              dev, geometry,
              {{CullMode::Front, kUsual}, {CullMode::Back, kTurned}}) == 1U,
          "either way round");
  t.check(culled_draw_pipelines(
              dev, geometry,
              {{CullMode::None, kUsual}, {CullMode::None, kTurned}}) == 1U,
          "and a draw that culls nothing is the same");
}

/// The device counts the distinct pipeline keys a frame's draws used: a
/// repeated draw adds none; another render state, topology or target
/// format adds one; and the count restarts with each frame.
void test_frame_pipelines(TestContext &t) {
  const RenderDevice *dev = render_device();
  const std::vector<char> vsBin =
      read_cooked("debug_line.vert.default.spirv.bin");
  const std::vector<char> fsBin =
      read_cooked("debug_line.frag.default.spirv.bin");
  const DeviceProgramHandle program = dev->create_program_binary(
      vsBin.data(), static_cast<std::ptrdiff_t>(vsBin.size()), fsBin.data(),
      static_cast<std::ptrdiff_t>(fsBin.size()));
  const float vertices[21] = {};
  BufferDesc vertexDesc{};
  vertexDesc.usage = BufferUsage::Vertex;
  vertexDesc.sizeBytes = sizeof(vertices);
  vertexDesc.data = vertices;
  const DeviceBufferHandle vertex = dev->create_buffer(vertexDesc);
  GeometryDesc geometryDesc{};
  geometryDesc.vertexBuffer = vertex;
  geometryDesc.layout.strideBytes = 28;
  geometryDesc.layout.attributeCount = 2U;
  geometryDesc.layout.attributes[0] = {VertexSemantic::Position, 3, 0};
  geometryDesc.layout.attributes[1] = {VertexSemantic::Color, 4, 12};
  const DeviceGeometryHandle geometry = dev->create_geometry(geometryDesc);
  TextureDesc colorDesc{};
  colorDesc.format = TextureFormat::RGBA16F;
  colorDesc.width = 8;
  colorDesc.height = 8;
  const DeviceTextureHandle color = dev->create_texture(colorDesc);
  RenderTargetDesc targetDesc{};
  targetDesc.colorCount = 1U;
  targetDesc.colors[0].texture = color;
  const RenderTargetHandle target = dev->create_render_target(targetDesc);
  t.check((program.value != 0U) && (geometry.value != 0U) &&
              (target.value != 0U),
          "a program, a geometry and a target to draw with");
  present_render_device();

  const std::uint64_t before = dropped(dev);
  dev->bind_render_target(target);
  dev->bind_program(program);
  dev->apply_render_state(RenderState{DepthTest::Disabled, false,
                                      BlendMode::Disabled, CullMode::None});
  dev->draw(geometry, PrimitiveTopology::Lines, 0, 3);
  dev->draw(geometry, PrimitiveTopology::Lines, 0, 3);
  dev->apply_render_state(RenderState{DepthTest::Disabled, false,
                                      BlendMode::Alpha, CullMode::None});
  dev->draw(geometry, PrimitiveTopology::Lines, 0, 3);
  dev->draw(geometry, PrimitiveTopology::Triangles, 0, 3);
  dev->bind_render_target(kBackBufferTarget);
  dev->draw(geometry, PrimitiveTopology::Triangles, 0, 3);
  t.check(dropped(dev) == before, "every draw submits");
  present_render_device();
  t.check(dev->debug_stats().framePipelines == 4U,
          "a repeated draw adds no key; a state, a topology and a target "
          "format each add one");
  present_render_device();
  t.check(dev->debug_stats().framePipelines == 0U,
          "a frame without draws used no pipelines");
  dev->bind_program(program);
  check_front_face_pipelines(t, dev, geometry);

  dev->bind_program(kInvalidDeviceProgram);
  dev->destroy_render_target(target);
  dev->destroy_texture(color);
  dev->destroy_geometry(geometry);
  dev->destroy_buffer(vertex);
  dev->destroy_program(program);
  present_render_device();
}

/// An indexed draw reads the run of indices it names: a run inside the
/// index buffer submits, and one that starts before it, is empty or ends
/// past it is dropped and counted.
void test_index_ranges(TestContext &t) {
  const RenderDevice *dev = render_device();
  const std::vector<char> vsBin =
      read_cooked("debug_line.vert.default.spirv.bin");
  const std::vector<char> fsBin =
      read_cooked("debug_line.frag.default.spirv.bin");
  const DeviceProgramHandle program = dev->create_program_binary(
      vsBin.data(), static_cast<std::ptrdiff_t>(vsBin.size()), fsBin.data(),
      static_cast<std::ptrdiff_t>(fsBin.size()));
  const float vertices[21] = {};
  BufferDesc vertexDesc{};
  vertexDesc.usage = BufferUsage::Vertex;
  vertexDesc.sizeBytes = sizeof(vertices);
  vertexDesc.data = vertices;
  const DeviceBufferHandle vertex = dev->create_buffer(vertexDesc);
  const std::uint32_t indices[6] = {0U, 1U, 2U, 2U, 1U, 0U};
  BufferDesc indexDesc{};
  indexDesc.usage = BufferUsage::Index;
  indexDesc.sizeBytes = sizeof(indices);
  indexDesc.data = indices;
  const DeviceBufferHandle index = dev->create_buffer(indexDesc);
  GeometryDesc geometryDesc{};
  geometryDesc.vertexBuffer = vertex;
  geometryDesc.indexBuffer = index;
  geometryDesc.layout.strideBytes = 28;
  geometryDesc.layout.attributeCount = 2U;
  geometryDesc.layout.attributes[0] = {VertexSemantic::Position, 3, 0};
  geometryDesc.layout.attributes[1] = {VertexSemantic::Color, 4, 12};
  const DeviceGeometryHandle geometry = dev->create_geometry(geometryDesc);
  dev->bind_program(program);

  const std::uint64_t before = dropped(dev);
  dev->draw_indexed(geometry, 0, 3);
  dev->draw_indexed(geometry, 3, 3);
  t.check(dropped(dev) == before, "runs inside the index buffer submit");
  dev->draw_indexed(geometry, 4, 3);
  dev->draw_indexed(geometry, -1, 3);
  dev->draw_indexed(geometry, 2, 0);
  t.check(dropped(dev) == before + 3U,
          "a run past the end, before the start or empty is dropped");

  dev->bind_program(kInvalidDeviceProgram);
  dev->destroy_geometry(geometry);
  dev->destroy_buffer(index);
  dev->destroy_buffer(vertex);
  dev->destroy_program(program);
  present_render_device();
}

/// SKINNED only changes the vertex stage, so the production loader must
/// pair the flagged vertex binary with the default fragment cook instead of
/// failing the program (a fresh cook exposed this: stale dev-era
/// fragment-variant files had been masking the miss).
void test_cooked_vertex_only_variant(TestContext &t) {
  namespace fs = std::filesystem;
  const fs::path tree =
      fs::temp_directory_path() / "engine_bgfx_cooked_vfs";
  std::error_code ec;
  fs::remove_all(tree, ec);
  fs::create_directories(tree / "shaders" / "bgfx" / "cooked", ec);
  t.check(!ec, "cooked VFS tree created");
  const fs::path src{ENGINE_TEST_COOKED_SHADER_DIR};
  bool copied = true;
  for (const char *name :
       {"gbuffer.vert.SKINNED.spirv.bin", "gbuffer.frag.default.spirv.bin"}) {
    fs::copy_file(src / name, tree / "shaders" / "bgfx" / "cooked" / name,
                  fs::copy_options::overwrite_existing, ec);
    copied = copied && !ec;
  }
  t.check(copied, "variant vertex and default fragment binaries staged");

  t.check(engine::core::mount("assets", tree.string().c_str()),
          "cooked tree mounted");
  t.check(initialize_shader_system(), "shader system initialized");

  ShaderVariantDesc desc{};
  desc.vertPath = "assets/shaders/gbuffer.vert";
  desc.fragPath = "assets/shaders/gbuffer.frag";
  desc.defines = &kSkinnedDefine;
  desc.defineCount = 1U;
  const ShaderProgramHandle variant = load_shader_variant(desc);
  t.check(variant.id != 0U,
          "vertex-only variant links against the default fragment cook");

  shutdown_shader_system();
  static_cast<void>(engine::core::unmount("assets"));
  fs::remove_all(tree, ec);
}

/// PBR_FULL variant: the forward shadow/IBL sampling program must cook,
/// load through the production variant loader, and expose its shadow
/// and IBL uniforms, which the reduced fragment does not have.
void test_cooked_pbr_full_variant(TestContext &t) {
  namespace fs = std::filesystem;
  const fs::path tree =
      fs::temp_directory_path() / "engine_bgfx_pbr_full_vfs";
  std::error_code ec;
  fs::remove_all(tree, ec);
  fs::create_directories(tree / "shaders" / "bgfx" / "cooked", ec);
  const fs::path src{ENGINE_TEST_COOKED_SHADER_DIR};
  bool copied = true;
  for (const char *name :
       {"pbr.vert.default.spirv.bin", "pbr.frag.PBR_FULL.spirv.bin"}) {
    fs::copy_file(src / name, tree / "shaders" / "bgfx" / "cooked" / name,
                  fs::copy_options::overwrite_existing, ec);
    copied = copied && !ec;
  }
  t.check(copied, "PBR_FULL cooked binaries staged");

  t.check(engine::core::mount("assets", tree.string().c_str()),
          "PBR_FULL cooked tree mounted");
  t.check(initialize_shader_system(), "shader system initialized (PBR_FULL)");

  ShaderVariantDesc desc{};
  desc.vertPath = "assets/shaders/pbr.vert";
  desc.fragPath = "assets/shaders/pbr.frag";
  desc.defines = &kPbrFullDefine;
  desc.defineCount = 1U;
  const ShaderProgramHandle full = load_shader_variant(desc);
  t.check(full.id != 0U, "PBR_FULL variant links (default vertex cook)");

  const RenderDevice *dev = render_device();
  const DeviceProgramHandle prog = shader_device_program(full);
  t.check(prog != kInvalidDeviceProgram, "PBR_FULL device program published");
  t.check(dev->shader_param(prog, "uShadowAtlas").valid(),
          "cascade shadow sampler resolves on the full variant");
  t.check(dev->shader_param(prog, "uIrradianceMap").valid(),
          "IBL irradiance sampler resolves on the full variant");
  t.check(dev->shader_param(prog, "uShadowMatrix").valid(),
          "cascade matrix array resolves on the full variant");
  t.check(dev->shader_param(prog, "u_viewMatrix").valid(),
          "view matrix resolves on the full variant");

  shutdown_shader_system();
  static_cast<void>(engine::core::unmount("assets"));
  fs::remove_all(tree, ec);
}

/// INSTANCED variant: the instanced sibling programs must cook, load
/// through the production variant loader, and resolve their shared
/// uniforms — the flush binds them for batches.
void test_cooked_instanced_variant(TestContext &t) {
  namespace fs = std::filesystem;
  const fs::path tree =
      fs::temp_directory_path() / "engine_bgfx_instanced_vfs";
  std::error_code ec;
  fs::remove_all(tree, ec);
  fs::create_directories(tree / "shaders" / "bgfx" / "cooked", ec);
  const fs::path src{ENGINE_TEST_COOKED_SHADER_DIR};
  bool copied = true;
  for (const char *name :
       {"gbuffer.vert.INSTANCED.spirv.bin", "gbuffer.frag.default.spirv.bin"}) {
    fs::copy_file(src / name, tree / "shaders" / "bgfx" / "cooked" / name,
                  fs::copy_options::overwrite_existing, ec);
    copied = copied && !ec;
  }
  t.check(copied, "INSTANCED cooked binaries staged");

  t.check(engine::core::mount("assets", tree.string().c_str()),
          "INSTANCED cooked tree mounted");
  t.check(initialize_shader_system(),
          "shader system initialized (INSTANCED)");

  ShaderVariantDesc desc{};
  desc.vertPath = "assets/shaders/gbuffer.vert";
  desc.fragPath = "assets/shaders/gbuffer.frag";
  desc.defines = &kInstancedDefine;
  desc.defineCount = 1U;
  const ShaderProgramHandle handle = load_shader_variant(desc);
  t.check(handle.id != 0U, "INSTANCED variant links");

  const RenderDevice *dev = render_device();
  const DeviceProgramHandle prog = shader_device_program(handle);
  t.check(prog != kInvalidDeviceProgram,
          "INSTANCED device program published");
  t.check(dev->shader_param(prog, "uView").valid() &&
              dev->shader_param(prog, "uProjection").valid(),
          "shared view/projection uniforms resolve on the variant");
  t.check(!dev->shader_param(prog, "uModel").valid(),
          "per-draw model uniform absent (instance stream supplies it)");

  shutdown_shader_system();
  static_cast<void>(engine::core::unmount("assets"));
  fs::remove_all(tree, ec);
}
#endif // ENGINE_TEST_COOKED_SHADER_DIR

/// Each API goes by its own name, since one taken for another opens a device
/// nobody asked for; the library's own choice has none.
void test_renderer_types(TestContext &t) {
  using engine::renderer::bgfx_detail::bgfx_renderer_type;
  using Type = bgfx::RendererType;
  t.check(bgfx_renderer_type(RendererBackendChoice::Noop) == Type::Noop,
          "noop is bgfx's Noop");
  t.check(bgfx_renderer_type(RendererBackendChoice::Vulkan) == Type::Vulkan,
          "vulkan is bgfx's Vulkan");
  t.check(bgfx_renderer_type(RendererBackendChoice::OpenGL) == Type::OpenGL,
          "opengl is bgfx's OpenGL");
  t.check(bgfx_renderer_type(RendererBackendChoice::OpenGLES) == Type::OpenGLES,
          "gles is bgfx's OpenGL ES");
  t.check(bgfx_renderer_type(RendererBackendChoice::Metal) == Type::Metal,
          "metal is bgfx's Metal");
  t.check(bgfx_renderer_type(RendererBackendChoice::Direct3D11) ==
              Type::Direct3D11,
          "d3d11 is bgfx's Direct3D 11");
  t.check(bgfx_renderer_type(RendererBackendChoice::Direct3D12) ==
              Type::Direct3D12,
          "d3d12 is bgfx's Direct3D 12");
  t.check(bgfx_renderer_type(RendererBackendChoice::LibraryDefault) ==
              Type::Count,
          "the library's default leaves the choice to bgfx");
}

/// Pure translation: exact state bits, format table, sampler flags,
/// clear packing, and vertex layout building incl. gap/overlap rules.
void test_translation(TestContext &t) {
  using namespace engine::renderer::bgfx_detail;

  RenderState state{};
  state.depthTest = DepthTest::Less;
  state.depthWrite = true;
  state.blend = BlendMode::Disabled;
  state.cull = CullMode::Back;
  t.check(bgfx_state_bits(state, PrimitiveTopology::Triangles) ==
              (BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A |
               BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS |
               BGFX_STATE_CULL_CW),
          "opaque depth-tested state bits exact");
  state.depthTest = DepthTest::LessEqual;
  state.depthWrite = false;
  state.blend = BlendMode::Alpha;
  state.cull = CullMode::None;
  t.check(bgfx_state_bits(state, PrimitiveTopology::Lines) ==
              (BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A |
               BGFX_STATE_DEPTH_TEST_LEQUAL | BGFX_STATE_BLEND_ALPHA |
               BGFX_STATE_PT_LINES),
          "transparent line state bits exact");

  const BgfxTexelUpload rgb16f =
      bgfx_texel_upload(TextureFormat::RGB16F, TexelData::F32);
  t.check(rgb16f.valid && (rgb16f.format == bgfx::TextureFormat::RGBA16F) &&
              (rgb16f.op == TexelStagingOp::WidenPackHalf) &&
              (rgb16f.dstBytesPerPixel == 8),
          "RGB16F maps to widened RGBA16F halves");
  const BgfxTexelUpload r32f =
      bgfx_texel_upload(TextureFormat::R32F, TexelData::F32);
  t.check(r32f.valid && (r32f.format == bgfx::TextureFormat::R32F) &&
              (r32f.op == TexelStagingOp::Copy),
          "R32F copies byte-identical");
  t.check(!bgfx_texel_upload(TextureFormat::RGBA8, TexelData::F32).valid,
          "U8 format rejects F32 texels");

  t.check(bgfx_sampler_flags(TextureFilter::Nearest, TextureWrap::Repeat) ==
              (BGFX_SAMPLER_MIN_POINT | BGFX_SAMPLER_MAG_POINT |
               BGFX_SAMPLER_MIP_POINT),
          "nearest/repeat sampler flags exact");
  t.check(bgfx_sampler_flags(TextureFilter::Linear, TextureWrap::ClampEdge) ==
              (BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP |
               BGFX_SAMPLER_W_CLAMP),
          "linear/clamp sampler flags exact");
  t.check(bgfx_sampler_flags(TextureFilter::Anisotropic, TextureWrap::Repeat) ==
              (BGFX_SAMPLER_MIN_ANISOTROPIC | BGFX_SAMPLER_MAG_ANISOTROPIC),
          "anisotropic/repeat sampler flags exact (#850)");
  t.check(bgfx_sampler_flags(TextureFilter::Anisotropic,
                             TextureWrap::ClampEdge) ==
              (BGFX_SAMPLER_MIN_ANISOTROPIC | BGFX_SAMPLER_MAG_ANISOTROPIC |
               BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP |
               BGFX_SAMPLER_W_CLAMP),
          "anisotropic/clamp sampler flags exact");
  t.check(bgfx_reset_flags(true) ==
              (BGFX_RESET_VSYNC | BGFX_RESET_MAXANISOTROPY |
               BGFX_RESET_FLIP_AFTER_RENDER),
          "reset flags carry vsync, the device's maximum anisotropy and a "
          "present as soon as the frame is drawn");
  t.check(bgfx_reset_flags(false) ==
              (BGFX_RESET_MAXANISOTROPY | BGFX_RESET_FLIP_AFTER_RENDER),
          "reset flags carry the last two without vsync");

  t.check(bgfx_clear_rgba(1.0f, 0.0f, 0.0f, 1.0f) == 0xFF0000FFU,
          "clear color packs 0xRRGGBBAA");
  t.check(bgfx_clear_flags(ClearFlags::ColorDepth) ==
              (BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH),
          "clear flags translate");

  VertexLayout layout{};
  layout.strideBytes = 36;
  layout.attributeCount = 3U;
  layout.attributes[0] = {VertexSemantic::Position, 3, 0};
  layout.attributes[1] = {VertexSemantic::Normal, 3, 12};
  layout.attributes[2] = {VertexSemantic::TexCoord0, 2, 28}; // 4-byte gap
  bgfx::VertexLayout translated{};
  t.check(bgfx_vertex_layout(layout, &translated), "gapped layout accepted");
  t.check(translated.m_stride == 36U, "translated stride matches");

  VertexLayout overlapping = layout;
  overlapping.attributes[1].offsetBytes = 8;
  t.check(!bgfx_vertex_layout(overlapping, &translated),
          "overlapping layout rejected");
  VertexLayout instanced = layout;
  instanced.attributes[0].semantic = VertexSemantic::InstanceModel0;
  t.check(!bgfx_vertex_layout(instanced, &translated),
          "instance semantics rejected in mesh layouts");
}

} // namespace

int main() {
  TestContext t{};
  test_lifecycle(t);
  test_shutdown_frees_unrealized_staging(t);
  test_buffers(t);
  test_partial_updates_before_realization(t);
  test_textures(t);
  test_texture_memory(t);
  test_view_target_sharing_bytes(t);
  test_pass_resolves_share_bytes(t);
  test_buffer_memory(t);
  test_wide_texture_uploads(t);
  test_render_targets(t);
  test_render_target_capacity(t);
  test_frame_passes_free(t);
  test_target_formats(t);
  test_cpu_updatable_textures(t);
  test_texture_arrays(t);
  test_attachment_bounds(t);
  test_programs_and_draws(t);
  test_stream_buffers(t);
#ifdef ENGINE_TEST_COOKED_SHADER_DIR
  test_cooked_programs(t);
  test_frame_pipelines(t);
  test_index_ranges(t);
  test_cooked_vertex_only_variant(t);
  test_cooked_pbr_full_variant(t);
  test_cooked_instanced_variant(t);
#endif
  test_renderer_types(t);
  test_translation(t);
  shutdown_render_device();
  return t.finish("render_device_bgfx");
}
