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
    float4 quality_params; // x AO, y shader detail, z parallax, w HDR (0 Reinhard, 1 ACES)
    float4 present_params; // xy scene size, zw 1 / backbuffer size
    float4 hero_params;    // x hero arrays active, y colour slices, z normal slices
    float4 light_params;   // x world light count, y lightmap bound
    float4 post_params;    // x ACES exposure, yzw reserved
};

cbuffer ObjectConstants : register(b1) {
    float4x4 model;
    float4 tint;
    int4 joint_base;
};

Texture2DArray MaterialTexture : register(t0);
Texture2D<float> ShadowMap : register(t1);
StructuredBuffer<float4x4> BoneMatrices : register(t2);
Texture2DArray NormalTexture : register(t3);
// glTF packing: R = ambient occlusion, G = roughness, B = metallic ("<name>_orm" maps).
Texture2DArray OrmTexture : register(t4);
SamplerState MaterialSampler : register(s0);
SamplerComparisonState ShadowSampler : register(s1);
Texture2D SceneColor : register(t5);
SamplerState LinearClamp : register(s2);
// 1024 px hero arrays. HeroColourSlice/HeroNormalSlice map a material layer to a slice + 1;
// 0 means "the 512 px base array". Hero arrays are only sampled when hero_params.x >= 0.5.
Texture2DArray HeroMaterialTexture : register(t6);
Texture2DArray HeroNormalTexture : register(t7);
StructuredBuffer<uint> HeroColourSlice : register(t8);
StructuredBuffer<uint> HeroNormalSlice : register(t9);
// Local lights (point and spot). flags: x dynamic, y spot, z cos(inner cone).
struct WorldLight {
    float4 position_radius;
    float4 color_intensity;
    float4 direction_cone; // xyz aim, w cos(outer cone)
    float4 flags;
};
StructuredBuffer<WorldLight> WorldLights : register(t10);
// Baked static light, RGB. A texel value v means v * kLightmapRange (game/maps/lightmap_bake.h).
Texture2D Lightmap : register(t11);
static const float kLightmapRange = 4.0;

struct VSIn {
    float3 position : POSITION;
    float3 normal : NORMAL;
    float3 color : COLOR;
    float2 uv : TEXCOORD0;
    float material : TEXCOORD1;
    float4 bone_weights : BLENDWEIGHT;
    float4 bone_indices : BLENDINDICES;
    float2 lightmap : TEXCOORD2;
};

struct VSOut {
    float4 position : SV_POSITION;
    float3 color : COLOR;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD0;
    float material : TEXCOORD1;
    float3 world : TEXCOORD2;
    float2 lightmap : TEXCOORD3;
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
    output.lightmap = input.lightmap;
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
    output.lightmap = input.lightmap;
    return output;
}

struct ShadowOut {
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
    float material : TEXCOORD1;
};

ShadowOut ShadowVS(VSIn input) {
    ShadowOut output;
    output.position = mul(light_view_proj, mul(model, float4(input.position, 1.0)));
    output.uv = input.uv;
    output.material = input.material;
    return output;
}

// Alpha-cutout casters (leaf cards, grass) punch holes in their shadows too.
void ShadowPS(ShadowOut input) {
    uint layer = (uint)clamp((int)input.material, 0, 255);
    uint slice = hero_params.x >= 0.5 ? HeroColourSlice[layer] : 0;
    float alpha = slice != 0
                      ? HeroMaterialTexture.Sample(MaterialSampler, float3(input.uv, slice - 1)).a
                      : MaterialTexture.Sample(MaterialSampler, float3(input.uv, layer)).a;
    if (alpha < 0.5) {
        discard;
    }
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
    float bias = 0.0002; // most of the bias is the caster's slope-scaled depth bias
    // Normal offset: push the lookup off the surface by the PCF filter's reach (in shadow texels,
    // camera_up.w = texel world size) so a slanted lit face never samples itself as an occluder.
    float filter_texels = 2.0 * max(shadow_params.y, 0.25) * 1.5;
    float offset = camera_up.w * (1.0 + filter_texels * sqrt(saturate(1.0 - ndotl * ndotl)));
    float4 clip = mul(light_view_proj, float4(world + normal * offset, 1.0));
    if (abs(clip.w) < 0.00001) {
        return 1.0;
    }
    float3 projected = clip.xyz / clip.w;
    // Clip space Y points up but D3D texture V points down.
    projected.xy = float2(projected.x * 0.5 + 0.5, 0.5 - projected.y * 0.5);
    if (projected.x < 0.0 || projected.x > 1.0 ||
        projected.y < 0.0 || projected.y > 1.0 ||
        projected.z < 0.0 || projected.z > 1.0) {
        return 1.0;
    }
    float quality = shadow_params.w;
    float reference = projected.z - bias;
    if (quality < 0.5) {
        return ShadowMap.SampleCmpLevelZero(ShadowSampler, projected.xy, reference);
    }
    // Each tap filters four depth comparisons. Spread nine taps across the penumbra.
    float spacing = max(shadow_params.y, 0.25) * shadow_params.x;
    spacing *= quality < 1.5 ? 1.0 : (quality > 2.5 ? 2.25 : 1.5);
    float lit = 0.0;
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            float weight = (x == 0 ? 2.0 : 1.0) * (y == 0 ? 2.0 : 1.0);
            float2 uv = projected.xy + float2(x, y) * spacing;
            lit += weight * ShadowMap.SampleCmpLevelZero(ShadowSampler, uv, reference);
        }
    }
    return lit * (1.0 / 16.0);
}

float3 sky_irradiance(float3 normal) {
    float up = clamp(normal.z * 0.5 + 0.5, 0.0, 1.0);
    float3 sky = ambient.rgb * (0.62 + 0.58 * up);
    float3 ground = ambient.rgb * float3(0.72, 0.58, 0.44) * (0.55 + 0.45 * (1.0 - up));
    return sky + ground;
}

// Analytic daytime sky (linear radiance, before tone mapping). Cheap stand-in for a
// physically based sky: Rayleigh-like blue gradient, Mie-like warm glow around the sun,
// pale horizon haze. `with_sun` adds the sun disc (sky pass only; fog must not get it).
float3 sky_radiance(float3 direction, bool with_sun) {
    float3 sun = sun_direction_normalized();
    float up = direction.z;
    float elevation = saturate(up);
    float3 zenith = float3(0.055, 0.17, 0.42);
    float3 horizon = float3(0.36, 0.45, 0.56);
    float3 sky = lerp(horizon, zenith, pow(elevation, 0.45));
    // Below the horizon: hazy, slightly darker horizon colour (never brown).
    sky = lerp(sky, horizon * 0.72, smoothstep(0.0, -0.25, up));
    float sun_dot = saturate(dot(direction, sun));
    float3 warm = sun_color.rgb * float3(1.0, 0.86, 0.68);
    sky += warm * (pow(sun_dot, 6.0) * 0.10 + pow(sun_dot, 48.0) * 0.30) * sun_color.w;
    // Haze brightens toward the horizon on the sun side.
    sky += warm * 0.08 * pow(1.0 - elevation, 6.0) * (0.4 + 0.6 * sun_dot);
    if (with_sun) {
        float disk = smoothstep(0.99955, 0.99975, sun_dot);
        sky += sun_color.rgb * sun_color.w * disk * 14.0;
    }
    return sky;
}

// Filmic tone mapping (Narkowicz ACES fit). Exposure 2.3 keeps mid-grey where the old curve
// put it; highlights roll off softly instead of flattening, and a touch of saturation restores
// colour lost in the shoulder. Applied once, in the post pass, on linear HDR scene colour.
float3 tonemap(float3 color) {
    if (quality_params.w < 0.5) {
        float3 exposed = color * 1.6;
        return saturate(exposed / (1.0 + exposed));
    }
    float exposure = post_params.x > 0.0 ? post_params.x : 2.3;
    float3 x = color * exposure;
    float3 mapped = saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
    float luma = dot(mapped, float3(0.2126, 0.7152, 0.0722));
    return saturate(lerp(float3(luma, luma, luma), mapped, 1.06));
}

// BC5 stores only XY. Z is reconstructed, and that 0..1 Z stands in for height.
float3 sample_tangent_normal(float2 uv, float layer, uint hero_slice) {
    float2 xy = hero_slice != 0
                    ? HeroNormalTexture.Sample(MaterialSampler, float3(uv, hero_slice - 1)).xy
                    : NormalTexture.Sample(MaterialSampler, float3(uv, layer)).xy;
    xy = xy * 2.0 - 1.0;
    float z = sqrt(saturate(1.0 - dot(xy, xy)));
    return float3(xy, z);
}

// A few parallax steps. The normal's Z stands in for height (we have no height map).
float2 parallax_uv(float3 geometric, float3 world, float2 uv, float layer, uint hero_slice) {
    if (quality_params.z < 0.5) {
        return uv;
    }
    float3 view = normalize(camera_position.xyz - world);
    float3 dp1 = ddx(world);
    float3 dp2 = ddy(world);
    float2 duv1 = ddx(uv);
    float2 duv2 = ddy(uv);
    float3 tangent = cross(dp2, geometric) * duv1.x + cross(geometric, dp1) * duv2.x;
    float3 bitangent = cross(dp2, geometric) * duv1.y + cross(geometric, dp1) * duv2.y;
    float tlen = length(tangent);
    float blen = length(bitangent);
    if (tlen < 1e-5 || blen < 1e-5) {
        return uv;
    }
    tangent /= tlen;
    bitangent /= blen;
    float2 view_uv = float2(dot(view, tangent), dot(view, bitangent));
    float2 offset = 0.0;
    [unroll] for (int step = 0; step < 4; ++step) {
        float height = sample_tangent_normal(uv - offset, layer, hero_slice).z * 0.5 + 0.5;
        offset = view_uv * (1.0 - height) * 0.04;
    }
    return uv - offset;
}

// Tangent frame from screen-space derivatives (no vertex tangents needed).
float3 perturb_normal(float3 normal, float3 world, float2 uv, float layer, uint hero_slice) {
    float3 sampled = sample_tangent_normal(uv, layer, hero_slice);
    float3 dp1 = ddx(world);
    float3 dp2 = ddy(world);
    float2 duv1 = ddx(uv);
    float2 duv2 = ddy(uv);
    float3 dp2perp = cross(dp2, normal);
    float3 dp1perp = cross(normal, dp1);
    float3 tangent = dp2perp * duv1.x + dp1perp * duv2.x;
    float3 bitangent = dp2perp * duv1.y + dp1perp * duv2.y;
    float scale = max(dot(tangent, tangent), dot(bitangent, bitangent));
    if (scale < 1e-20) {
        return normal;
    }
    scale = rsqrt(scale);
    return normalize(tangent * (sampled.x * scale) + bitangent * (sampled.y * scale) + normal * sampled.z);
}

// Per-pixel local light: distance falloff, spot cone, Lambert plus the sun's GGX specular. The
// radiance uses the same scale as the sun term, so a baked light and a dynamic one match.
float3 local_light(WorldLight light, float3 world, float3 normal, float3 view_dir,
                   float3 diffuse_color, float3 f0, float roughness) {
    float3 to_light = light.position_radius.xyz - world;
    float distance_to_light = length(to_light);
    float radius = light.position_radius.w;
    if (distance_to_light >= radius || distance_to_light < 0.001) {
        return 0.0;
    }
    float3 l = to_light / distance_to_light;
    float ndl = saturate(dot(normal, l));
    if (ndl <= 0.0) {
        return 0.0;
    }
    float falloff = 1.0 - distance_to_light / radius;
    float attenuation = falloff * falloff;
    if (light.flags.y > 0.5) {
        float cos_angle = dot(-l, light.direction_cone.xyz);
        float cos_outer = light.direction_cone.w;
        if (cos_angle <= cos_outer) {
            return 0.0;
        }
        float t = saturate((cos_angle - cos_outer) / max(light.flags.z - cos_outer, 1e-4));
        attenuation *= t * t * (3.0 - 2.0 * t);
    }
    float3 radiance = light.color_intensity.rgb * light.color_intensity.w * attenuation;
    float3 half_dir = normalize(l + view_dir);
    float ndotv = max(dot(normal, view_dir), 1e-4);
    float ndoth = saturate(dot(normal, half_dir));
    float vdoth = saturate(dot(view_dir, half_dir));
    float a2 = roughness * roughness * roughness * roughness;
    float d = ndoth * ndoth * (a2 - 1.0) + 1.0;
    float distribution = a2 / max(3.14159265 * d * d, 1e-6);
    float k = roughness * roughness * 0.5;
    float visibility = 0.25 / max((ndl * (1.0 - k) + k) * (ndotv * (1.0 - k) + k), 1e-4);
    float3 fresnel = f0 + (1.0 - f0) * pow(1.0 - vdoth, 5.0);
    float3 specular = distribution * visibility * fresnel * 3.14159265;
    return (diffuse_color + specular) * radiance * ndl;
}

float4 MeshPS(VSOut input) : SV_TARGET {
    if (input.material < -0.5) {
        return float4(input.color, 1.0); // emissive effects (muzzle flash): unlit, linear HDR
    }
    uint layer_index = (uint)clamp((int)input.material, 0, 255);
    uint colour_slice = hero_params.x >= 0.5 ? HeroColourSlice[layer_index] : 0;
    uint normal_slice = hero_params.x >= 0.5 ? HeroNormalSlice[layer_index] : 0;
    float3 geometric = normalize(input.normal);
    float2 uv = parallax_uv(geometric, input.world, input.uv, input.material, normal_slice);
    float3 normal = perturb_normal(geometric, input.world, uv, input.material, normal_slice);
    float3 sun = sun_direction_normalized();
    float ndotl = max(dot(normal, sun), 0.0);
    float shadow = lerp(1.0, shadow_factor(input.normal, input.world), ambient.w);
    float direct = ndotl * sun_color.w * shadow;

    float4 sampled = colour_slice != 0
                         ? HeroMaterialTexture.Sample(MaterialSampler, float3(uv, colour_slice - 1))
                         : MaterialTexture.Sample(MaterialSampler, float3(uv, input.material));
    if (sampled.a < 0.5) {
        discard; // alpha cutout (foliage); opaque layers are always 1
    }
    float3 texel = sampled.rgb;
    float grain = dot(texel, float3(0.299, 0.587, 0.114));
    float detail = 0.38 + 0.86 * grain;
    // Photographic layers (>= 10) keep their real colour; legacy layers use luminance detail.
    // painted_metal (16) is a tintable surface: use its luminance so the map tint sets the colour.
    float3 photo = abs(input.material - 16.0) < 0.5 ? float3(grain, grain, grain) * 1.6 : texel;
    float3 base = input.material >= 9.5 ? input.color * photo * 1.05 : input.color * detail;
    // Boost player contrast. tint.a is 2 on a character and 1 on the world.
    if (tint.a > 1.5) {
        float luma = dot(base, float3(0.2126, 0.7152, 0.0722));
        base = saturate(lerp(float3(luma, luma, luma), base, 1.35));
        base = saturate((base - 0.45) * 1.25 + 0.45);
    }

    // Metal/roughness PBR (glTF model): GGX distribution, Smith visibility, Schlick Fresnel.
    float3 orm = OrmTexture.Sample(MaterialSampler, float3(uv, input.material)).rgb;
    float occlusion = orm.r;
    float roughness = clamp(orm.g, 0.045, 1.0);
    float metallic = orm.b;
    float3 diffuse_color = base * (1.0 - metallic);
    float3 f0 = lerp(float3(0.04, 0.04, 0.04), base, metallic);

    float3 view_dir = normalize(camera_position.xyz - input.world);
    float ndotv = max(dot(normal, view_dir), 1e-4);
    float3 half_dir = normalize(sun + view_dir);
    float ndoth = saturate(dot(normal, half_dir));
    float vdoth = saturate(dot(view_dir, half_dir));
    float a2 = roughness * roughness * roughness * roughness;
    float d = ndoth * ndoth * (a2 - 1.0) + 1.0;
    float distribution = a2 / max(3.14159265 * d * d, 1e-6);
    float k = roughness * roughness * 0.5;
    float visibility = 0.25 / max((ndotl * (1.0 - k) + k) * (ndotv * (1.0 - k) + k), 1e-4);
    float3 fresnel = f0 + (1.0 - f0) * pow(1.0 - vdoth, 5.0);
    // Diffuse is unnormalised (sun intensity is calibrated for it), so scale specular by pi.
    float3 specular = distribution * visibility * fresnel * 3.14159265;

    float3 indirect = diffuse_color * sky_irradiance(normal);
    float floor_bounce = max(-normal.z, 0.0) * max(sun.z, 0.0);
    indirect += diffuse_color * sun_color.rgb * sun_color.w * floor_bounce * 0.18 * shadow;
    // High shader detail adds image-based specular (Karis' mobile environment-BRDF fit).
    if (quality_params.y > 0.5) {
        float4 c0 = float4(-1.0, -0.0275, -0.572, 0.022);
        float4 c1 = float4(1.0, 0.0425, 1.04, -0.04);
        float4 r = roughness * c0 + c1;
        float a004 = min(r.x * r.x, exp2(-9.28 * ndotv)) * r.x + r.y;
        float2 env_ab = float2(-1.04, 1.04) * a004 + r.zw;
        float3 reflected = reflect(-view_dir, normal);
        float3 environment =
            lerp(sky_radiance(reflected, false), sky_irradiance(reflected), roughness);
        indirect += environment * (f0 * env_ab.x + env_ab.y) * (0.35 + 0.65 * shadow);
    }
    indirect *= lerp(1.0, occlusion, quality_params.x);

    float3 direct_light = (diffuse_color + specular) * sun_color.rgb * direct;
    float3 lit = indirect + direct_light;
    // Baked static light on lightmapped surfaces. Those skip the baked local lights (they are in
    // the atlas); props, players and effects evaluate every local light per pixel.
    bool lightmapped = light_params.y > 0.5 && input.lightmap.x >= 0.0;
    float3 baked = float3(0.0, 0.0, 0.0);
    if (lightmapped) {
        baked = Lightmap.SampleLevel(LinearClamp, input.lightmap, 0).rgb * kLightmapRange;
    }
    lit += diffuse_color * baked;
    int light_count = (int)light_params.x;
    for (int li = 0; li < light_count; ++li) {
        WorldLight light = WorldLights[li];
        if (lightmapped && light.flags.x < 0.5) {
            continue;
        }
        lit += local_light(light, input.world, normal, view_dir, diffuse_color, f0, roughness);
    }
    if (tint.a > 1.5) {
        float rim = pow(saturate(1.0 - ndotv), 2.0);
        lit += rim * 0.15;
    }
    // Aerial perspective: distant surfaces fade toward the sky colour in their direction.
    float3 to_surface = input.world - camera_position.xyz;
    float distance_units = length(to_surface);
    float haze = 1.0 - exp(-max(distance_units - 600.0, 0.0) * 0.00012);
    lit = lerp(lit, sky_radiance(to_surface / max(distance_units, 1.0), false), haze * 0.85);
    return float4(lit, 1.0); // linear HDR; tonemapped once in the post pass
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
                 camera_right_aspect.xyz * (p.x * tan_half * aspect) +
                 camera_up.xyz * (p.y * tan_half); // D3D clip Y points up
    return output;
}

float4 SkyPS(SkyOut input) : SV_TARGET {
    float3 direction = normalize(input.ray);
    float3 sky = sky_radiance(direction, true);
    return float4(sky, 1.0); // linear HDR
}

// Native-resolution tone map from the linear HDR scene colour to the back buffer.
float4 TonemapPS(SkyOut input) : SV_TARGET {
    float2 uv = input.position.xy * present_params.zw;
    float3 scene = SceneColor.Sample(LinearClamp, uv).rgb;
    return float4(tonemap(scene), 1.0);
}

// Spatial upscale. The scene was rendered at an FSR 1 scale; this sharpens it to the display,
// then tone maps. The sharpen runs in linear HDR so highlights keep their shape.
float4 UpscalePS(SkyOut input) : SV_TARGET {
    float2 uv = input.position.xy * present_params.zw;
    float2 texel = 1.0 / max(present_params.xy, float2(1.0, 1.0));
    float3 center = SceneColor.Sample(LinearClamp, uv).rgb;
    float3 left = SceneColor.Sample(LinearClamp, uv + float2(-texel.x, 0.0)).rgb;
    float3 right = SceneColor.Sample(LinearClamp, uv + float2(texel.x, 0.0)).rgb;
    float3 up = SceneColor.Sample(LinearClamp, uv + float2(0.0, -texel.y)).rgb;
    float3 down = SceneColor.Sample(LinearClamp, uv + float2(0.0, texel.y)).rgb;
    float horizontal = abs(dot(left - right, float3(0.2126, 0.7152, 0.0722)));
    float vertical = abs(dot(up - down, float3(0.2126, 0.7152, 0.0722)));
    float3 along = horizontal < vertical ? 0.5 * (left + right) : 0.5 * (up + down);
    float3 sharpened = center * 1.4 - along * 0.4;
    return float4(tonemap(max(sharpened + (center - along) * 0.15, 0.0)), 1.0);
}
