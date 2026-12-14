$input v_texcoord0

// Overlay pass fragment stage: writes the surface's authored colour, its
// albedo times its albedo map plus its emissive, as it is, display-encoded
// and blended by its opacity over the finished image. No light, exposure,
// tone curve or grade touches it, so a UI plane, a mask or a colour key
// shows exactly the colour its material says.
//
// Sampler: the albedo map 0.

#include <bgfx_shader.sh>
#include "display_encoding.sh"

SAMPLER2D(u_overlayAlbedoMap, 0);

// .rgb albedo, .a opacity, linear.
uniform vec4 u_overlayColor;
// .rgb emissive, linear; .w 1 while the albedo map is the material's.
uniform vec4 u_overlayEmissive;

void main() {
    vec4 albedo = u_overlayColor;
    if (u_overlayEmissive.w > 0.5) {
        albedo *= texture2D(u_overlayAlbedoMap, v_texcoord0);
    }
    gl_FragColor = vec4(linear_to_srgb(albedo.rgb + u_overlayEmissive.rgb),
                        albedo.a);
}
