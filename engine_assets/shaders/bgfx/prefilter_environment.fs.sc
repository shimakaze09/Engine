$input v_dir

// Bakes an environment for surfaces of one roughness. Each texel holds the
// light such a surface sends on when seen along its normal, the view having
// no place in a cube map looked up by direction: the mean of the light from
// all around, weighted by the GGX lobe and by the cosine.
//
// At roughness 1 the lobe is even and only the cosine is left. The mean is
// then the cosine-weighted radiance around the normal, E / pi, so the same
// pass draws the diffuse irradiance map: the shaders light a Lambertian
// surface as irradianceMap * albedo, and such a surface leaves with
// albedo / pi times the irradiance E.
//
// The mean is taken over every texel of the environment's strips
// (environment_strips.sh), not over samples. No light is missed and none
// counted twice, so a small bright sun lights a surface evenly.
//
// Scalar uniforms are vec4 read through .x.

#include <bgfx_shader.sh>
#include "environment_strips.sh"

SAMPLERCUBE(u_environmentMap, 0);
SAMPLER2D(u_environmentStrips, 1);

uniform vec4 u_roughness; // .x

// The cosine of the angle to the normal, 26 degrees, past which only the
// coarse strip is read. However narrow a lobe is, that far out it changes
// little from one of that strip's texels to the next.
#define FINE_RIM 0.9

// The part of the light from one direction that is read from the fine strip;
// the coarse one gives the rest. It falls off evenly from the lobe's middle,
// so that light leaves no edge where it passes from one strip to the other.
float fine_part(float nDotL) {
    return smoothstep(FINE_RIM, 1.0, nDotL);
}

// What the light of a texel in `direction`, as strip_direction gives it,
// counts for: the lobe's density there, the cosine, and how much of the
// sphere the texel covers. With the view along the normal, the half vector
// is half way from the normal to the light, and its cosine squared is
// (1 + nDotL) / 2.
float light_weight(vec3 direction, float nDotL) {
    float a = u_roughness.x * u_roughness.x;
    float spread = 0.5 * (1.0 + nDotL) * (a * a - 1.0) + 1.0;
    return nDotL * texel_share(direction) / (spread * spread);
}

// The strips' texel at (x, y), counted `weight` times: its light in .rgb and
// the weight in .a.
vec4 weighted_light(int x, int y, float weight) {
    return weight * vec4(texelFetch(u_environmentStrips, ivec2(x, y), 0).rgb,
                         1.0);
}

// The fine strip's part of the light from the coarse strip's texel (x, y) of
// `face`.
vec4 fine_light(vec3 normal, int face, int x, int y) {
    int side = int(u_environmentSize.y);
    int across = side / int(u_environmentSize.z);
    vec4 light = vec4_splat(0.0);
    for (int row = y * across; row < (y + 1) * across; ++row) {
        for (int column = x * across; column < (x + 1) * across; ++column) {
            vec3 direction = strip_direction(
                face, vec2(float(column), float(row)) + 0.5, float(side));
            float nDotL = dot(normal, normalize(direction));
            if (nDotL > FINE_RIM) {
                light += weighted_light(
                    face * side + column, row,
                    light_weight(direction, nDotL) * fine_part(nDotL));
            }
        }
    }
    // Together these texels cover what the coarse one does.
    return light / float(across * across);
}

// The mean of the light around `normal`, as a surface of this roughness
// takes it in.
vec3 lobe_mean(vec3 normal) {
    int side = int(u_environmentSize.z);
    int firstRow = int(u_environmentSize.y);
    // The cosine at which a coarse texel's nearest corner is at the rim.
    float reach = FINE_RIM - 0.7 / u_environmentSize.z;
    vec4 light = vec4_splat(0.0);
    for (int face = 0; face < 6; ++face) {
        for (int y = 0; y < side; ++y) {
            for (int x = 0; x < side; ++x) {
                vec3 direction = strip_direction(
                    face, vec2(float(x), float(y)) + 0.5, float(side));
                float nDotL = dot(normal, normalize(direction));
                if (nDotL > 0.0) {
                    light += weighted_light(
                        face * side + x, firstRow + y,
                        light_weight(direction, nDotL) *
                            (1.0 - fine_part(nDotL)));
                }
                if (nDotL > reach) {
                    light += fine_light(normal, face, x, y);
                }
            }
        }
    }
    return light.rgb / light.a;
}

void main() {
    vec3 normal = normalize(v_dir);
    vec3 light;
    if (u_roughness.x > 0.0) {
        light = lobe_mean(normal);
    } else {
        // A mirror sends on what comes from one direction: the environment's
        // level whose texels are as wide as the ones being drawn.
        float level =
            max(log2(u_environmentSize.x / u_environmentSize.w), 0.0);
        light = textureCubeLod(u_environmentMap, normal, level).rgb;
    }
    gl_FragColor = vec4(light, 1.0);
}
