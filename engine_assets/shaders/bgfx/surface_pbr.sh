// The physically based surface: Cook-Torrance with a GGX distribution
// for each light, a small constant ambient, and the image-based ambient
// in its place wherever an environment is bound (surface.sh).

#define SURFACE_IMAGE_BASED_AMBIENT 1

vec3 surface_light(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo,
                   float metallic, float roughness, vec3 F0) {
    return cook_torrance(N, V, L, radiance, albedo, metallic, roughness, F0);
}

vec3 surface_ambient(vec3 N, vec3 V, vec3 albedo, float metallic,
                     float roughness, float ao) {
    return vec3_splat(0.03) * albedo * ao;
}
