$input a_position

// Listed world-space probe vertex stage: each draw instance is the set
// instance a view's list names, read the way the engine's
// instance_list_fetch.sh reads it (the lists after the counter words, a
// view's at u_instanceList.z + view * capacity, each instance's model
// columns first among its five vec4s), placed by its model and projected
// through u_viewProjection, so instances culled on the GPU can be drawn
// into a view and compared pixel for pixel with the same instances chosen
// on the CPU.

// bgfx_compute.sh, which includes bgfx_shader.sh, declares the buffer
// macros the list is read with.
#include <bgfx_compute.sh>

BUFFER_RO(u_listedInstances, vec4, 14);
BUFFER_RO(u_listedWords, uint, 15);

uniform mat4 u_viewProjection;
uniform vec4 u_instanceList;

void main() {
    uint base = uint(u_instanceList.z) +
                uint(u_instanceList.x) * uint(u_instanceList.y);
    uint at = u_listedWords[base + uint(gl_InstanceID)] * 5u;
    mat4 model = mtxFromCols(u_listedInstances[at], u_listedInstances[at + 1u],
                             u_listedInstances[at + 2u],
                             u_listedInstances[at + 3u]);
    gl_Position = mul(u_viewProjection, mul(model, vec4(a_position, 1.0)));
}
