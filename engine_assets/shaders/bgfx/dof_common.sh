// What the depth-of-field stages share: the clip-depth and uv
// conventions (as deferred_lighting.fs.sc explains them) and the thin-lens
// circle of confusion of a depth-buffer texel.

#ifndef ENGINE_DOF_COMMON_SH
#define ENGINE_DOF_COMMON_SH

#if BGFX_SHADER_LANGUAGE_GLSL
#define ENGINE_DEPTH_TO_NDC(d) ((d) * 2.0 - 1.0)
#define ENGINE_UV_TO_NDC_XY(uv) ((uv) * 2.0 - 1.0)
#else
#define ENGINE_DEPTH_TO_NDC(d) (d)
#define ENGINE_UV_TO_NDC_XY(uv) (vec2(2.0, -2.0) * (uv) + vec2(-1.0, 1.0))
#endif

// .x the circle's scale and .y the focus distance (radius(D) = x * (1 - y
// / D) full-resolution pixels for a point D metres away), .z the largest
// radius drawn, in full-resolution pixels.
uniform vec4 u_dofLens;
uniform mat4 u_dofInvProjection;

// The signed circle-of-confusion radius, in full-resolution pixels, of
// the depth-buffer value `depth` at `uv`: positive behind the focus plane,
// negative in front of it.
float circle_of_confusion(vec2 uv, float depth) {
    vec4 view = mul(u_dofInvProjection,
                    vec4(ENGINE_UV_TO_NDC_XY(uv), ENGINE_DEPTH_TO_NDC(depth),
                         1.0));
    float dist = max(-view.z / view.w, 1.0e-4);
    float radius = u_dofLens.x * (1.0 - u_dofLens.y / dist);
    return clamp(radius, -u_dofLens.z, u_dofLens.z);
}

#endif // ENGINE_DOF_COMMON_SH
