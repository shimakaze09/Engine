// The G-buffer's normal target (gbuffer.fs.sc writes it; the deferred
// lighting, SSAO and the G-buffer view read it): the world normal
// octahedron-encoded into rg, so b is free for the surface's flags, and
// roughness in a. The target is RGBA16F, which keeps the encoding's signs
// and the flags, a whole number below 2048, exactly.

// Surface flag: shadow maps darken the surface.
#define GBUFFER_FLAG_RECEIVES_SHADOWS 1.0

// `v` folded onto the octahedron's lower half.
vec2 gbuffer_octahedron_wrap(vec2 v) {
    vec2 signs = vec2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
    return (vec2_splat(1.0) - abs(v.yx)) * signs;
}

// The unit normal `n` as two numbers in [-1, 1].
vec2 gbuffer_encode_normal(vec3 n) {
    n /= abs(n.x) + abs(n.y) + abs(n.z);
    return (n.z >= 0.0) ? n.xy : gbuffer_octahedron_wrap(n.xy);
}

// The unit normal gbuffer_encode_normal encoded as `e`.
vec3 gbuffer_decode_normal(vec2 e) {
    vec3 n = vec3(e.x, e.y, 1.0 - abs(e.x) - abs(e.y));
    float t = clamp(-n.z, 0.0, 1.0);
    n.x += (n.x >= 0.0) ? -t : t;
    n.y += (n.y >= 0.0) ? -t : t;
    return normalize(n);
}

// Whether the flags `flags` hold `flag`, a power of two.
bool gbuffer_has_flag(float flags, float flag) {
    return mod(floor((flags + 0.5) / flag), 2.0) >= 1.0;
}
