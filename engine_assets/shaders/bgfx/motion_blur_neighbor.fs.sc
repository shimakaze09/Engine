$input v_texcoord0

// Motion blur, second stage: each tile takes the longest smear of the
// tiles whose smear can reach into it. A smear reaches half its length
// either way, so a tile r tiles away reaches in when half its length is
// at least r - 1 tiles; the smear is at most eight tiles long, so four
// rings cover every tile that can.
//
// Sampler: the tiles 0.

#include <bgfx_shader.sh>

SAMPLER2D(u_mbTiles, 0);

// .xy one tile texel in uv, .z the tile size in pixels.
uniform vec4 u_mbTileTexel;

void main() {
    vec3 longest = vec3_splat(0.0);
    for (int y = -4; y <= 4; ++y) {
        for (int x = -4; x <= 4; ++x) {
            vec3 tile = texture2DLod(u_mbTiles, v_texcoord0 +
                                     vec2(float(x), float(y)) *
                                         u_mbTileTexel.xy, 0.0).xyz;
            float ring = float(max(abs(x), abs(y)));
            bool reaches = 0.5 * tile.z >= (ring - 1.0) * u_mbTileTexel.z;
            if (reaches && (tile.z > longest.z)) {
                longest = tile;
            }
        }
    }
    gl_FragColor = vec4(longest, 1.0);
}
