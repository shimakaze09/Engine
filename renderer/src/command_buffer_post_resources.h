// Declares private post-processing resource helpers (bloom and luminance
// mip chains, SSAO kernel/noise) shared by backend init/teardown and the
// frame flush. Split out of command_buffer.cpp (REVIEW_FINDINGS A1).

#pragma once

#include <cstdint>

#include "command_buffer_context.h"

namespace engine::renderer {

/// An RGBA16F post-chain texture `w` x `h`, linearly filtered and clamped
/// at its edges; kInvalidDeviceTexture when the device refuses it.
DeviceTextureHandle create_post_chain_texture(const RenderDevice *dev, int w,
                                              int h) noexcept;
/// A colour-only render target over `color`; an invalid handle when there
/// is no texture or the device refuses it.
RenderTargetHandle create_post_chain_target(const RenderDevice *dev,
                                            DeviceTextureHandle color) noexcept;
/// (Re)allocates the bloom mip chain when the drawable size changes.
/// Transactional: any creation failure releases the partial chain, records
/// the failed size so the retry happens on resize instead of every frame,
/// and returns false; true means the full chain is ready.
bool ensure_bloom_resources(BackendState &b, int width, int height) noexcept;
/// Releases the bloom mip chain textures and framebuffers.
void destroy_bloom_resources(BackendState &b) noexcept;
/// (Re)allocates the luminance averaging mip chain and the two 1x1
/// exposure targets when the size changes; same transactional creation and
/// failure contract as the bloom chain. New targets hold no exposure yet.
bool ensure_luminance_resources(BackendState &b, int width,
                                int height) noexcept;
/// Releases the luminance mip chain and exposure textures and framebuffers.
void destroy_luminance_resources(BackendState &b) noexcept;
/// Fills kernel with `count` SSAO hemisphere sample vectors.
void generate_ssao_kernel(float *kernel, int count) noexcept;
/// Creates the SSAO rotation noise texture and returns its GPU id.
DeviceTextureHandle create_ssao_noise_texture() noexcept;

} // namespace engine::renderer
