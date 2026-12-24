$input v_texcoord0

// Draws an environment's two strips (environment_strips.sh). Each texel
// takes in all the light around it, so that a sun smaller than a texel still
// counts in full, and shares it with the texels next to it by how near each
// is, so that the light keeps its direction: it moves on evenly from texel
// to texel as the sun does.

#include <bgfx_shader.sh>
#include "environment_strips.sh"

SAMPLERCUBE(u_environmentMap, 0);

// The light around the middle of `texel`, a texel of `face` in the strip
// whose faces are `side` texels wide.
vec3 light_around(int face, vec2 texel, float side) {
    // The reads across one texel of the strip. Each lies where four texels
    // of the environment meet and holds their mean, so none is left out.
    int reads = max(int(ceil(u_environmentSize.x / (2.0 * side))), 1);
    vec3 light = vec3_splat(0.0);
    float weights = 0.0;
    for (int y = 0; y < 2 * reads; ++y) {
        for (int x = 0; x < 2 * reads; ++x) {
            // From the middle of one neighbour to that of the other.
            vec2 away =
                (vec2(float(x), float(y)) + 0.5) / float(reads) - 1.0;
            vec3 direction =
                strip_direction(face, texel + 0.5 + away, side);
            float weight = (1.0 - abs(away.x)) * (1.0 - abs(away.y)) *
                           texel_share(direction);
            light +=
                textureCubeLod(u_environmentMap, direction, 0.0).rgb * weight;
            weights += weight;
        }
    }
    return light / weights;
}

void main() {
    vec2 texel = floor(gl_FragCoord.xy);
    float side = u_environmentSize.y;
    if (texel.y >= side) {
        texel.y -= side;
        side = u_environmentSize.z;
    }
    float face = floor(texel.x / side);
    texel.x -= face * side;
    // The coarse strip is the shorter one, and nothing lies beside its end.
    vec3 light = vec3_splat(0.0);
    if (face < 6.0) {
        light = light_around(int(face), texel, side);
    }
    gl_FragColor = vec4(light, 1.0);
}
