#version 450

layout(location = 0) in vec3 frag_ray;
layout(location = 1) in vec3 frag_sun_direction;
layout(location = 2) in vec3 frag_sun_color;
layout(location = 3) in vec3 frag_sky_ambient;

layout(location = 0) out vec4 out_color;

void main() {
    vec3 direction = normalize(frag_ray);
    vec3 sun = normalize(frag_sun_direction);
    float up = clamp(direction.z, -1.0, 1.0);

    vec3 horizon = vec3(0.68, 0.84, 1.0);
    vec3 zenith = vec3(0.16, 0.42, 0.92);
    vec3 sky = mix(horizon, zenith, pow(clamp(up, 0.0, 1.0), 0.50));
    sky = mix(sky, vec3(0.40, 0.52, 0.70), smoothstep(0.02, -0.22, up));

    float sun_dot = max(dot(direction, sun), 0.0);
    float disk = smoothstep(0.9990, 0.9998, sun_dot);
    float glow = pow(sun_dot, 14.0);
    sky += frag_sun_color * (disk * 4.0 + glow * 0.22);

    // Horizon haze and a warm ground tone below the horizon.
    sky += horizon * (1.0 - smoothstep(0.0, 0.20, abs(up))) * 0.06;
    sky = mix(sky, vec3(0.22, 0.18, 0.14), smoothstep(0.0, -0.18, up));

    sky = sky / (sky + vec3(0.35));
    out_color = vec4(clamp(sky * 1.12, 0.0, 1.0), 1.0);
}
