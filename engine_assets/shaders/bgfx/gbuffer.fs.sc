$input v_worldpos, v_normal, v_texcoord0, v_texcoord1, v_color0

// G-buffer fragment stage: writes the
// four MRT targets (albedo+metallic, octahedral normal+surface
// flags+roughness, emissive+AO, the mesh's render layers) from the five material texture slots (baked stages 0-4
// matching the flush's unit assignment) with the opaque-path alpha-test
// contract. Scalar and integer GL uniforms become vec4 read through .x.

#include <bgfx_shader.sh>
#include "material_uv.sh"
#include "render_layers.sh"
#include "gbuffer_normal.sh"
#include "hdr_guard.sh"

SAMPLER2D(uAlbedoTexture, 0);
SAMPLER2D(uMetallicRoughnessTexture, 1);
SAMPLER2D(uEmissiveTexture, 2);
SAMPLER2D(uOcclusionTexture, 3);
SAMPLER2D(uOpacityTexture, 4);

uniform vec4 uAlbedo;      // .xyz
uniform vec4 uMetallic;    // .x
uniform vec4 uRoughness;   // .x
uniform vec4 uAO;          // .x
uniform vec4 uEmissive;    // .xyz
uniform vec4 uHasAlbedoTexture;
uniform vec4 uHasMetallicRoughnessTexture;
uniform vec4 uHasEmissiveTexture;
uniform vec4 uHasOcclusionTexture;
uniform vec4 uHasOpacityTexture;
uniform vec4 uAlphaMode;   // .x: 0 opaque, 1 mask (blend never reaches here)
uniform vec4 uAlphaCutoff; // .x
uniform vec4 uUvTiling;    // .xy
uniform vec4 uUvOffset;    // .xy
uniform vec4 uTextureUvSets; // .x: the slots on the second UV set
uniform vec4 uRenderLayers;  // .xy: the mesh's layers, low and high 16 bits
uniform vec4 uSurfaceFlags;  // .x: the GBUFFER_FLAG_* the draw sets

void main() {
    vec2 uv0 = v_texcoord0 * uUvTiling.xy + uUvOffset.xy;
    vec2 uv1 = v_texcoord1 * uUvTiling.xy + uUvOffset.xy;
    float uvSets = uTextureUvSets.x;
    vec3 N = normalize(v_normal);

    // glTF's COLOR_0 multiplies the base colour, alpha included.
    vec3 albedo = uAlbedo.xyz * v_color0.rgb;
    if (uHasAlbedoTexture.x != 0.0) {
        albedo *= texture2D(uAlbedoTexture,
                             material_slot_uv(uvSets, 1.0, uv0, uv1)).rgb;
    }

    float metallic = uMetallic.x;
    float roughness = uRoughness.x;
    if (uHasMetallicRoughnessTexture.x != 0.0) {
        vec3 mr = texture2D(uMetallicRoughnessTexture,
                            material_slot_uv(uvSets, 2.0, uv0, uv1)).rgb;
        roughness *= mr.g;
        metallic *= mr.b;
    }

    float ao = uAO.x;
    if (uHasOcclusionTexture.x != 0.0) {
        ao *= texture2D(uOcclusionTexture,
                        material_slot_uv(uvSets, 8.0, uv0, uv1)).r;
    }

    vec3 emissive = uEmissive.xyz;
    if (uHasEmissiveTexture.x != 0.0) {
        emissive *= texture2D(uEmissiveTexture,
                               material_slot_uv(uvSets, 4.0, uv0, uv1)).rgb;
    }

    float opacity = 1.0;
    if (uHasOpacityTexture.x != 0.0) {
        opacity = texture2D(uOpacityTexture,
                            material_slot_uv(uvSets, 16.0, uv0, uv1)).r;
    }
    opacity *= v_color0.a;
    if ((int(uAlphaMode.x) == 1) && (opacity < uAlphaCutoff.x)) {
        discard;
    }

    gl_FragData[0] = vec4(albedo, metallic);
    gl_FragData[1] =
        vec4(gbuffer_encode_normal(N), uSurfaceFlags.x, roughness);
    // Emission is lighting's input, so it is stored within the half-float
    // range here rather than left for the device to round to Inf or to
    // its largest value, which devices do differently.
    gl_FragData[2] = vec4(finite_hdr(emissive), ao);
    gl_FragData[3] =
        render_layers_to_unorm8(render_layers_from_halves(uRenderLayers.xy));
}
