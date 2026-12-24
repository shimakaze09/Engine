// Names the attachment formats of every render target the engine's passes
// draw into. Each target is made with the formats its declaration here
// names, and every pass that binds it declares the same one
// (PassAttachments::formats), so a format has one owner, and a bind is
// checked against the target it names. A backend that builds its pipelines
// ahead of time, as Vulkan, Direct3D 12, Metal and the SDL3 GPU API do,
// learns them from the pass's declaration.

#pragma once

#include "engine/renderer/render_device.h"

namespace engine::renderer {

/// The view's scene: HDR colour, which lighting, the sky, particles and
/// the debug overlay draw into, over the depth the scene was drawn with.
inline constexpr TargetFormats kSceneFormats{.colorCount = 1U,
                                             .colors = {TextureFormat::RGBA16F},
                                             .hasDepth = true,
                                             .depth = TextureFormat::Depth24};

/// The G-buffer: albedo, the octahedral normal with the surface's flags
/// and roughness, emissive and occlusion, then the surface's render
/// layers, over depth. The emissive is HDR, as
/// the scene is: emission above 1 is what bloom picks up, and an 8-bit
/// target would clamp it on every deferred surface while the same material
/// glows when forward-shaded. The layers are the mesh's 32-bit mask a byte
/// a channel, which UNORM8 stores exactly (n / 255 reads back as n).
inline constexpr TargetFormats kGBufferFormats{
    .colorCount = 4U,
    .colors = {TextureFormat::RGBA8, TextureFormat::RGBA16F,
               TextureFormat::RGBA16F, TextureFormat::RGBA8},
    .hasDepth = true,
    .depth = TextureFormat::Depth24};

/// The tonemapped view, LDR and without depth, which the present samples.
inline constexpr TargetFormats kFinalColorFormats{
    .colorCount = 1U, .colors = {TextureFormat::RGBA8}};

/// The G-buffer's albedo alone, which the decal pass draws into while it
/// samples the G-buffer's depth and layers.
inline constexpr TargetFormats kGBufferAlbedoFormats{
    .colorCount = 1U, .colors = {TextureFormat::RGBA8}};

/// The raw and the blurred ambient occlusion, one channel each.
inline constexpr TargetFormats kOcclusionFormats{
    .colorCount = 1U, .colors = {TextureFormat::R32F}};

/// Every post-chain target: TAA history, depth of field, motion blur and
/// its tiles, bloom and the auto-exposure chain.
inline constexpr TargetFormats kPostChainFormats{
    .colorCount = 1U, .colors = {TextureFormat::RGBA16F}};

/// Screen-space motion. RGBA, not RG: the device clears to 8-bit values,
/// so a texel cannot be cleared to a mark outside any motion, and .z says
/// it was written.
inline constexpr TargetFormats kVelocityFormats{
    .colorCount = 1U, .colors = {TextureFormat::RGBA16F}};

/// The shadow atlas's tiles and the point lights' cube faces: depth only.
inline constexpr TargetFormats kShadowDepthFormats{
    .hasDepth = true, .depth = TextureFormat::Depth24};

/// A scene capture: the LDR colour materials sample, over its own depth.
inline constexpr TargetFormats kCaptureFormats{.colorCount = 1U,
                                               .colors = {TextureFormat::RGBA8},
                                               .hasDepth = true,
                                               .depth = TextureFormat::Depth24};

/// A reflection probe's capture face: HDR, since the environment bake
/// reads the cube as a sky, over the depth the face was drawn with.
inline constexpr TargetFormats kProbeFaceFormats{
    .colorCount = 1U,
    .colors = {TextureFormat::RGB16F},
    .hasDepth = true,
    .depth = TextureFormat::Depth24};

/// What an environment bake draws, HDR: a face of its cubemaps, the
/// irradiance and the prefiltered radiance, and the strips they are summed
/// from.
inline constexpr TargetFormats kBakeFaceFormats{
    .colorCount = 1U, .colors = {TextureFormat::RGB16F}};

/// The split-sum environment BRDF table: a scale and a bias.
inline constexpr TargetFormats kBrdfLutFormats{
    .colorCount = 1U, .colors = {TextureFormat::RG16F}};

} // namespace engine::renderer
