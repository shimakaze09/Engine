$input v_velocityCurrent, v_velocityPrevious

// Velocity pass fragment stage: writes how far the surface moved on
// screen since the previous frame, in uv, as this frame's position less
// the previous one's, with .z 1 to say a velocity is there; temporal AA
// reads the previous resolve at the pixel less it. The scene pass drew
// these surfaces through other vertex stages whose depth may differ in
// the last bits, so instead of a depth test the fragment is kept while it
// lies within kDepthTolerance of the nearest surface drawn there,
// measured in view distance. A surface that was behind the camera a frame
// ago has no position on screen to move from: the fragment is discarded,
// and the resolve reprojects the pixel's depth instead.
//
// Sampler: the scene depth 0 (velocity.sh).

#include <bgfx_shader.sh>
#include "velocity.sh"

void main() {
    gl_FragColor = velocity_of(gl_FragCoord, v_velocityCurrent,
                               v_velocityPrevious);
}
