// The toon surface (surface.sh): two flat bands, a lit band above a flat
// shadow tone, rather than a falloff.

// The toon surface response: two bands rather than a falloff, which is
// what reads as drawn rather than lit. The terminator is soft by a fixed
// width instead of a screen-space derivative, so the edge is stable
// under camera motion and identical on every profile. A terminator
// sweeps slowly across a surface, so a fixed width in NdotL is a usable
// width in pixels wherever it lands.
//
// Diffuse only, deliberately. A ramp texture, rim light, authored shadow
// colour and specular shape are the Toon model's phase-two sub-paths,
// and none of their visual design is decided; this is the response a
// scene needs before any of them exists. A provisional specular band
// stood here and was removed: sized in NdotH rather than in pixels, it
// collapsed below a pixel on a curved surface and aliased into a dashed
// line along a barrel's rim. Whatever shape phase two gives a toon
// highlight may well need derivative-aware width to stay stable, which
// is a decision for that design and not something to approximate here.
#define ENGINE_TOON_TERMINATOR 0.25
#define ENGINE_TOON_SOFTNESS 0.05
#define ENGINE_TOON_SHADED_LEVEL 0.45

// The lit band's step above the shadow tone, for one light. The shadow
// tone itself is not here: see toon_shadow_tone below.
//
// Only the step is per-light, and that is what makes the model behave.
// The shadow tone is a property of the surface, so a scene's second and
// third light must not each add one — when they did, three lights behind
// a surface made its shadow side brighter than one light made its lit
// side. The directional shadow term multiplies whatever this returns, so
// keeping the tone out of it is also what stops the shadow map's own
// boundary drawing itself across the shadow side as a third band; what
// the shadow term does instead is drop a lit area back to the tone,
// which is what a cast shadow should do to a cel-shaded surface.
vec3 surface_light(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo,
                   float metallic, float roughness, vec3 F0) {
    float NdotL = dot(N, L);
    float band = smoothstep(ENGINE_TOON_TERMINATOR - ENGINE_TOON_SOFTNESS,
                            ENGINE_TOON_TERMINATOR + ENGINE_TOON_SOFTNESS,
                            NdotL);
    // The Lambertian 1/pi normalisation belongs to a diffuse response
    // whatever shapes it. The band replaces the NdotL falloff, not the
    // normalisation, so leaving it out makes a toon surface pi times
    // brighter than the same albedo under the same light shaded as
    // physically based. That is not a stylistic choice: at that
    // brightness the tonemap's shoulder compresses the channel ratios,
    // and an authored colour reads back as near-white whatever it was.
    float lift = (1.0 - ENGINE_TOON_SHADED_LEVEL) * band;
    return radiance * albedo * lift / 3.14159265359;
}

// The flat tone the whole shadow side carries: the material's own colour
// at the shaded level, added once for the surface rather than once per
// light, and never multiplied by a shadow map.
//
// This is what makes the model read as drawn. A shadow side that falls
// to ambient is a lit sphere with a dark half; a shadow side that is one
// flat darker version of the base colour is cel shading. It is scaled by
// the primary directional light's radiance rather than authored, so it
// tracks the scene's exposure and stays inside phase one — an authored
// shadow colour is the phase-two field that replaces this.
vec3 toon_shadow_tone(vec3 albedo) {
    if (int(u_dirLightCount.x) <= 0) {
        return vec3_splat(0.0);
    }
    vec3 radiance =
        u_dirLightColorIntensity[0].rgb * u_dirLightColorIntensity[0].w;
    return radiance * albedo * ENGINE_TOON_SHADED_LEVEL / 3.14159265359;
}

// The ambient a toon surface shows: the pass's small constant ambient and
// the flat shadow tone above. Added outside the light loops, so the tone
// is the surface's one shadow tone and not a per-light floor, and outside
// the shadow multiply, so the shadow map cannot draw its boundary across
// it. A fully lit fragment reaches the tone plus every light's lift,
// which for the primary light alone is the shaded level plus its
// complement: exactly the lit band.
vec3 surface_ambient(vec3 N, vec3 V, vec3 albedo, float metallic,
                     float roughness, float ao) {
    vec3 ambient = vec3_splat(0.03) * albedo * ao;
    ambient += toon_shadow_tone(albedo) * ao;
    return ambient;
}
