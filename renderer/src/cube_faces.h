// The six faces of a cube map as the engine draws them: the view along each,
// and a projection whose picture a lookup in the cube map reads the right way
// up on the live device. Every pass that draws into a cube map takes its
// faces from here: the environment bakes, the reflection probes and the
// point lights' shadow maps.

#pragma once

#include <cstddef>

#include "engine/math/mat4.h"
#include "engine/math/vec3.h"
#include "engine/renderer/render_device.h"

namespace engine::renderer {

inline constexpr std::size_t kCubeFaceCount = 6U;

/// The view from the world position `position` along face `face` of a cube
/// map, below kCubeFaceCount and in the order of CubeFace.
math::Mat4 cube_face_view(const math::Vec3 &position,
                          std::size_t face) noexcept;

/// The quarter-turn projection of a face, between planes `nearPlane` and
/// `farPlane` metres away, in the live device's clip depth.
///
/// A lookup counts a face's rows from the first one in memory, which is the
/// bottom of a picture on the OpenGL family and its top everywhere else, so
/// there the projection turns the picture over. That turns every triangle's
/// winding over with it: a pass that drops back faces does it through
/// cube_face_back_cull.
math::Mat4 cube_face_projection(float nearPlane, float farPlane) noexcept;

/// The cull mode that drops the triangles facing away from the camera in a
/// picture drawn through cube_face_projection.
CullMode cube_face_back_cull() noexcept;

} // namespace engine::renderer
