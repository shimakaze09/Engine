// How a linear colour is written to the display-encoded final image, the
// one copy the passes that write that image share: the tonemap, and the
// overlay pass drawing over its result.

/// The sRGB transfer function (IEC 61966-2-1) displays expect: linear
/// below 0.0031308, a 1/2.4 power above. A bare 1/2.2 power darkens the
/// shadows it should lift.
vec3 linear_to_srgb(vec3 c) {
    c = clamp(c, vec3_splat(0.0), vec3_splat(1.0));
    vec3 low = c * 12.92;
    vec3 high = 1.055 * pow(c, vec3_splat(1.0 / 2.4)) - 0.055;
    return mix(low, high, step(vec3_splat(0.0031308), c));
}
