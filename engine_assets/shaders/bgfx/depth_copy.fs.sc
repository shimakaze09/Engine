$input v_texcoord0

// Depth-seed pass: copies the G-buffer depth into the bound target's depth
// attachment through a fullscreen draw, so the sky, forward and transparent
// draws after the deferred lighting test against its surfaces. The pass
// state masks color writes off and forces DepthTest::Always so every texel
// lands.

#include <bgfx_shader.sh>

SAMPLER2D(uDepth, 0);

void main() {
    gl_FragDepth = texture2D(uDepth, v_texcoord0).r;
    gl_FragColor = vec4_splat(0.0);
}
