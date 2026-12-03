cbuffer FrameConstants : register(b0) {
    float4x4 view_proj;
    float4x4 light_view_proj;
    float4 sun_direction;
    float4 sun_color;
    float4 ambient;
    float4 shadow_params;
    float4 camera_position;
    float4 camera_forward_tan;
    float4 camera_right_aspect;
    float4 camera_up;
};

cbuffer ObjectConstants : register(b1) {
    float4x4 model;
    float4 tint;
    int4 joint_base;
};

Texture2DArray MaterialTexture : register(t0);
Texture2D ShadowMap : register(t1);
StructuredBuffer<float4x4> BoneMatrices : register(t2);
SamplerState MaterialSampler : register(s0);
SamplerComparisonState ShadowSampler : register(s1);

struct VSIn {
    float3 position : POSITION;
    float3 normal : NORMAL;
    float3 color : COLOR;
    float2 uv : TEXCOORD0;
    float material : TEXCOORD1;
    float4 bone_weights : BLENDWEIGHT;
    float4 bone_indices : BLENDINDICES;
};

struct VSOut {
    float4 position : SV_POSITION;
    float3 color : COLOR;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD0;
    float material : TEXCOORD1;
    float3 world : TEXCOORD2;
};

float4x4 skin_matrix(float4 weights, float4 indices) {
    float4x4 skinned = (float4x4)0;
    float total = 0.0;
    [unroll] for (int i = 0; i < 4; ++i) {
        float weight = weights[i];
        if (weight > 0.0) {
            int bone = clamp((int)indices[i], 0, 63);
            skinned += BoneMatrices[joint_base.x + bone] * weight;
            total += weight;
        }
    }
    return total > 0.0001 ? skinned : (float4x4)1;
}

VSOut MeshVS(VSIn input) {
    VSOut output;
    float4 world = mul(model, float4(input.position, 1.0));
    output.position = mul(view_proj, world);
    output.color = input.color;
    output.normal = mul((float3x3)model, input.normal);
    output.uv = input.uv;
    output.material = input.material;
    output.world = world.xyz;
    return output;
}

VSOut SkinnedVS(VSIn input) {
    VSOut output;
    float4x4 skin = skin_matrix(input.bone_weights, input.bone_indices);
    float4 skinned = mul(skin, float4(input.position, 1.0));
    float4 world = mul(model, skinned);
    output.position = mul(view_proj, world);
    output.color = input.color * tint.rgb;
    output.normal = mul((float3x3)model, mul((float3x3)skin, input.normal));
    output.uv = input.uv;
    output.material = input.material;
    output.world = world.xyz;
    return output;
}

float4 ShadowVS(VSIn input) : SV_POSITION {
    return mul(light_view_proj, mul(model, float4(input.position, 1.0)));
}

float3 sun_direction_normalized() {
    float3 value = sun_direction.xyz;
    return length(value) > 0.00001 ? normalize(value) : float3(0.0, 0.0, 1.0);
}

float shadow_factor(float3 normal, float3 world) {
    if (shadow_params.z < 0.5) {
        return 1.0;
    }
    float3 sun = sun_direction_normalized();
    float ndotl = max(dot(normal, sun), 0.0);
    float bias = max(0.0025 * (1.0 - ndotl), 0.0005);
    float4 clip = mul(light_view_proj, float4(world + normal * bias * 1.5, 1.0));
    if (abs(clip.w) < 0.00001) {
        return 1.0;
    }
    float3 projected = clip.xyz / clip.w;
    projected.xy = projected.xy * 0.5 + 0.5;
    if (projected.x < 0.0 || projected.x > 1.0 ||
        projected.y < 0.0 || projected.y > 1.0 ||
        projected.z < 0.0 || projected.z > 1.0) {
        return 1.0;
    }
    float quality = shadow_params.w;
    if (quality < 0.5) {
        return projected.z - bias <= ShadowMap.SampleLevel(MaterialSampler, projected.xy, 0).r ? 1.0 : 0.0;
    }
    float softness = max(shadow_params.y, 0.25);
    if (quality < 1.5) softness *= 0.65;
    else if (quality > 2.5) softness *= 1.5;
    float2 texel = float2(max(shadow_params.x, 0.000001), max(shadow_params.x, 0.000001)) * softness;
    float lit = 0.0;
    float weight = 0.0;
    [unroll] for (int y = -2; y <= 2; ++y) {
        [unroll] for (int x = -2; x <= 2; ++x) {
            float sample_weight = 1.0 / (1.0 + 0.35 * float(x * x + y * y));
            float depth = ShadowMap.SampleLevel(MaterialSampler, projected.xy + float2(x, y) * texel, 0).r;
            lit += (projected.z - bias <= depth ? 1.0 : 0.0) * sample_weight;
            weight += sample_weight;
        }
    }
    return weight > 0.0 ? lit / weight : 1.0;
}

float3 sky_irradiance(float3 normal) {
    float up = clamp(normal.z * 0.5 + 0.5, 0.0, 1.0);
    float3 sky = ambient.rgb * (0.62 + 0.58 * up);
    float3 ground = ambient.rgb * float3(0.72, 0.58, 0.44) * (0.55 + 0.45 * (1.0 - up));
    return sky + ground;
}

float4 MeshPS(VSOut input) : SV_TARGET {
    float3 normal = normalize(input.normal);
    float3 sun = sun_direction_normalized();
    float ndotl = max(dot(normal, sun), 0.0);
    float shadow = lerp(1.0, shadow_factor(input.normal, input.world), ambient.w);
    float direct = ndotl * sun_color.w * shadow;

    float3 texel = MaterialTexture.Sample(MaterialSampler, float3(input.uv, input.material)).rgb;
    float grain = dot(texel, float3(0.299, 0.587, 0.114));
    float detail = 0.38 + 0.86 * grain;
    float3 base = input.color * detail;

    float3 indirect = base * sky_irradiance(normal);
    float floor_bounce = max(-normal.z, 0.0) * max(sun.z, 0.0);
    indirect += base * sun_color.rgb * sun_color.w * floor_bounce * 0.18 * shadow;
    float3 direct_light = base * sun_color.rgb * direct;

    float3 view_dir = normalize(camera_position.xyz - input.world);
    float3 half_dir = normalize(sun + view_dir);
    float specular = pow(max(dot(normal, half_dir), 0.0), 36.0) * 0.18 * direct;
    float3 lit = indirect + direct_light + sun_color.rgb * specular;
    lit = lit / (lit + float3(0.18, 0.18, 0.18));
    return float4(clamp(lit * 1.12, 0.0, 1.0), 1.0);
}

struct SkyOut {
    float4 position : SV_POSITION;
    float3 ray : TEXCOORD0;
};

SkyOut SkyVS(uint id : SV_VertexID) {
    float2 positions[3] = { float2(-1.0, -1.0), float2(3.0, -1.0), float2(-1.0, 3.0) };
    float2 p = positions[id];
    SkyOut output;
    output.position = float4(p, 1.0, 1.0);
    float tan_half = camera_forward_tan.w;
    float aspect = camera_right_aspect.w;
    output.ray = camera_forward_tan.xyz +
                 camera_right_aspect.xyz * (p.x * tan_half * aspect) -
                 camera_up.xyz * (p.y * tan_half);
    return output;
}

float4 SkyPS(SkyOut input) : SV_TARGET {
    float3 direction = normalize(input.ray);
    float3 sun = sun_direction_normalized();
    float up = clamp(direction.z, -1.0, 1.0);
    float3 horizon = float3(0.68, 0.84, 1.0);
    float3 zenith = float3(0.16, 0.42, 0.92);
    float3 sky = lerp(horizon, zenith, pow(clamp(up, 0.0, 1.0), 0.50));
    sky = lerp(sky, float3(0.40, 0.52, 0.70), smoothstep(0.02, -0.22, up));
    float sun_dot = max(dot(direction, sun), 0.0);
    float disk = smoothstep(0.9990, 0.9998, sun_dot);
    float glow = pow(sun_dot, 14.0);
    sky += sun_color.rgb * sun_color.w * (disk * 4.0 + glow * 0.22);
    sky += horizon * (1.0 - smoothstep(0.0, 0.20, abs(up))) * 0.06;
    sky = lerp(sky, float3(0.22, 0.18, 0.14), smoothstep(0.0, -0.18, up));
    sky = sky / (sky + float3(0.35, 0.35, 0.35));
    return float4(clamp(sky * 1.12, 0.0, 1.0), 1.0);
}
