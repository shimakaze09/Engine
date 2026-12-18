// Declares how the views drawn forward offscreen, scene captures and
// reflection probes, draw GPU instance sets: each capture culls the sets
// the camera drew into its own
// list (instance_set_pass.h) before its target is bound, then draws each
// set it kept in one indirect draw through the forward instance-list
// program (pbr_instance_list.vs.sc). A reflection probe bakes before the
// camera's culls run, so it uploads and culls the sets itself, once for
// its six faces.

#pragma once

#include <cstdint>

#include "engine/math/mat4.h"
#include "engine/math/vec3.h"
#include "engine/renderer/render_device.h"

namespace engine::renderer {

struct BackendState;
struct FrameFlushContext;
struct RenderViewDesc;
struct InstanceSetResources;
struct ForwardDrawProgram;
struct OffscreenCamera;
struct OffscreenSceneInputs;

/// Records the culls of scene capture `capture` against its
/// `viewProjection` for the sets of `sets` on one of `layers`, outside any
/// target. Returns the instance-set view its draws read, or 0 when it
/// draws none: `sets` is null (the view draws no sets, or the forward
/// list program is unavailable), the camera drew no sets this view, or
/// `capture` is past kMaxSceneCaptures.
std::uint32_t
record_capture_instance_sets(FrameFlushContext &ctx,
                             const InstanceSetResources *sets,
                             std::uint32_t capture, std::uint32_t layers,
                             const math::Mat4 &viewProjection) noexcept;

/// Uploads the changed sets of `inputs` and records the reflection probe
/// view's culls of those on one of `layers` inside the cube of half-size
/// `reach` metres around `center` (the probe and its capture distance),
/// outside any target and without the camera, which has not culled yet
/// when probes bake. Returns the view its six faces draw, or 0 when it
/// draws none (`inputs.sets` null, or no sets).
std::uint32_t record_probe_instance_sets(const OffscreenSceneInputs &inputs,
                                         const math::Vec3 &center, float reach,
                                         std::uint32_t layers) noexcept;

/// Gives `inputs` the forward programs a reflection probe bake draws with,
/// and, where the renderer draws instance sets
/// (renderer_draws_instance_sets), the view's sets and the probe's
/// recording, so the probe baking in the view's flush culls and draws them.
void attach_probe_draws(BackendState &backend, const RenderViewDesc &view,
                        OffscreenSceneInputs *inputs) noexcept;

/// Draws, into the bound target with `program`'s material uniforms, each
/// set `camera.setView` culled, lit by the scene lights in reach of the
/// camera, then binds `restore` again. Does nothing when `camera.setView`
/// is 0.
void draw_offscreen_instance_sets(const OffscreenSceneInputs &inputs,
                                  const OffscreenCamera &camera,
                                  const ForwardDrawProgram &program,
                                  DeviceProgramHandle restore) noexcept;

} // namespace engine::renderer
