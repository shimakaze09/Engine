$input v_texcoord0

// SSAO blur: averages the occlusion over the four by four texels its noise
// tiles by, so nothing of the noise's pattern is left in it.

#include <bgfx_shader.sh>

SAMPLER2D(u_ssaoInput, 0);

uniform vec4 u_texelSize; // .xy

void main() {
    float result = 0.0;
    for (int x = -2; x <= 2; ++x) {
        for (int y = -2; y <= 2; ++y) {
            vec2 offset = vec2(float(x), float(y)) * u_texelSize.xy;
            // Centred on the texel, four texels reach half way into the
            // fifth at either end. Those two hold the same texel of the
            // noise's tile, which so counts once, as the others do.
            float weight = ((x == -2 || x == 2) ? 0.5 : 1.0) *
                           ((y == -2 || y == 2) ? 0.5 : 1.0);
            result += weight * texture2D(u_ssaoInput, v_texcoord0 + offset).r;
        }
    }
    gl_FragColor = vec4_splat(result / 16.0);
}
