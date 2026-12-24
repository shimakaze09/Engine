// An environment's strips: the environment made small enough for a bake to
// sum all of it. A strip holds the cube map's six faces side by side, in the
// cube map's order. One image holds two of them, a fine strip in its first
// rows and a coarse one in the rows after it, so that one pass draws both
// (environment_strips.fs.sc) and a bake can fetch any texel of either
// (prefilter_environment.fs.sc). This is the one place that says where their
// texels lie.

// .x: texels along a side of the environment's largest level.
// .y: texels along a side of a face in the fine strip.
// .z: the same in the coarse strip; .y is a multiple of it.
// .w: texels along a side of the cube map's face a bake is drawing; zero
// for the strips' own pass, which draws none.
uniform vec4 u_environmentSize;

// The direction in which a lookup meets `position` on `face`, counted from
// the face's first corner in texels of a strip whose faces are `side` texels
// wide. A position past the face's edge gives a direction that meets the
// neighbouring face. The direction has the length it takes to reach a cube
// two units wide.
vec3 strip_direction(int face, vec2 position, float side) {
    vec2 p = position * (2.0 / side) - 1.0;
    if (face == 0) { return vec3(1.0, -p.y, -p.x); }
    if (face == 1) { return vec3(-1.0, -p.y, p.x); }
    if (face == 2) { return vec3(p.x, 1.0, p.y); }
    if (face == 3) { return vec3(p.x, -1.0, -p.y); }
    if (face == 4) { return vec3(p.x, -p.y, 1.0); }
    return vec3(-p.x, -p.y, -1.0);
}

// How much of the sphere a texel in `direction`, as strip_direction gives
// it, covers next to one in the middle of a face: farther texels look
// smaller, and are seen at a slant.
float texel_share(vec3 direction) {
    float distance2 = dot(direction, direction);
    return 1.0 / (distance2 * sqrt(distance2));
}
