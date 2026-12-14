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
//
// An authored surface (a .surface asset) may declare parameters, which a
// material carries values for under "parameters" by name, as a preset's
// would be: one per line, at file scope, before its functions read them.
//
//     ENGINE_PARAM_FLOAT(u_name, x);
//     ENGINE_PARAM_VEC2(u_name, x, y);
//     ENGINE_PARAM_VEC3(u_name, x, y, z);
//     ENGINE_PARAM_VEC4(u_name, x, y, z, w);
//     ENGINE_PARAM_TEXTURE(s_name);
//
// Each number declares a vec4 uniform the surface reads (.x, .xy, .xyz or
// all of it), and its numbers are what a material with no value for it
// draws with. A texture declares a 2-D sampler the surface reads with
// texture2D; a material names a texture asset for it, and one that names
// none samples white. A surface has no texture coordinates, so it samples
// by what it is given, e.g. a ramp by N.L or a matcap by the view-space
// normal. The cook records the declarations beside the binaries, for the
// renderer to register when a material first names the surface: at most
// sixteen, at most two of them textures, each name an identifier of at
// most 31 characters that no other uniform of the pass uses. This file
// defines the five for the pass to include ahead of an authored surface.

#define ENGINE_PARAM_FLOAT(name, x) uniform vec4 name
#define ENGINE_PARAM_VEC2(name, x, y) uniform vec4 name
#define ENGINE_PARAM_VEC3(name, x, y, z) uniform vec4 name
#define ENGINE_PARAM_VEC4(name, x, y, z, w) uniform vec4 name
// The sampler's unit is the one the cook gave the texture, defined as
// ENGINE_TEXTURE_UNIT_<name> in authored_surface_units.sh.
#define ENGINE_PARAM_TEXTURE(name) SAMPLER2D(name, ENGINE_TEXTURE_UNIT_##name)
