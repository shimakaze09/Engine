// Boots the production engine on the real render device for a
// gpu-labelled test and hands the test a pipeline and an empty World to
// author a scene into. Every pixel-readback test needs the same bring-up —
// the editor bridge that captures the World, the asset working directory,
// the cvars that make a frame repeatable, the skip when no real device is
// present — so it lives here once and a test file holds only its scene and
// what it expects of the image.

#pragma once

#include "gpu_frame_capture.h"

#include "asset_root.h"
#include "cvar_int.h"
#include "engine/content/asset_metadata.h"
#include "engine/core/cvar.h"
#include "engine/engine.h"
#include "engine/math/quat.h"
#include "engine/math/transform.h"
#include "engine/renderer/mesh_primitives.h"
#include "engine/renderer/render_device.h"
#include "engine/runtime/camera_manager.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"

#include <cstdio>
#include <filesystem>
#include <system_error>

namespace engine::tests {

/// The body of a GPU scene test: authors a scene, captures frames, and
/// returns the process exit code (0 passes). Printing a line that starts
/// with "SKIPPED:" and returning 0 reports a stated skip to ctest.
using GpuSceneBody = int (*)(engine::EnginePipeline &pipeline,
                             engine::runtime::World &world);

/// Authors the scene the pipeline's very first frame draws. Most tests
/// build theirs in the body, after that frame; a test about what the first
/// frame itself leaves behind passes one of these instead. False fails the
/// test.
using GpuFirstFrameScene = bool (*)(engine::runtime::World &world);

namespace detail {

inline engine::runtime::World *g_fixtureWorld = nullptr;
inline bool g_cvarRefused = false;

inline void capture_world(engine::runtime::World *world) noexcept {
  g_fixtureWorld = world;
}
inline bool always_playing() noexcept { return true; }
inline bool never_paused() noexcept { return false; }
/// A test body's editor Scene view, or null for none.
inline bool (*g_sceneView)(engine::renderer::RenderViewDesc *) noexcept =
    nullptr;
inline bool scene_view(engine::renderer::RenderViewDesc *outView) noexcept {
  return (g_sceneView != nullptr) && g_sceneView(outView);
}
/// Whether the editor's Game view is behind another panel, so that it draws
/// nothing; a test body sets it back before it returns.
inline bool g_gameViewHidden = false;
inline bool game_view_visible() noexcept { return !g_gameViewHidden; }
/// A test body's editor overlay, run where the editor's runs: new_frame
/// before the frame's views flush, render after them, as the pipeline
/// calls EditorBridge::new_frame and ::render. Null draws none.
inline void (*g_overlayNewFrame)() noexcept = nullptr;
inline void (*g_overlayRender)() noexcept = nullptr;
inline void overlay_new_frame(float) noexcept {
  if (g_overlayNewFrame != nullptr) {
    g_overlayNewFrame();
  }
}
inline void overlay_render(float, float) noexcept {
  if (g_overlayRender != nullptr) {
    g_overlayRender();
  }
}

} // namespace detail

/// Records the outcome of a cvar set made by a test body. A refused set —
/// a misspelt name, or one not registered yet — would leave the test
/// running in a configuration it does not describe, so the fixture fails
/// the test when any was refused, whatever the body returns.
inline void checked(bool accepted, const char *what) noexcept {
  if (!accepted) {
    std::fprintf(stderr, "FAIL: cvar set refused: %s\n", what);
    detail::g_cvarRefused = true;
  }
}

/// Adds a scene object drawing one of the built-in meshes ("builtin://cube",
/// "builtin://plane", ...). kInvalidEntity when the World refuses either
/// step.
inline engine::runtime::Entity
add_builtin_mesh(engine::runtime::World &world, const char *builtinPath,
                 const engine::runtime::Transform &transform,
                 const engine::math::Vec3 &albedo) noexcept {
  const engine::runtime::Entity entity = world.create_scene_object(transform);
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId = engine::content::make_asset_id_from_path(builtinPath);
  mesh.albedo = albedo;
  mesh.roughness = 0.9F;
  if ((entity == engine::runtime::kInvalidEntity) ||
      !world.add_mesh_component(entity, mesh)) {
    return engine::runtime::kInvalidEntity;
  }
  return entity;
}

/// A floor of `extent` metres square whose surface lands where these
/// suites were framed against, whatever height the plane primitive puts
/// its own surface at.
///
/// The suites that sample named rectangles of the frame — a shadow strip
/// a twentieth of the frame tall, a left/right tile split — have those
/// rectangles tuned to one framing, measured on a GPU. When the plane's
/// surface moved to its origin the floor would have dropped half a metre
/// under all of them, lengthening the shadows they measure and moving
/// their features across the rectangles. Re-tuning needs the hardware
/// they were tuned on, and nothing about those suites is about where the
/// floor is, so the framing is held and the convention change stays in
/// the content that is about it.
inline engine::runtime::Transform
framed_floor_transform(float extent) noexcept {
  // The height the rectangles were calibrated against, as a surface
  // position rather than an entity position.
  constexpr float kFramedSurfaceY = 0.5F;
  engine::runtime::Transform transform{};
  transform.scale = engine::math::Vec3(extent, 1.0F, extent);
  transform.position = engine::math::Vec3(
      0.0F, kFramedSurfaceY - engine::renderer::kBuiltinPlaneSurfaceY, 0.0F);
  return transform;
}

/// Points the view at target from position: a Camera entity there, turned
/// toward target, as a scene authors one (only a Camera renders the game).
/// The blend is saturated at once, so the first frames already show this
/// pose rather than easing toward it.
inline bool look_from(engine::runtime::World &world,
                      const engine::math::Vec3 &position,
                      const engine::math::Vec3 &target) noexcept {
  engine::runtime::Transform transform{};
  transform.position = position;
  if (!engine::math::look_rotation(engine::math::sub(target, position),
                                   engine::math::Vec3(0.0F, 1.0F, 0.0F),
                                   &transform.rotation)) {
    return false;
  }
  const engine::runtime::Entity owner = world.create_scene_object(transform);
  engine::runtime::CameraComponent camera{};
  camera.blendSpeed = 1000.0F;
  camera.nearPlane = 0.1F;
  camera.farPlane = 200.0F;
  camera.priority = 10.0F;
  return (owner != engine::runtime::kInvalidEntity) &&
         world.add_camera_component(owner, camera);
}

/// Runs frames so a changed cvar or scene has reached the presented image.
inline bool settle_frames(engine::EnginePipeline &pipeline,
                          int frames = 6) noexcept {
  for (int frame = 0; frame < frames; ++frame) {
    if (!pipeline.execute_frame()) {
      return false;
    }
  }
  return true;
}

/// Boots the engine windowed, runs one frame, empties the World, runs
/// body, and tears everything down. Exit codes 1 to 6 are the fixture's
/// own: assets not found, bootstrap, pipeline initialization, no World, a
/// cvar the fixture could not set, a cvar the body could not set. The
/// frame that runs first is what registers the renderer's cvars, so a body
/// can set them from its first line; it does so through checked().
///
/// With firstFrameScene the World is emptied and that scene authored before
/// the first frame instead, and the body receives it as drawn: exit code 7
/// is a first-frame scene that could not be built.
///
/// r_vsync is turned off before the first frame, so that frame starts with
/// a swapchain reset (the device applies one when a frame begins); with
/// resetOnFirstFrame false r_vsync keeps its boot value and no reset is
/// issued, so every frame is presented with vsync.
inline int run_gpu_scene_test(const char *name, GpuSceneBody body,
                              GpuFirstFrameScene firstFrameScene = nullptr,
                              bool resetOnFirstFrame = true) noexcept {
  if (!engine::tests::enter_asset_root()) {
    return 1;
  }
  engine::runtime::EditorBridge bridge{};
  bridge.set_world = &detail::capture_world;
  bridge.is_playing = &detail::always_playing;
  bridge.is_paused = &detail::never_paused;
  bridge.scene_view = &detail::scene_view;
  bridge.game_view_visible = &detail::game_view_visible;
  bridge.new_frame = &detail::overlay_new_frame;
  bridge.render = &detail::overlay_render;
  engine::runtime::set_editor_bridge(&bridge);

  if (!engine::bootstrap(engine::EngineConfig{})) {
    engine::runtime::set_editor_bridge(nullptr);
    return 2;
  }

  int result = 3;
  {
    engine::EnginePipeline pipeline;
    if (pipeline.initialize(0U)) {
      result = 4;
      const engine::renderer::RenderDevice *device =
          engine::renderer::render_device();
      if ((device == nullptr) || !device->caps.cookedPrograms) {
        std::printf("SKIPPED: no render device with cooked programs\n");
        result = 0;
      } else if (detail::g_fixtureWorld != nullptr) {
        // The renderer registers most of its cvars when its backend builds
        // itself, which is on the first flush, and a set on a name that is
        // not registered yet is refused. So one frame runs before anything
        // is configured, and every set is checked: a refused one would
        // leave the test running in a configuration it does not describe.
        //
        // A frame must depend on nothing but the scene and whatever the
        // test varies: auto exposure adapts over frames, so two captures
        // of one scene would differ. Outside player mode the back buffer
        // is left black for the editor's overlay; r_present_scene is what
        // puts the final image where the readback looks.
        bool firstSceneBuilt = true;
        if (firstFrameScene != nullptr) {
          engine::runtime::reset_world(*detail::g_fixtureWorld);
          firstSceneBuilt = firstFrameScene(*detail::g_fixtureWorld);
        }
        //
        // The three that bootstrap registers are set before that frame, as
        // a game's loaded settings would be, so it already runs unthrottled
        // — and, r_vsync having left its boot value, it is also a frame on
        // which the device resets its swapchain.
        const bool configured =
            firstSceneBuilt &&
            (!resetOnFirstFrame || set_cvar_int("r_vsync", 0)) &&
            set_cvar_int("r_max_fps", 0) &&
            core::cvar_set_bool("r_present_scene", true) &&
            pipeline.execute_frame() &&
            core::cvar_set_bool("r_auto_exposure", false) &&
            core::cvar_set_bool("r_deferred", true);
        if (!firstSceneBuilt) {
          std::fprintf(stderr, "FAIL: the first-frame scene was refused\n");
          result = 7;
        } else if (!configured) {
          std::fprintf(stderr, "FAIL: the fixture could not configure the "
                               "renderer's cvars\n");
          result = 5;
        } else {
          if (firstFrameScene == nullptr) {
            engine::runtime::reset_world(*detail::g_fixtureWorld);
          }
          detail::g_cvarRefused = false;
          result = body(pipeline, *detail::g_fixtureWorld);
          if ((result == 0) && detail::g_cvarRefused) {
            result = 6;
          }
        }
      }
    }
    pipeline.teardown();
  }
  engine::runtime::set_editor_bridge(nullptr);
  engine::shutdown();
  detail::g_fixtureWorld = nullptr;

  if (result == 0) {
    std::printf("%s: done\n", name);
  }
  return result;
}

} // namespace engine::tests
