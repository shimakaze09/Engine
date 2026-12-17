// Declares how scene captures, which draw forward offscreen, draw the GPU
// instance sets the camera drew: each capture culls the sets into its own
// list (instance_set_pass.h) before its target is bound, then draws each
// set it kept in one indirect draw through the forward instance-list
// program (pbr_instance_list.vs.sc). Reflection probes bake before the
// camera's culls run, so they still draw a set's first instances as
// commands.

#pragma once

#include <cstdint>

#include "engine/math/mat4.h"
#include "engine/renderer/render_device.h"

namespace engine::renderer {

struct FrameFlushContext;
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

/// Draws, into the bound target with `program`'s material uniforms, each
/// set `camera.setView` culled, lit by the scene lights in reach of the
/// camera, then binds `restore` again. Does nothing when `camera.setView`
/// is 0.
void draw_offscreen_instance_sets(const OffscreenSceneInputs &inputs,
                                  const OffscreenCamera &camera,
                                  const ForwardDrawProgram &program,
                                  DeviceProgramHandle restore) noexcept;

} // namespace engine::renderer
