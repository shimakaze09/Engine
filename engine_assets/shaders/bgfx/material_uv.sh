// The UV set a material texture slot samples: a material may sample any
// slot with the mesh's second set, as glTF's texCoord 1 asks (a baked
// occlusion or light map). The surface fragment stages (pbr.fs.sc,
// gbuffer.fs.sc) read the material's slots from one mask, a bit per slot
// in the material's texture order: albedo 1, metallic-roughness 2,
// emissive 4, occlusion 8, opacity 16 (asset_database.h's texture table).

// `uv0` or `uv1`, as bit `weight` of `mask` says. The mask is a small
// integer carried in a float, so floor and mod read its bits exactly.
vec2 material_slot_uv(float mask, float weight, vec2 uv0, vec2 uv1) {
    return (mod(floor(mask / weight), 2.0) >= 1.0) ? uv1 : uv0;
}
