#version 450

layout(location = 0) out vec3 frag_color;

const vec3 kPositions[3] = vec3[](
    vec3( 0.0, -0.55, 0.0),
    vec3( 0.55,  0.45, 0.0),
    vec3(-0.55,  0.45, 0.0)
);

const vec3 kColors[3] = vec3[](
    vec3(0.95, 0.35, 0.25),
    vec3(0.30, 0.90, 0.45),
    vec3(0.30, 0.55, 0.95)
);

void main() {
    gl_Position = vec4(kPositions[gl_VertexIndex], 1.0);
    frag_color = kColors[gl_VertexIndex];
}
