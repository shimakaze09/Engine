// Decal fragment stage: rebuilds the opaque surface behind the pixel from
// the G-buffer's depth, and colours it when the surface lies inside the
// decal's box and on one of its render layers. The box projects down its
// -Y axis: the surface takes the texture at its box X and Z. The colour
// leaves with its opacity as alpha, which the pass's blend covers the
// G-buffer albedo's colour with while keeping the metallic in its alpha.

#include <bgfx_shader.sh>
#include "depth_convention.sh"
#include "render_layers.sh"

SAMPLER2D(sDecalDepth, 0);
SAMPLER2D(sDecalLayers, 1);
SAMPLER2D(sDecalTexture, 2);

uniform mat4 uDecalInvViewProjection;
uniform mat4 uDecalWorldToBox;
uniform vec4 uDecalColor;  // linear rgb, opacity
uniform vec4 uDecalParams; // .xy the layers' 16-bit halves, .z texture

void main() {
    vec2 uv = gl_FragCoord.xy * u_viewTexel.xy;
    float depth = texture2D(sDecalDepth, uv).x;
    vec4 clip = vec4(ENGINE_UV_TO_NDC_XY(uv), ENGINE_DEPTH_TO_NDC(depth), 1.0);
    vec4 world = mul(uDecalInvViewProjection, clip);
    vec3 box = mul(uDecalWorldToBox, vec4(world.xyz / world.w, 1.0)).xyz;
    if (any(greaterThan(abs(box), vec3_splat(0.5)))) {
        discard;
    }
    uint surface = render_layers_from_unorm8(texture2D(sDecalLayers, uv));
    if (!render_layers_share(surface,
                             render_layers_from_halves(uDecalParams.xy))) {
        discard;
    }
    vec4 color = uDecalColor;
    if (uDecalParams.z > 0.5) {
        color *= texture2D(sDecalTexture, box.xz + 0.5);
    }
    gl_FragColor = vec4(color.rgb, clamp(color.a, 0.0, 1.0));
}
