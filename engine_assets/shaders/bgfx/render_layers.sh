// Render layer masks in the deferred stages (gbuffer.fs.sc,
// deferred_lighting.fs.sc): a mesh's 32-bit layers and a light's culling
// mask cross into a shader as two floats of 16 bits each, which a float
// holds exactly, and the G-buffer keeps a surface's layers a byte per
// UNORM8 channel, which stores each byte exactly.

// The mask whose low and high 16 bits are `halves`.
uint render_layers_from_halves(vec2 halves) {
    return uint(halves.x) | (uint(halves.y) << 16u);
}

// The mask's four bytes, low first, as UNORM8 values.
vec4 render_layers_to_unorm8(uint layers) {
    uvec4 bytes = uvec4(layers, layers >> 8u, layers >> 16u, layers >> 24u);
    return vec4(bytes & uvec4(255u, 255u, 255u, 255u)) / 255.0;
}

// The mask stored as render_layers_to_unorm8 stores it.
uint render_layers_from_unorm8(vec4 stored) {
    uvec4 bytes = uvec4(stored * 255.0 + 0.5);
    return bytes.x | (bytes.y << 8u) | (bytes.z << 16u) | (bytes.w << 24u);
}

// Whether a light whose culling mask is `mask` reaches a surface on
// `layers`: they share a bit.
bool render_layers_share(uint layers, uint mask) {
    return (layers & mask) != 0u;
}
