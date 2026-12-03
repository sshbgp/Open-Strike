#version 450

layout(location = 0) in vec3 in_position;

layout(push_constant) uniform PushConstants {
    mat4 model;
    mat4 view_proj;
} pc;

void main() {
    gl_Position = pc.view_proj * pc.model * vec4(in_position, 1.0);
}
