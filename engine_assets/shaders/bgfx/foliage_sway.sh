// The wind sway a foliage instance's vertices take, the one copy every
// vertex stage that draws foliage applies: the scene passes' forward and
// G-buffer stages, rigid, instanced and skinned, the shadow stages, so that a
// plant's shadow sways with it, and the velocity stages, which sway the
// previous frame's position by the previous frame's time. The renderer's
// draw_world_bounds widens a swaying draw's bounds by its reach.

// `worldPos` swayed by wind of `strength` and spatial `frequency` at
// `time` (the instance's phase included), bending a vertex by the square
// of its object-space height `localY` (none at or below 0, all from 0.5
// up). A strength of zero or less leaves it where it is.
vec4 foliage_sway(vec4 worldPos, float localY, float strength,
                  float frequency, float time) {
    if (strength > 0.0) {
        float heightFactor = clamp(localY * 2.0, 0.0, 1.0);
        float bend = heightFactor * heightFactor;
        float waveArg = ((worldPos.x + worldPos.z) * frequency) + time;
        worldPos.x += sin(waveArg) * strength * bend;
        worldPos.z += cos(waveArg * 0.73) * strength * 0.35 * bend;
    }
    return worldPos;
}
