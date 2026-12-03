#version 450

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_color;
layout(location = 2) in vec3 in_normal;
layout(location = 3) in vec2 in_uv;
layout(location = 4) in float in_material;

layout(push_constant) uniform PushConstants {
    mat4 model;
    mat4 view_proj;
} pc;

layout(location = 0) out vec3 frag_color;
layout(location = 1) out vec3 frag_normal;
layout(location = 2) out vec2 frag_uv;
layout(location = 3) flat out float frag_material;
layout(location = 4) out vec3 frag_world;

void main() {
    vec4 world = pc.model * vec4(in_position, 1.0);
    gl_Position = pc.view_proj * world;
    frag_color = in_color;
    frag_normal = mat3(pc.model) * in_normal;
    frag_uv = in_uv;
    frag_material = in_material;
    frag_world = world.xyz;
}
