$input v_color0, v_texcoord0, v_particle

// Particle billboard fragment stage: the instance colour times its sheet
// cell of the batch texture, or a soft round dot without one, faded where
// it nears opaque geometry by the scene depth over uParticleBatch.x
// metres (soft particles; off while uParticleBatch.y is 0). The scene
// depth is linearised from uParticleDepth: near, far, 1 when clip depth
// runs [0, 1] (else [-1, 1]), and 1 for an orthographic camera.

#include <bgfx_shader.sh>

SAMPLER2D(sParticleTexture, 0);
SAMPLER2D(sParticleSceneDepth, 1);

uniform vec4 uParticleBatch;   // .x softness, .y depth bound, .zw sheet
uniform vec4 uParticleDepth;   // near, far, zero-to-one, orthographic
uniform vec4 uParticleTexture; // .x 1 when a texture is bound

float scene_eye_depth(float stored) {
    float nearPlane = uParticleDepth.x;
    float farPlane = uParticleDepth.y;
    float ndc = (uParticleDepth.z > 0.5) ? stored : (stored * 2.0 - 1.0);
    if (uParticleDepth.w > 0.5) {
        float unit = (uParticleDepth.z > 0.5) ? ndc : (ndc * 0.5 + 0.5);
        return nearPlane + unit * (farPlane - nearPlane);
    }
    if (uParticleDepth.z > 0.5) {
        return (nearPlane * farPlane) /
               (farPlane - ndc * (farPlane - nearPlane));
    }
    return (2.0 * nearPlane * farPlane) /
           (farPlane + nearPlane - ndc * (farPlane - nearPlane));
}

void main() {
    vec4 color = v_color0;
    if (uParticleTexture.x > 0.5) {
        color *= texture2D(sParticleTexture, v_texcoord0);
    } else {
        float radius = length(v_particle.xy);
        color.a *= 1.0 - smoothstep(0.0, 1.0, radius);
    }
    if ((uParticleBatch.y > 0.5) && (uParticleBatch.x > 0.0)) {
        vec2 uv = gl_FragCoord.xy * u_viewTexel.xy;
        float scene = scene_eye_depth(texture2D(sParticleSceneDepth, uv).x);
        color.a *= clamp((scene - v_particle.z) / uParticleBatch.x, 0.0, 1.0);
    }
    gl_FragColor = color;
}
