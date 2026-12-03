#version 450

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_color;
layout(location = 2) in vec3 in_normal;
layout(location = 3) in vec2 in_uv;
layout(location = 4) in float in_material;
layout(location = 5) in vec4 in_bone_weights;
layout(location = 6) in vec4 in_bone_indices;

layout(push_constant) uniform PushConstants {
    mat4 model;
    mat4 view_proj;
} pc;

struct SkinData {
    mat4 joints[64];
    vec4 tint;
};

layout(std430, set = 0, binding = 3) readonly buffer SkinBuffer {
    SkinData skin;
};

layout(location = 0) out vec3 frag_color;
layout(location = 1) out vec3 frag_normal;
layout(location = 2) out vec2 frag_uv;
layout(location = 3) flat out float frag_material;
layout(location = 4) out vec3 frag_world;

void main() {
    mat4 skin_matrix = mat4(0.0);
    float total_weight = 0.0;
    for (int i = 0; i < 4; ++i) {
        float weight = in_bone_weights[i];
        if (weight > 0.0) {
            int bone = clamp(int(in_bone_indices[i] + 0.5), 0, 63);
            skin_matrix += skin.joints[bone] * weight;
            total_weight += weight;
        }
    }
    if (total_weight < 0.0001) {
        skin_matrix = mat4(1.0);
    }

    vec4 skinned = skin_matrix * vec4(in_position, 1.0);
    vec4 world = pc.model * skinned;
    gl_Position = pc.view_proj * world;
    frag_color = in_color * skin.tint.rgb;
    frag_normal = mat3(pc.model) * mat3(skin_matrix) * in_normal;
    frag_uv = in_uv;
    frag_material = in_material;
    frag_world = world.xyz;
}
