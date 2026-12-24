$input v_texcoord0

// SSAO hemisphere-kernel stage: the
// kernel arrives as the flat vec4 array shared with GLSL (xyz used);
// sampler stages baked to the flush's unit assignment (depth 0,
// normal 1, noise 2). Scalar GL uniforms become vec4 read through .x.
// The kernel loop's depth sample uses explicit LOD 0 (single-mip
// input, identical texel) so the dx11 profile's fxc keeps the loop
// rolled instead of force-unrolling around a gradient instruction.

#include <bgfx_shader.sh>
#include "gbuffer_normal.sh"

// Clip-depth convention: the GLSL-family profiles (glsl/essl) run on GL
// APIs with NDC z in [-1, 1]; every other profile (spirv/metal) runs a
// zero-to-one API. The CPU builds matching projection matrices
// (DeviceCaps::depthZeroToOne), so depth<->NDC mapping keys off the
// shader language.
#if BGFX_SHADER_LANGUAGE_GLSL
#define ENGINE_DEPTH_TO_NDC(d) ((d) * 2.0 - 1.0)
#define ENGINE_CLIP_Z_TO_DEPTH(z) ((z) * 0.5 + 0.5)
#define ENGINE_NDC_XY_TO_UV(xy) ((xy) * 0.5 + 0.5)
#define ENGINE_UV_TO_NDC_XY(uv) ((uv) * 2.0 - 1.0)
#else
#define ENGINE_DEPTH_TO_NDC(d) (d)
#define ENGINE_CLIP_Z_TO_DEPTH(z) (z)
// y-down APIs store a direct render's ndc.y = +1 at texture row v = 0,
// so ndc<->uv conversions flip v (fullscreen.vs.sc explains the parity
// rule): reconstruction undoes the fullscreen stage's flipped
// v_texcoord0, and the kernel's projected sample flips back into
// G-buffer texel space — otherwise both positions mirror vertically.
#define ENGINE_NDC_XY_TO_UV(xy) (vec2(0.5, -0.5) * (xy) + 0.5)
#define ENGINE_UV_TO_NDC_XY(uv) (vec2(2.0, -2.0) * (uv) + vec2(-1.0, 1.0))
#endif


SAMPLER2D(u_gBufferDepth, 0);
SAMPLER2D(u_gBufferNormal, 1);
SAMPLER2D(u_noiseTexture, 2);

uniform vec4 u_samples[32];  // xyz: hemisphere kernel
uniform mat4 u_projection;
uniform mat4 u_invProjection;
uniform mat4 u_viewMat;
uniform vec4 u_noiseScale;   // .xy
uniform vec4 u_radius;       // .x
uniform vec4 u_bias;         // .x

// How far above the shaded surface's own plane what hides a sample must
// rise to occlude the surface, in metres for each metre it is away. A
// 24-bit depth places a point less exactly than this only beyond 1.6 km,
// with the near plane at 0.1 m.
#define SSAO_RISE 0.001

vec3 reconstruct_view_pos(vec2 uv, float depth) {
    float z = ENGINE_DEPTH_TO_NDC(depth);
    vec4 clip = vec4(ENGINE_UV_TO_NDC_XY(uv), z, 1.0);
    vec4 view = mul(u_invProjection, clip);
    return view.xyz / view.w;
}

void main() {
    float depth = texture2D(u_gBufferDepth, v_texcoord0).r;
    if (depth >= 1.0) {
        gl_FragColor = vec4_splat(1.0);
        return;
    }

    vec3 fragPos = reconstruct_view_pos(v_texcoord0, depth);
    vec3 worldNormal =
        gbuffer_decode_normal(texture2D(u_gBufferNormal, v_texcoord0).rg);
    // w = 0 applies the view rotation alone, the same on every profile.
    vec3 normal = normalize(mul(u_viewMat, vec4(worldNormal, 0.0)).xyz);

    vec3 randomVec =
        texture2D(u_noiseTexture, v_texcoord0 * u_noiseScale.xy).rgb;
    vec3 tangent = normalize(randomVec - normal * dot(randomVec, normal));
    vec3 bitangent = cross(normal, tangent);
    // The kernel's +z is the normal, so the basis vectors are the columns.
    // mtxFromCols, not mat3(a, b, c): on the HLSL-family profiles
    // (spirv, dx, metal) a vector-built matrix takes them as rows, which
    // turned the hemisphere away from the normal and let flat surfaces
    // occlude themselves.
    mat3 TBN = mtxFromCols(tangent, bitangent, normal);

    // The noise tiles every four texels, so its scale counts them in fours.
    vec2 texels = u_noiseScale.xy * 4.0;
    float occlusion = 0.0;
    for (int i = 0; i < 32; ++i) {
        vec3 samplePos =
            fragPos + mul(TBN, u_samples[i].xyz) * u_radius.x;
        vec4 offset = mul(u_projection, vec4(samplePos, 1.0));
        offset.xyz /= offset.w;
        // The depth is point sampled: it is a surface's at the centre of
        // the texel read, and only there does it give a point on it.
        vec2 texel = floor(ENGINE_NDC_XY_TO_UV(offset.xy) * texels);
        vec2 uv = (clamp(texel, vec2_splat(0.0), texels - vec2_splat(1.0)) +
                   vec2_splat(0.5)) / texels;
        float sampleDepth = texture2DLod(u_gBufferDepth, uv, 0.0).r;
        vec3 sampleViewPos = reconstruct_view_pos(uv, sampleDepth);
        float rangeCheck = smoothstep(
            0.0, 1.0, u_radius.x / abs(fragPos.z - sampleViewPos.z));
        // What hides the sample occludes the surface only when it rises
        // above it. Where a texel covers more of the surface than the
        // radius reaches, as it does of ground far away, a sample is
        // looked up in the very texel it was taken from, and open ground
        // would darken itself toward the horizon.
        bool rises = dot(sampleViewPos - fragPos, normal) >
                     SSAO_RISE * abs(fragPos.z);
        bool hides = sampleViewPos.z >= samplePos.z + u_bias.x;
        occlusion += (rises && hides) ? rangeCheck : 0.0;
    }
    gl_FragColor = vec4_splat(1.0 - (occlusion / 32.0));
}
