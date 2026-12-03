#version 450

layout(push_constant) uniform SkyPush {
    vec4 forward_tan;   // xyz forward, w tan(fov/2)
    vec4 right_aspect;  // xyz right, w aspect
    vec4 up;            // xyz up
    vec4 sun_direction; // xyz toward sun, w intensity
    vec4 sun_color;     // rgb sun color
    vec4 sky_ambient;   // rgb sky tint
} sky;

layout(location = 0) out vec3 frag_ray;
layout(location = 1) out vec3 frag_sun_direction;
layout(location = 2) out vec3 frag_sun_color;
layout(location = 3) out vec3 frag_sky_ambient;

void main() {
    const vec2 positions[3] = vec2[](
        vec2(-1.0, -1.0),
        vec2( 3.0, -1.0),
        vec2(-1.0,  3.0)
    );
    const vec2 p = positions[gl_VertexIndex];
    gl_Position = vec4(p, 1.0, 1.0);
    const float tan_half = sky.forward_tan.w;
    const float aspect = sky.right_aspect.w;
    // Vulkan's NDC Y points down, so negate Y to keep the sky upright.
    frag_ray = sky.forward_tan.xyz +
               sky.right_aspect.xyz * (p.x * tan_half * aspect) -
               sky.up.xyz * (p.y * tan_half);
    frag_sun_direction = sky.sun_direction.xyz;
    frag_sun_color = sky.sun_color.rgb * sky.sun_direction.w;
    frag_sky_ambient = sky.sky_ambient.rgb;
}
