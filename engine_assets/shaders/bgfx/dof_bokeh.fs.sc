$input v_texcoord0

// Depth-of-field bokeh gather, at half resolution: a disk of samples on a
// golden-angle spiral out to the largest circle drawn. A sample lights
// this texel when its own circle reaches it. Far samples are kept to the
// centre's own circle, so the background never bleeds over what is in
// focus in front of it; near samples spread over everything behind them.
// Background and foreground are averaged apart and the foreground laid
// over by the share of the disk it covers, which alpha carries to the
// composite (scatter-as-gather, Jimenez 2014). Sampler: prefiltered 0.

#include <bgfx_shader.sh>
#include "dof_common.sh"

SAMPLER2D(u_dofSource, 0);

// .xy one half-resolution texel in uv.
uniform vec4 u_dofTexel;

#define DOF_SAMPLES 48
#define GOLDEN_ANGLE 2.39996323

void main() {
    vec4 centre = texture2DLod(u_dofSource, v_texcoord0, 0.0);
    // Circles at half resolution are half as wide in texels.
    float centreFar = max(centre.a * 0.5, 0.0);
    float maxRadius = u_dofLens.z * 0.5;
    vec3 background = vec3_splat(0.0);
    vec3 foreground = vec3_splat(0.0);
    float backgroundWeight = 0.0;
    float foregroundWeight = 0.0;
    for (int i = 0; i < DOF_SAMPLES; ++i) {
        float fraction = (float(i) + 0.5) / float(DOF_SAMPLES);
        float dist = sqrt(fraction) * maxRadius;
        float angle = float(i) * GOLDEN_ANGLE;
        vec2 offset = vec2(cos(angle), sin(angle)) * dist;
        vec4 s = texture2DLod(u_dofSource,
                              v_texcoord0 + offset * u_dofTexel.xy, 0.0);
        float radius = s.a * 0.5;
        float farWeight = clamp(min(max(radius, 0.0), centreFar) - dist + 1.0,
                          0.0, 1.0);
        float nearWeight = (radius < -0.5)
                         ? clamp(-radius - dist + 1.0, 0.0, 1.0)
                         : 0.0;
        background += s.rgb * farWeight;
        backgroundWeight += farWeight;
        foreground += s.rgb * nearWeight;
        foregroundWeight += nearWeight;
    }
    vec3 back = (backgroundWeight > 0.0) ? (background / backgroundWeight)
                                         : centre.rgb;
    vec3 front = (foregroundWeight > 0.0) ? (foreground / foregroundWeight)
                                          : back;
    // The foreground hides what is behind it as far as it covers the disk:
    // half at its own edge, falling to nothing a circle's radius out.
    float coverage = clamp(foregroundWeight / float(DOF_SAMPLES), 0.0, 1.0);
    gl_FragColor = vec4(mix(back, front, coverage), coverage);
}
