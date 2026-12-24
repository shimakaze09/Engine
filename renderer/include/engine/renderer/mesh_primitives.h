// Procedural built-in mesh builders (plane, cube, sphere, cylinder, capsule,
// pyramid, grass tuft) used for bootstrap content and script-spawned
// primitives.

#pragma once

#include <cstddef>

#include "engine/renderer/mesh_loader.h"

namespace engine::renderer {

// Every builder gives its mesh positions, normals and one set of texture
// coordinates, its triangles wound counter-clockwise for outward-facing
// normals, and returns false when GPU mesh creation fails. An image lies on
// the shape as the builder says, never mirrored for whoever looks at it from
// outside; (0, 0) is its top left corner.

/// Where the plane's surface sits relative to the entity's origin: on it.
/// An object resting on a plane therefore sits at the plane's own height
/// plus the object's half extent, and placing the plane at the origin
/// puts its ground at zero. Named rather than inlined so the relationship
/// stays checkable from a test, and so a change to it moves the geometry and
/// the checks together.
inline constexpr float kBuiltinPlaneSurfaceY = 0.0F;

/// Half extent of the unit cube, and the radius of the sphere, cylinder
/// and capsule: each of those is centered on the entity's origin, so an
/// object of one rests on a surface at that surface plus its half
/// extent.
inline constexpr float kBuiltinCubeHalfExtent = 0.5F;
inline constexpr float kBuiltinSphereRadius = 0.5F;

/// 10x10 single-quad ground plane, its surface at kBuiltinPlaneSurfaceY. The
/// image covers it once, its top edge at -Z.
bool build_plane_mesh(GpuMesh *outMesh) noexcept;

/// Unit cube centered on the origin (half extent kBuiltinCubeHalfExtent).
/// Each face shows the whole image: upright on the sides, its top edge at -Z
/// on the top face and at +Z on the bottom one.
bool build_cube_mesh(GpuMesh *outMesh) noexcept;

/// UV sphere of kBuiltinSphereRadius (12 stacks x 24 slices). The image goes
/// around it once, its middle at +Z and its left and right edges meeting at
/// -Z, and its top and bottom edges are drawn together at the poles.
bool build_sphere_mesh(GpuMesh *outMesh) noexcept;

/// Capped cylinder of radius 0.5 and height 1 (24 slices). The image goes
/// around its side as around the sphere, top to bottom, and each end shows
/// the circle that fits in the image, laid as on the cube's top and bottom.
bool build_cylinder_mesh(GpuMesh *outMesh) noexcept;

/// Capsule of radius 0.5 with unit-length body (8 hemisphere stacks,
/// 16 slices). The image goes around it as around the sphere, spread evenly
/// over the way down its surface.
bool build_capsule_mesh(GpuMesh *outMesh) noexcept;

/// Triangular pyramid with unit-ish footprint and apex at y = +0.5. Each face
/// shows the triangle between the image's lower corners and the middle of its
/// top edge, which is at the apex on the sides and at +Z on the bottom.
bool build_pyramid_mesh(GpuMesh *outMesh) noexcept;

/// Fills the pyramid's CPU vertex data (12 verts x 6 floats, CCW outward
/// winding) so orientation is verifiable without a GPU; returns the float
/// count written (0 when the capacity is too small).
std::size_t fill_pyramid_vertices(float *outVerts,
                                  std::size_t capacity) noexcept;

/// Grass tuft: seven double-sided tapered blades rooted at y = 0, heights
/// around 0.5, for foliage patches. Each side of a blade shows the same
/// triangle of the image as a side of the pyramid.
bool build_grass_tuft_mesh(GpuMesh *outMesh) noexcept;

} // namespace engine::renderer
