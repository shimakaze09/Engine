// Declares the view textures: each render view's device textures for its
// targets, shared between targets of one description whose frame
// resources' lifetimes never overlap, as Unreal's RDG and Frostbite's
// FrameGraph alias their transient targets.

#pragma once

#include "engine/renderer/frame_resource_lifetime.h"
#include "engine/renderer/render_device.h"

#include <cstddef>

namespace engine::renderer {

/// The view textures one view may hold at once: its own nine targets and
/// the view-sized targets its passes make, twice over, since a resize
/// makes the new set before it lets go of the old.
inline constexpr std::size_t kMaxViewTextures = 32U;

/// A texture of view `view` described by `desc`, held for `lifetime`: one
/// the view already holds with that description when no holder's lifetime
/// overlaps `lifetime`, else a new one. Invalid, logged, when the
/// device refuses it or the view already holds kMaxViewTextures. Pair each
/// with release_view_texture. Render thread; allocates nothing.
DeviceTextureHandle
acquire_view_texture(std::size_t view, const TextureDesc &desc,
                     const FrameResourceLifetime &lifetime) noexcept;

/// Gives back the hold on `texture` taken for `lifetime`; the texture is
/// destroyed with its last hold, so a render target over it goes first.
/// A texture the view does not hold is ignored. Render thread.
void release_view_texture(std::size_t view, DeviceTextureHandle texture,
                          const FrameResourceLifetime &lifetime) noexcept;

/// The device textures view `view` holds, counted once however many hold
/// each. Cannot fail.
std::size_t view_texture_count(std::size_t view) noexcept;

/// Destroys every view texture still held, logging a Warning with how many
/// a holder never gave back. Called once every holder should have
/// released its own (shutdown_pass_resources). Render thread.
void destroy_view_textures() noexcept;

} // namespace engine::renderer
