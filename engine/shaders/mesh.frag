#version 450

layout(location = 0) in vec3 frag_color;
layout(location = 1) in vec3 frag_normal;
layout(location = 2) in vec2 frag_uv;
layout(location = 3) flat in float frag_material;
layout(location = 4) in vec3 frag_world;

layout(set = 0, binding = 0) uniform sampler2DArray material_textures;
layout(set = 0, binding = 1) uniform LightData {
    mat4 light_view_proj;
    vec4 sun_direction;
    vec4 sun_color;
    vec4 ambient;
    vec4 shadow_params;
    vec4 camera_position;
} light;
layout(set = 0, binding = 2) uniform sampler2D shadow_map;

layout(location = 0) out vec4 out_color;

vec3 sun_direction_normalized() {
    vec3 value = light.sun_direction.xyz;
    return length(value) > 0.00001 ? normalize(value) : vec3(0.0, 0.0, 1.0);
}

float shadow_factor(vec3 normal) {
    if (light.shadow_params.z < 0.5) {
        return 1.0;
    }
    vec3 sun = sun_direction_normalized();
    float ndotl = max(dot(normal, sun), 0.0);
    float bias = max(0.0025 * (1.0 - ndotl), 0.0005);
    vec3 sample_world = frag_world + normal * bias * 1.5;
    vec4 clip = light.light_view_proj * vec4(sample_world, 1.0);
    if (abs(clip.w) < 0.00001) {
        return 1.0;
    }
    vec3 projected = clip.xyz / clip.w;
    projected.xy = projected.xy * 0.5 + 0.5;
    if (projected.x < 0.0 || projected.x > 1.0 ||
        projected.y < 0.0 || projected.y > 1.0 ||
        projected.z < 0.0 || projected.z > 1.0) {
        return 1.0;
    }

    float quality = light.shadow_params.w;
    if (quality < 0.5) {
        return projected.z - bias <= texture(shadow_map, projected.xy).r ? 1.0 : 0.0;
    }

    float softness = max(light.shadow_params.y, 0.25);
    if (quality < 1.5) {
        softness *= 0.65;
    } else if (quality > 2.5) {
        softness *= 1.5;
    }
    vec2 texel = vec2(max(light.shadow_params.x, 0.000001)) * softness;
    float lit = 0.0;
    float weight = 0.0;
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            float sample_weight = 1.0 / (1.0 + 0.35 * float(x * x + y * y));
            float depth = texture(shadow_map, projected.xy + vec2(x, y) * texel).r;
            lit += (projected.z - bias <= depth ? 1.0 : 0.0) * sample_weight;
            weight += sample_weight;
        }
    }
    return weight > 0.0 ? lit / weight : 1.0;
}

vec3 sky_irradiance(vec3 normal) {
    float up = clamp(normal.z * 0.5 + 0.5, 0.0, 1.0);
    vec3 sky = light.ambient.rgb * (0.62 + 0.58 * up);
    vec3 ground = light.ambient.rgb * vec3(0.72, 0.58, 0.44) * (0.55 + 0.45 * (1.0 - up));
    return sky + ground;
}

void main() {
    vec3 normal = normalize(frag_normal);
    vec3 sun = sun_direction_normalized();
    float ndotl = max(dot(normal, sun), 0.0);
    float shadow = mix(1.0, shadow_factor(normal), light.ambient.w);
    float direct = ndotl * light.sun_color.w * shadow;

    vec3 texel = texture(material_textures, vec3(frag_uv, frag_material)).rgb;
    float grain = dot(texel, vec3(0.299, 0.587, 0.114));
    float detail = 0.38 + 0.86 * grain;
    vec3 base = frag_color * detail;

    // Diffuse sky irradiance plus a warm ground-bounce term. This is a compact
    // two-bounce approximation, not a full ray-traced GI pass.
    vec3 indirect = base * sky_irradiance(normal);
    float floor_bounce = max(-normal.z, 0.0) * max(sun.z, 0.0);
    indirect += base * light.sun_color.rgb * light.sun_color.w * floor_bounce * 0.18 * shadow;
    vec3 direct_light = base * light.sun_color.rgb * direct;

    // Sun specular keeps highlights readable without a full HDR pipeline.
    vec3 view_dir = normalize(light.camera_position.xyz - frag_world);
    vec3 half_dir = normalize(sun + view_dir);
    float specular = pow(max(dot(normal, half_dir), 0.0), 36.0) * 0.18 * direct;
    vec3 lit = indirect + direct_light + light.sun_color.rgb * specular;

    lit = lit / (lit + vec3(0.18));
    out_color = vec4(clamp(lit * 1.12, 0.0, 1.0), 1.0);
}
