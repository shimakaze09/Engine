// The surface fragment contract: what a shading program supplies to the
// forward pass that wraps it (pbr.fs.sc), and what it may rely on.
//
// A surface either answers light or shows its colour as it is:
//
// - An unlit surface defines SURFACE_UNLIT to 1 and nothing else. The pass
//   writes albedo + emissive as scene radiance, with the alpha modes and
//   no light, ambient or fog.
//
// - A lit surface defines two functions:
//
//     vec3 surface_light(vec3 N, vec3 V, vec3 L, vec3 radiance,
//                        vec3 albedo, float metallic, float roughness,
//                        vec3 F0);
//       One light's contribution, before that light's shadow term
//       multiplies it. N, V and L are unit world vectors (V toward the
//       eye, L toward the light), radiance is the light's colour times
//       intensity times its falloff, and F0 is mix(0.04, albedo,
//       metallic). It is called once per light, so what belongs to the
//       surface and not to each light must not be here.
//
//     vec3 surface_ambient(vec3 N, vec3 V, vec3 albedo, float metallic,
//                          float roughness, float ao);
//       What the surface shows where no light reaches it: added once,
//       outside every light's shadow term.
//
//   and may define SURFACE_IMAGE_BASED_AMBIENT to 1 to have the pass's
//   image-based ambient replace surface_ambient wherever an environment
//   is bound: a physically based term, which a banded response would not
//   want.
//
// The pass declares the light uniforms (u_dirLightCount,
// u_dirLightColorIntensity, ...) and the physically based helpers
// (cook_torrance, fresnel_schlick, distribution_ggx, geometry_smith)
// before including the surface, so a surface may build on either.
