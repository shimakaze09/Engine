// The renderer's frame entry points and lifetime: flushing a view's draw
// list, opening and closing the renderer, the Game view's size, the sky
// cubemap and each view's last image. Includes the headers for the draw
// list, lights, settings, captures and probes, so a caller of this header
// sees the whole renderer API.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "engine/math/mat4.h"
#include "engine/math/vec3.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/command_buffer_builder.h"
#include "engine/renderer/decal_draw.h"
#include "engine/renderer/device_conventions.h"
#include "engine/renderer/instance_set.h"
#include "engine/renderer/material.h"
#include "engine/renderer/particle_draw.h"
#include "engine/renderer/reflection_probes.h"
#include "engine/renderer/render_settings.h"
#include "engine/renderer/render_view.h"
#include "engine/renderer/renderer_frame_stats.h"
#include "engine/renderer/renderer_lifetime.h"
#include "engine/renderer/renderer_run_state.h"
#include "engine/renderer/scene_capture.h"
#include "engine/renderer/scene_lights.h"
#include "engine/renderer/view_post.h"

namespace engine::renderer {

struct RenderDevice;

/// Stores up to kMaxSkinPalettes palettes for the views flushed until the
/// next call; excess palettes are dropped with a log. Pass count 0 to clear.
void set_skin_palettes(const SkinPalette *palettes,
                       std::size_t count) noexcept;
/// Number of palettes currently stored for the next flush.
std::size_t skin_palette_count() noexcept;

/// One view for flush_renderer_view: which, from where, at what size, and
/// what it draws beside the scene.
struct RenderViewDesc final {
  RenderViewId id = RenderViewId::Game;
  CameraState camera{};
  /// Whether the view cut to `camera` since its last image, from another
  /// camera or another scene. Nothing moved between two such images, so
  /// motion blur leaves this one sharp.
  bool cut = false;
  /// Pixels before the render scale; 0 uses game_view_size.
  int width = 0;
  int height = 0;
  /// False draws no scene: the Game view whose panel is hidden still
  /// clears the back buffer for the editor UI.
  bool drawScene = true;
  /// Whether player mode (r_present_scene) puts the Game view's image on the
  /// back buffer. False draws the view into its targets all the same and
  /// leaves the window black, for a scene not ready to be seen. Read for the
  /// Game view only.
  bool presents = true;
  /// Whether the Game view's flush prepares the backend and the frame's
  /// lighting (the environment, the reflection probes) even when it draws
  /// no scene: for a Scene view drawn after it, which they light, or for a
  /// Game view shown without a camera. False with drawScene false makes the
  /// flush a clear of the back buffer and nothing else, for an editor
  /// showing no view of the world, as the project hub. Read for the Game
  /// view only.
  bool preparesFrame = true;
  /// Draws and ages the debug-draw queue (editor gizmos, script lines).
  /// Exactly one view per frame should: the Scene view when one renders,
  /// else the Game view.
  bool drawOverlays = true;
  /// The particles it draws after the scene's surfaces, before
  /// post-processing; null draws none. The list must outlive the flush.
  const ParticleDrawList *particles = nullptr;
  /// The decals it draws over its opaque surfaces before they are lit;
  /// null draws none. A view drawn forward draws none either: only the
  /// deferred path keeps the surfaces' albedo apart from their light.
  /// The list must outlive the flush.
  const DecalDrawList *decals = nullptr;
  /// The GPU instance sets it draws in its G-buffer, culled for its camera
  /// (instance_set.h); null draws none. A view drawn forward draws none:
  /// the runtime gives sets only while renderer_draws_instance_sets()
  /// holds. The list must outlive the flush.
  const InstanceSetList *instanceSets = nullptr;
  /// The scene's fog (render_settings.h); null when the scene authors
  /// none, which draws none. r_fog_source decides whether it is used.
  /// Read during the flush only.
  const SceneFog *fog = nullptr;
  /// How its image is finished; null finishes it with the
  /// r_tonemap_operator and r_exposure cvars and no grade. Read during
  /// the flush only.
  const ViewPostSettings *post = nullptr;
};

/// Renders one view into its own targets. The Game view goes first each
/// frame: it owns the frame's once-only work (GPU profiler frame, quality
/// preset, reflection-probe bakes, scene captures) and the back-buffer clear
/// and present, and the frame's stats are of it, or of the Scene view while
/// it draws no scene. Another view renders into its own targets only, from
/// `commandBufferView` culled for its camera. `auxiliaryView`
/// carries the commands that culling left out and the shadow and capture
/// passes still draw, each tagged by passMask.
void flush_renderer_view(const RenderViewDesc &view,
                         CommandBufferView commandBufferView,
                         const GpuMeshRegistry *registry, float timeSeconds,
                         const SceneLightData &lights,
                         CommandBufferView auxiliaryView = {}) noexcept;
/// Opens a renderer lifetime, re-arming the lazy backend initialization
/// that shutdown_renderer latched off. The backend itself is still built
/// on demand by the first flush, so this call creates no device
/// resources; it exists because the module's owner — engine::bootstrap,
/// which pairs it with shutdown_renderer — is the only thing that can
/// distinguish a new lifetime from a stray flush after teardown (no
/// global may lazily resurrect a subsystem). Calling it twice, or
/// without an intervening shutdown, is harmless.
void initialize_renderer() noexcept;
/// Shuts down the owning system for renderer. Every later flush, probe
/// bake, or other lazy entry point is a logged no-op until the next
/// initialize_renderer, rather than rebuilding the backend against the
/// device and shader system this call destroyed.
void shutdown_renderer() noexcept;
/// Why the renderer cannot draw scenes in this lifetime, or null while it
/// can or has not tried yet. The backend latches the first failure to
/// build itself, a shader program that did not load for instance, and
/// every later flush draws nothing; a view showing a scene target shows
/// this instead of the black that target holds. Cleared by
/// shutdown_renderer.
const char *scene_rendering_failure() noexcept;

/// Sets the virtual root the built-in renderer shaders load from, with
/// any trailing '/' dropped. A null, empty or overlong root is refused
/// with an Error and the previous root kept: a cut path would name a
/// different directory. No shader loads until a root is set.
bool set_shader_root_path(const char *path) noexcept;

/// The Game view's size in pixels, set by the editor's Game panel. When
/// positive, a Game view whose RenderViewDesc names no size renders at this
/// one instead of the back buffer's.
void set_game_view_size(int width, int height) noexcept;
/// The size the Game view renders at: the override when set, else the size
/// of the back buffer the frame presents to (device_back_buffer_size), which
/// follows the window once the device has reset its swapchain.
void game_view_size(int *outWidth, int *outHeight) noexcept;

/// Sets the scene's environment cubemap, or clears it with
/// kInvalidTextureHandle. A set environment is the scene's image-based
/// light (prefiltered specular and diffuse irradiance) under every sky
/// model, and r_sky_model=cubemap also draws it as the sky. The caller owns
/// the texture and must keep it loaded while it is set.
void set_skybox_texture(TextureHandle cubemap) noexcept;
/// Currently bound skybox cubemap handle (may be invalid).
TextureHandle get_skybox_texture() noexcept;

/// Device texture holding a view's final image from its last flush;
/// invalid until that view has rendered, and whenever its last flush drew
/// no scene (a Game view with no Camera), so an older frame is never shown
/// as the current one.
DeviceTextureHandle get_render_view_texture(RenderViewId view) noexcept;

/// A number that moves whenever the pipelines a view's draws need may have:
/// a setting that decides which passes draw its scene, or into what, was set
/// (r_deferred, r_taa, r_fxaa and the shadow switches), or a shader program
/// was reloaded. Main thread; cannot fail.
std::uint64_t view_pipelines_stamp() noexcept;

/// Stats of the last frame flushed. Its draws and pass times are the Game
/// view's, or the Scene view's when the Game view drew no scene, and 0 when
/// neither did; the rest is the device's, for every view together.
RendererFrameStats renderer_get_last_frame_stats() noexcept;

} // namespace engine::renderer
