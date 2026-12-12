#if defined(OS_RENDERER_D3D11)
#include "engine/renderer/renderer.h"

#include "engine/renderer/frustum.h"
#include "engine/renderer/ui_font.h"

#include "d3d11_shaders_generated.h"

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include "engine/core/clock.h"
#include "engine/core/frame_stats.h"
#include "engine/core/log.h"
#include "engine/platform/platform.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_5.h>
#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_sdl3.h>
#include <windows.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "engine/renderer/bc_texture.h"
#include "engine/renderer/hero_layers.h"
#include "engine/renderer/material_layers.h"
#include "engine/renderer/png_writer.h"
#include "engine/renderer/render_stats.h"

namespace ose {
namespace {

constexpr uint32_t kMaterialTextureSize = 512;
constexpr uint32_t kMaterialMipLevels = 10; // 512 -> 1
constexpr uint32_t kMaxSkinJoints = 64;
// World camera clip planes (units = inches). A 1-unit near plane keeps depth precision high
// enough that coplanar-ish surfaces (decals, glass) don't z-fight; the viewmodel has its own.
constexpr float kNearPlane = 1.0f;
constexpr float kFarPlane = 16384.0f;
constexpr uint32_t kMaxSkinnedPlayers = 64;
constexpr std::size_t kViewmodelPaletteSlot = kMaxSkinnedPlayers - 1;

struct GpuVertex {
    glm::vec3 position{};
    glm::vec3 normal{0.0f, 0.0f, 1.0f};
    glm::vec3 color{0.5f, 0.5f, 0.5f};
    glm::vec2 uv{};
    float material = 0.0f;
    glm::vec4 bone_weights{0.0f};
    glm::vec4 bone_indices{0.0f};
    glm::vec2 lightmap{-1.0f, -1.0f};
};

struct FrameConstants {
    glm::mat4 view_proj{1.0f};
    glm::mat4 light_view_proj{1.0f};
    glm::vec4 sun_direction{0.0f, 0.0f, 1.0f, 0.0f};
    glm::vec4 sun_color{1.0f};
    glm::vec4 ambient{0.2f};
    glm::vec4 shadow_params{0.0f, 1.0f, 0.0f, 3.0f};
    glm::vec4 camera_position{};
    glm::vec4 camera_forward_tan{};
    glm::vec4 camera_right_aspect{};
    glm::vec4 camera_up{};
    glm::vec4 quality_params{};
    glm::vec4 present_params{};
    // x: hero arrays active, y: colour slices, z: normal slices, w: reserved.
    glm::vec4 hero_params{0.0f};
    // x: world light count, y: lightmap bound.
    glm::vec4 light_params{};
    // x: ACES exposure, yzw reserved.
    glm::vec4 post_params{};
};

struct ObjectConstants {
    glm::mat4 model{1.0f};
    glm::vec4 tint{1.0f};
    glm::ivec4 joint_base{0};
};

// One world light as the shader reads it (WorldLight in d3d11_mesh.hlsl).
struct GpuLight {
    glm::vec4 position_radius{};
    glm::vec4 color_intensity{};
    glm::vec4 direction_cone{}; // xyz aim, w cos(outer cone)
    glm::vec4 flags{};          // x dynamic, y spot, z cos(inner cone)
};
constexpr std::size_t kMaxWorldLights = 32;

struct GpuMesh {
    ID3D11Buffer* vertex_buffer = nullptr;
    ID3D11Buffer* index_buffer = nullptr;
    uint32_t index_count = 0;
    uint32_t vertex_count = 0;
};

template <typename T> void release(T*& resource) {
    if (resource != nullptr) {
        resource->Release();
        resource = nullptr;
    }
}

[[nodiscard]] bool compile_shader(const char* name, const char* entry, const char* target,
                                  ID3DBlob** blob, std::string& error) {
    ID3DBlob* errors = nullptr;
    const HRESULT result = D3DCompile(
        kD3D11ShaderSource, std::strlen(kD3D11ShaderSource), name, nullptr, nullptr, entry, target,
        D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, blob, &errors);
    if (FAILED(result)) {
        if (errors != nullptr) {
            error = std::string{"shader compile failed: "} +
                    static_cast<const char*>(errors->GetBufferPointer());
            errors->Release();
        } else {
            error = std::string{"shader compile failed: "} + name;
        }
        return false;
    }
    if (errors != nullptr) {
        errors->Release();
    }
    return true;
}

// Backdrop blur for menus over the live scene: downsample, separable gaussian, composite.
constexpr const char* kBlurShaderSource = R"(
Texture2D source_tex : register(t0);
Texture2D blur_tex : register(t1);
SamplerState linear_clamp : register(s0);
cbuffer BlurConstants : register(b0) {
    float2 texel;
    float strength;
    float darken;
};
struct VsOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
VsOut vs_fullscreen(uint id : SV_VertexID) {
    VsOut o;
    float2 p = float2((id == 2) ? 3.0 : -1.0, (id == 1) ? 3.0 : -1.0);
    o.pos = float4(p, 0.0, 1.0);
    o.uv = float2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
    return o;
}
float4 ps_down(VsOut i) : SV_Target {
    float4 c = source_tex.Sample(linear_clamp, i.uv + texel * float2(-1, -1));
    c += source_tex.Sample(linear_clamp, i.uv + texel * float2(1, -1));
    c += source_tex.Sample(linear_clamp, i.uv + texel * float2(-1, 1));
    c += source_tex.Sample(linear_clamp, i.uv + texel * float2(1, 1));
    return c * 0.25;
}
static const float w[5] = {0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216};
float4 blur(VsOut i, float2 dir) {
    float4 c = source_tex.Sample(linear_clamp, i.uv) * w[0];
    [unroll] for (int k = 1; k < 5; ++k) {
        c += source_tex.Sample(linear_clamp, i.uv + dir * texel * (k * 1.5)) * w[k];
        c += source_tex.Sample(linear_clamp, i.uv - dir * texel * (k * 1.5)) * w[k];
    }
    return c;
}
float4 ps_blur_h(VsOut i) : SV_Target { return blur(i, float2(1, 0)); }
float4 ps_blur_v(VsOut i) : SV_Target { return blur(i, float2(0, 1)); }
float4 ps_composite(VsOut i) : SV_Target {
    float3 sharp = source_tex.Sample(linear_clamp, i.uv).rgb;
    float3 soft = blur_tex.Sample(linear_clamp, i.uv).rgb * (1.0 - darken);
    return float4(lerp(sharp, soft, strength), 1.0);
}
)";

[[nodiscard]] bool compile_blur_shader(const char* entry, const char* target, ID3DBlob** blob,
                                       std::string& error) {
    ID3DBlob* errors = nullptr;
    const HRESULT result =
        D3DCompile(kBlurShaderSource, std::strlen(kBlurShaderSource), "blur", nullptr, nullptr,
                   entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, blob, &errors);
    if (FAILED(result)) {
        error = std::string{"blur shader compile failed: "} +
                (errors != nullptr ? static_cast<const char*>(errors->GetBufferPointer()) : entry);
    }
    if (errors != nullptr) {
        errors->Release();
    }
    return SUCCEEDED(result);
}

void append_quad(RenderMesh& mesh, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c,
                 const glm::vec3& d, const glm::vec3& color, const glm::vec3& normal) {
    const glm::vec3 u_axis = glm::normalize(b - a);
    const glm::vec3 v_axis = glm::normalize(glm::cross(normal, u_axis));
    const auto push = [&](const glm::vec3& point) {
        const glm::vec3 offset = point - a;
        mesh.vertices.push_back({{point.x, point.y, point.z},
                                 {normal.x, normal.y, normal.z},
                                 {color.x, color.y, color.z},
                                 static_cast<float>(glm::dot(offset, u_axis)) / 64.0f,
                                 static_cast<float>(glm::dot(offset, v_axis)) / 64.0f,
                                 0.0f});
    };
    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    push(a);
    push(b);
    push(c);
    push(d);
    mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

[[nodiscard]] RenderMesh make_box_mesh(std::span<const RenderBox> boxes) {
    RenderMesh mesh;
    for (const RenderBox& box : boxes) {
        const glm::vec3 center{box.center.x, box.center.y, box.center.z};
        const glm::vec3 half{std::max(box.half.x, 0.01f), std::max(box.half.y, 0.01f),
                             std::max(box.half.z, 0.01f)};
        const glm::vec3 color{box.color.x, box.color.y, box.color.z};
        const glm::vec3 min = center - half;
        const glm::vec3 max = center + half;
        append_quad(mesh, {min.x, min.y, max.z}, {max.x, min.y, max.z}, {max.x, max.y, max.z},
                    {min.x, max.y, max.z}, color, {0.0f, 0.0f, 1.0f});
        append_quad(mesh, {min.x, min.y, min.z}, {min.x, max.y, min.z}, {max.x, max.y, min.z},
                    {max.x, min.y, min.z}, color, {0.0f, 0.0f, -1.0f});
        append_quad(mesh, {max.x, min.y, min.z}, {max.x, max.y, min.z}, {max.x, max.y, max.z},
                    {max.x, min.y, max.z}, color, {1.0f, 0.0f, 0.0f});
        append_quad(mesh, {min.x, min.y, min.z}, {min.x, min.y, max.z}, {min.x, max.y, max.z},
                    {min.x, max.y, min.z}, color, {-1.0f, 0.0f, 0.0f});
        append_quad(mesh, {min.x, max.y, min.z}, {min.x, max.y, max.z}, {max.x, max.y, max.z},
                    {max.x, max.y, min.z}, color, {0.0f, 1.0f, 0.0f});
        append_quad(mesh, {min.x, min.y, min.z}, {max.x, min.y, min.z}, {max.x, min.y, max.z},
                    {min.x, min.y, max.z}, color, {0.0f, -1.0f, 0.0f});
    }
    return mesh;
}

[[nodiscard]] bool load_material_image(const std::string& path, uint32_t size,
                                       std::vector<uint8_t>& output) {
    int width = 0;
    int height = 0;
    int channels = 0;
    unsigned char* image = stbi_load(path.c_str(), &width, &height, &channels, 4);
    if (image == nullptr) {
        return false;
    }
    output.resize(static_cast<std::size_t>(size) * size * 4);
    // Area filter (box average) when downscaling, nearest otherwise.
    const uint32_t step_x = std::max(1u, static_cast<uint32_t>(width) / size);
    const uint32_t step_y = std::max(1u, static_cast<uint32_t>(height) / size);
    for (uint32_t y = 0; y < size; ++y) {
        for (uint32_t x = 0; x < size; ++x) {
            const uint32_t sx = width > 0 ? x * static_cast<uint32_t>(width) / size : 0;
            const uint32_t sy = height > 0 ? y * static_cast<uint32_t>(height) / size : 0;
            uint32_t sum[4]{};
            for (uint32_t oy = 0; oy < step_y; ++oy) {
                for (uint32_t ox = 0; ox < step_x; ++ox) {
                    const std::size_t source =
                        (static_cast<std::size_t>(
                             std::min<uint32_t>(sy + oy, static_cast<uint32_t>(height) - 1)) *
                             static_cast<uint32_t>(width) +
                         std::min<uint32_t>(sx + ox, static_cast<uint32_t>(width) - 1)) *
                        4;
                    for (int c = 0; c < 4; ++c) {
                        sum[c] += image[source + static_cast<std::size_t>(c)];
                    }
                }
            }
            const std::size_t target = (static_cast<std::size_t>(y) * size + x) * 4;
            for (int c = 0; c < 4; ++c) {
                output[target + static_cast<std::size_t>(c)] =
                    static_cast<uint8_t>(sum[c] / (step_x * step_y));
            }
        }
    }
    stbi_image_free(image);
    return true;
}

[[nodiscard]] std::array<uint8_t, 4> material_tint(uint32_t layer) {
    static constexpr std::array<std::array<uint8_t, 4>, 10> colors{{
        {128, 128, 128, 255},
        {150, 145, 136, 255},
        {128, 78, 58, 255},
        {96, 104, 118, 255},
        {125, 92, 55, 255},
        {90, 95, 100, 255},
        {72, 78, 86, 255},
        {82, 122, 150, 255},
        {158, 158, 158, 255},
        {220, 120, 40, 255},
    }};
    return colors[layer % colors.size()];
}

void copy_osbc_mips(const OsbcView& view, uint32_t size, uint32_t mip_levels,
                    std::vector<std::vector<uint8_t>>& mips) {
    const uint8_t* cursor = view.payload;
    mips.resize(mip_levels);
    for (uint32_t mip = 0; mip < mip_levels; ++mip) {
        const uint32_t side = std::max(1u, size >> mip);
        const uint32_t bytes = bc_level_bytes(side, side);
        mips[mip].assign(cursor, cursor + bytes);
        cursor += bytes;
    }
}

bool read_osbc_mips(const std::string& path, BcKind kind, uint32_t size, uint32_t mip_levels,
                    std::vector<std::vector<uint8_t>>& mips) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    const std::vector<uint8_t> file(std::istreambuf_iterator<char>(in), {});
    OsbcView view;
    if (!parse_osbc(file.data(), file.size(), kind, size, mip_levels, view)) {
        return false;
    }
    copy_osbc_mips(view, size, mip_levels, mips);
    return true;
}

} // namespace

struct Renderer::Impl {
    Platform* platform = nullptr;
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    IDXGISwapChain* swapchain = nullptr;
    ID3D11RenderTargetView* backbuffer_rtv = nullptr;
    ID3D11Texture2D* backbuffer_texture = nullptr;
    ID3D11Texture2D* capture_staging = nullptr;
    uint32_t capture_width = 0;
    uint32_t capture_height = 0;
    DXGI_FORMAT capture_format = DXGI_FORMAT_UNKNOWN;
    bool capture_next_frame = false;
    bool capture_ready = false;
    ID3D11Texture2D* msaa_texture = nullptr;
    ID3D11RenderTargetView* msaa_rtv = nullptr;
    ID3D11Texture2D* depth_texture = nullptr;
    ID3D11DepthStencilView* depth_dsv = nullptr;
    ID3D11ShaderResourceView* depth_srv = nullptr;
    ID3D11Texture2D* shadow_texture = nullptr;
    ID3D11DepthStencilView* shadow_dsv = nullptr;
    ID3D11ShaderResourceView* shadow_srv = nullptr;
    ID3D11Texture2D* material_texture = nullptr;
    ID3D11ShaderResourceView* material_srv = nullptr;
    ID3D11Texture2D* normal_texture = nullptr;
    ID3D11ShaderResourceView* normal_srv = nullptr;
    ID3D11Texture2D* orm_texture = nullptr;
    ID3D11ShaderResourceView* orm_srv = nullptr;
    // 1024 px hero arrays (empty when disabled or when the manifest selects no layer).
    ID3D11Texture2D* hero_material_texture = nullptr;
    ID3D11ShaderResourceView* hero_material_srv = nullptr;
    ID3D11Texture2D* hero_normal_texture = nullptr;
    ID3D11ShaderResourceView* hero_normal_srv = nullptr;
    // layer -> hero slice + 1 (0 = sample the 512 px base array).
    ID3D11Buffer* hero_colour_slice_buffer = nullptr;
    ID3D11ShaderResourceView* hero_colour_slice_srv = nullptr;
    ID3D11Buffer* hero_normal_slice_buffer = nullptr;
    ID3D11ShaderResourceView* hero_normal_slice_srv = nullptr;
    bool hero_enabled = true;
    std::uint64_t hero_budget_bytes = 64ull * 1024ull * 1024ull;
    HeroLayerPlan hero_plan{};
    std::vector<HeroSourceInfo> hero_sources;
    bool hero_dirty = false;
    ID3D11SamplerState* material_sampler = nullptr;
    ID3D11SamplerState* shadow_sampler = nullptr;
    ID3D11Buffer* frame_cb = nullptr;
    ID3D11Buffer* object_cb = nullptr;
    ID3D11Buffer* bone_buffer = nullptr;
    ID3D11ShaderResourceView* bone_srv = nullptr;
    ID3D11Buffer* world_light_buffer = nullptr;
    ID3D11ShaderResourceView* world_light_srv = nullptr;
    uint32_t world_light_count = 0;
    ID3D11Texture2D* lightmap_texture = nullptr;
    ID3D11ShaderResourceView* lightmap_srv = nullptr;
    ID3D11VertexShader* mesh_vs = nullptr;
    ID3D11PixelShader* mesh_ps = nullptr;
    ID3D11VertexShader* skinned_vs = nullptr;
    ID3D11VertexShader* shadow_vs = nullptr;
    ID3D11PixelShader* shadow_ps = nullptr;
    ID3D11VertexShader* sky_vs = nullptr;
    ID3D11PixelShader* sky_ps = nullptr;
    ID3D11PixelShader* upscale_ps = nullptr;
    ID3D11PixelShader* tonemap_ps = nullptr;
    ID3D11Texture2D* scene_texture = nullptr;
    ID3D11RenderTargetView* scene_rtv = nullptr;
    ID3D11ShaderResourceView* scene_srv = nullptr;
    ID3D11SamplerState* linear_sampler = nullptr;
    ID3D11InputLayout* mesh_layout = nullptr;
    ID3D11InputLayout* skinned_layout = nullptr;
    ID3D11InputLayout* shadow_layout = nullptr;
    ID3D11RasterizerState* rasterizer = nullptr;
    ID3D11RasterizerState* shadow_rasterizer = nullptr;
    ID3D11DepthStencilState* depth_write = nullptr;
    ID3D11DepthStencilState* depth_disabled = nullptr;

    // Three frames in flight so GetData never stalls the CPU. Issued only while the overlay is on.
    static constexpr int kGpuTimingSlots = 3;
    // One timestamp per pass boundary: the start of the shadow pass plus one mark after each of
    // the kGpuPassCount passes.
    static constexpr int kGpuPassMarks = kGpuPassCount + 1;
    struct GpuTimingSlot {
        ID3D11Query* disjoint = nullptr;
        std::array<ID3D11Query*, kGpuPassMarks> marks{};
        bool issued = false;
    };
    std::array<GpuTimingSlot, kGpuTimingSlots> gpu_slots{};
    int gpu_slot_cursor = 0;
    int gpu_open_slot = -1;
    bool gpu_timing_enabled = false;
    bool gpu_timing_supported = true;
    double last_submit_cpu_ms = 0.0;
    double last_gpu_ms = -1.0;
    GpuPassTimes last_gpu_passes{};
    std::uint64_t gpu_sample_serial = 0;

    // What the last draw() submitted, for the overlay and the benchmark report. ImGui's own
    // draw list is not counted (see render_stats.h).
    RenderFrameStats frame_stats{};

    void release_gpu_timing() {
        for (GpuTimingSlot& slot : gpu_slots) {
            release(slot.disjoint);
            for (ID3D11Query*& mark : slot.marks) {
                release(mark);
            }
            slot.issued = false;
        }
        gpu_open_slot = -1;
        gpu_slot_cursor = 0;
        last_gpu_passes = GpuPassTimes{};
    }

    bool ensure_gpu_timing() {
        if (gpu_slots[0].disjoint != nullptr) {
            return true;
        }
        if (!gpu_timing_supported || device == nullptr) {
            return false;
        }
        D3D11_QUERY_DESC desc{};
        for (GpuTimingSlot& slot : gpu_slots) {
            desc.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
            if (FAILED(device->CreateQuery(&desc, &slot.disjoint))) {
                gpu_timing_supported = false;
                release_gpu_timing();
                return false;
            }
            desc.Query = D3D11_QUERY_TIMESTAMP;
            for (ID3D11Query*& mark : slot.marks) {
                if (FAILED(device->CreateQuery(&desc, &mark))) {
                    gpu_timing_supported = false;
                    release_gpu_timing();
                    return false;
                }
            }
        }
        return true;
    }

    void poll_gpu_timing() {
        if (context == nullptr) {
            return;
        }
        for (int step = 0; step < kGpuTimingSlots; ++step) {
            GpuTimingSlot& slot = gpu_slots[(gpu_slot_cursor + step) % kGpuTimingSlots];
            if (!slot.issued) {
                continue;
            }
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint{};
            const HRESULT ready = context->GetData(slot.disjoint, &disjoint, sizeof(disjoint),
                                                   D3D11_ASYNC_GETDATA_DONOTFLUSH);
            if (ready != S_OK) {
                continue;
            }
            std::array<UINT64, kGpuPassMarks> stamps{};
            bool stamps_ready = true;
            for (int mark = 0; mark < kGpuPassMarks && stamps_ready; ++mark) {
                stamps_ready =
                    context->GetData(slot.marks[static_cast<std::size_t>(mark)],
                                     &stamps[static_cast<std::size_t>(mark)], sizeof(UINT64),
                                     D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK;
            }
            if (!stamps_ready) {
                continue;
            }
            slot.issued = false;
            const bool clocks_valid = disjoint.Disjoint == FALSE && disjoint.Frequency != 0;
            GpuPassTimes times;
            for (int pass = 0; pass < kGpuPassCount; ++pass) {
                times.ms[static_cast<std::size_t>(pass)] =
                    gpu_elapsed_ms(stamps[static_cast<std::size_t>(pass)],
                                   stamps[static_cast<std::size_t>(pass) + 1], disjoint.Frequency,
                                   disjoint.Disjoint != FALSE);
            }
            last_gpu_passes = times;
            ++gpu_sample_serial;
            if (clocks_valid) {
                last_gpu_ms =
                    gpu_elapsed_ms(stamps.front(), stamps.back(), disjoint.Frequency, false);
            }
        }
    }

    void mark_gpu_pass(int mark) {
        if (gpu_open_slot < 0 || context == nullptr || mark < 0 || mark >= kGpuPassMarks) {
            return;
        }
        context->End(gpu_slots[static_cast<std::size_t>(gpu_open_slot)]
                         .marks[static_cast<std::size_t>(mark)]);
    }

    void begin_gpu_timing() {
        gpu_open_slot = -1;
        if (!gpu_timing_enabled || context == nullptr || !ensure_gpu_timing()) {
            return;
        }
        GpuTimingSlot& slot = gpu_slots[gpu_slot_cursor];
        if (slot.issued) {
            return;
        }
        context->Begin(slot.disjoint);
        context->End(slot.marks[0]);
        gpu_open_slot = gpu_slot_cursor;
    }

    void end_gpu_timing() {
        if (gpu_open_slot < 0 || context == nullptr) {
            return;
        }
        GpuTimingSlot& slot = gpu_slots[gpu_open_slot];
        context->End(slot.marks[kGpuPassMarks - 1]);
        context->End(slot.disjoint);
        slot.issued = true;
        gpu_slot_cursor = (gpu_open_slot + 1) % kGpuTimingSlots;
        gpu_open_slot = -1;
    }

    GpuMesh world_mesh;
    struct ChunkBounds {
        Vec3 min;
        Vec3 max;
    };
    std::vector<ChunkBounds> world_chunk_bounds;
    bool shadow_dirty = true;
    std::vector<GpuMesh> world_chunk_meshes;
    std::vector<uint8_t> world_chunk_visible; // empty = all
    bool use_world_chunks = false;
    GpuMesh effect_mesh;
    GpuMesh viewmodel_mesh;
    GpuMesh viewmodel_skinned_mesh;
    std::vector<std::array<float, 16>> viewmodel_joints;
    std::array<GpuMesh, kMaxSkinnedModels> skinned_meshes{};
    std::array<GpuMesh, kMaxWorldWeaponModels> world_weapon_meshes{};
    std::vector<RenderSkinnedPlayer> skinned_players;
    RenderMesh world_mesh_cpu;
    glm::vec3 world_bounds_min{};
    glm::vec3 world_bounds_max{};
    bool world_bounds_valid = false;
    FrameConstants current_frame{};
    glm::mat4 current_view_proj{1.0f};

    RenderCamera camera;
    RenderViewmodel viewmodel;
    RenderSun sun;
    bool scene_visible = true;
    // Backdrop blur (menus).
    float blur_strength = 0.0f;
    float blur_darken = 0.0f;
    bool blur_failed = false;
    ID3D11VertexShader* blur_vs = nullptr;
    ID3D11PixelShader* blur_down_ps = nullptr;
    ID3D11PixelShader* blur_h_ps = nullptr;
    ID3D11PixelShader* blur_v_ps = nullptr;
    ID3D11PixelShader* blur_composite_ps = nullptr;
    ID3D11SamplerState* blur_sampler = nullptr;
    ID3D11Buffer* blur_cb = nullptr;
    ID3D11Texture2D* blur_copy = nullptr;
    ID3D11ShaderResourceView* blur_copy_srv = nullptr;
    std::array<ID3D11Texture2D*, 2> blur_tex{};
    std::array<ID3D11RenderTargetView*, 2> blur_rtv{};
    std::array<ID3D11ShaderResourceView*, 2> blur_srv{};
    uint32_t blur_width = 0;
    uint32_t blur_height = 0;

    void release_blur_targets() {
        release(blur_copy_srv);
        release(blur_copy);
        for (std::size_t i = 0; i < 2; ++i) {
            release(blur_srv[i]);
            release(blur_rtv[i]);
            release(blur_tex[i]);
        }
        blur_width = 0;
        blur_height = 0;
    }

    void release_blur() {
        release_blur_targets();
        release(blur_vs);
        release(blur_down_ps);
        release(blur_h_ps);
        release(blur_v_ps);
        release(blur_composite_ps);
        release(blur_sampler);
        release(blur_cb);
    }

    bool create_blur_pipeline() {
        if (blur_vs != nullptr) {
            return true;
        }
        std::string error;
        ID3DBlob* blob = nullptr;
        if (!compile_blur_shader("vs_fullscreen", "vs_5_0", &blob, error)) {
            return false;
        }
        device->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr,
                                   &blur_vs);
        blob->Release();
        const std::array<std::pair<const char*, ID3D11PixelShader**>, 4> pixel{{
            {"ps_down", &blur_down_ps},
            {"ps_blur_h", &blur_h_ps},
            {"ps_blur_v", &blur_v_ps},
            {"ps_composite", &blur_composite_ps},
        }};
        for (const auto& [entry, target] : pixel) {
            blob = nullptr;
            if (!compile_blur_shader(entry, "ps_5_0", &blob, error)) {
                return false;
            }
            device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr,
                                      target);
            blob->Release();
        }
        D3D11_SAMPLER_DESC sampler{};
        sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler.MaxLOD = D3D11_FLOAT32_MAX;
        device->CreateSamplerState(&sampler, &blur_sampler);
        D3D11_BUFFER_DESC cb{};
        cb.ByteWidth = 16;
        cb.Usage = D3D11_USAGE_DYNAMIC;
        cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        device->CreateBuffer(&cb, nullptr, &blur_cb);
        return blur_vs && blur_down_ps && blur_h_ps && blur_v_ps && blur_composite_ps &&
               blur_sampler && blur_cb;
    }

    bool ensure_blur_targets() {
        if (blur_width == width && blur_height == height && blur_copy != nullptr) {
            return true;
        }
        release_blur_targets();
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = width;
        desc.Height = height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, &blur_copy)) ||
            FAILED(device->CreateShaderResourceView(blur_copy, nullptr, &blur_copy_srv))) {
            return false;
        }
        desc.Width = std::max(1u, width / 4);
        desc.Height = std::max(1u, height / 4);
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        for (std::size_t i = 0; i < 2; ++i) {
            if (FAILED(device->CreateTexture2D(&desc, nullptr, &blur_tex[i])) ||
                FAILED(device->CreateRenderTargetView(blur_tex[i], nullptr, &blur_rtv[i])) ||
                FAILED(device->CreateShaderResourceView(blur_tex[i], nullptr, &blur_srv[i]))) {
                return false;
            }
        }
        blur_width = width;
        blur_height = height;
        return true;
    }

    void blur_pass(ID3D11RenderTargetView* target, uint32_t target_w, uint32_t target_h,
                   ID3D11PixelShader* shader, ID3D11ShaderResourceView* source,
                   ID3D11ShaderResourceView* second, float texel_x, float texel_y) {
        ID3D11ShaderResourceView* null_srv[2]{nullptr, nullptr};
        context->PSSetShaderResources(0, 2, null_srv);
        context->OMSetRenderTargets(1, &target, nullptr);
        D3D11_VIEWPORT viewport{
            0.0f, 0.0f, static_cast<float>(target_w), static_cast<float>(target_h), 0.0f, 1.0f};
        context->RSSetViewports(1, &viewport);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context->Map(blur_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            const float constants[4] = {texel_x, texel_y, blur_strength, blur_darken};
            std::memcpy(mapped.pData, constants, sizeof(constants));
            context->Unmap(blur_cb, 0);
        }
        ID3D11ShaderResourceView* views[2]{source, second};
        context->PSSetShaderResources(0, 2, views);
        context->PSSetShader(shader, nullptr, 0);
        context->Draw(3, 0);
        frame_stats.add(GpuPass::post, 3);
    }

    void apply_backdrop_blur() {
        if (blur_strength <= 0.001f || blur_failed) {
            return;
        }
        if (!create_blur_pipeline() || !ensure_blur_targets()) {
            blur_failed = true;
            return;
        }
        context->CopyResource(blur_copy, backbuffer_texture);
        context->IASetInputLayout(nullptr);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(blur_vs, nullptr, 0);
        context->PSSetConstantBuffers(0, 1, &blur_cb);
        context->PSSetSamplers(0, 1, &blur_sampler);
        context->RSSetState(nullptr);
        context->OMSetDepthStencilState(nullptr, 0);
        context->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        const uint32_t qw = std::max(1u, width / 4);
        const uint32_t qh = std::max(1u, height / 4);
        const float fx = 1.0f / static_cast<float>(width);
        const float fy = 1.0f / static_cast<float>(height);
        const float qx = 1.0f / static_cast<float>(qw);
        const float qy = 1.0f / static_cast<float>(qh);
        blur_pass(blur_rtv[0], qw, qh, blur_down_ps, blur_copy_srv, nullptr, fx * 1.5f, fy * 1.5f);
        const int iterations = 1 + static_cast<int>(blur_strength * 2.0f);
        for (int i = 0; i < iterations; ++i) {
            blur_pass(blur_rtv[1], qw, qh, blur_h_ps, blur_srv[0], nullptr, qx, qy);
            blur_pass(blur_rtv[0], qw, qh, blur_v_ps, blur_srv[1], nullptr, qx, qy);
        }
        blur_pass(backbuffer_rtv, width, height, blur_composite_ps, blur_copy_srv, blur_srv[0], fx,
                  fy);
        ID3D11ShaderResourceView* null_srv[2]{nullptr, nullptr};
        context->PSSetShaderResources(0, 2, null_srv);
        context->OMSetRenderTargets(1, &backbuffer_rtv, nullptr);
    }
    bool viewmodel_visible = true;
    int msaa_request = 2;
    bool vsync = false;
    bool vrr = false;
    bool player_contrast = true;
    int low_latency = 1;
    bool tearing_supported = false; // flip model + ALLOW_TEARING: uncapped, lowest latency
    float render_scale = 1.0f;
    float lod_bias = -0.25f;
    float exposure = 2.3f;
    VideoQuality video{};
    uint32_t sample_count = 1;
    uint32_t scene_w = 1;
    uint32_t scene_h = 1;
    uint32_t shadow_quality = 2;
    uint32_t shadow_size = 2048;
    uint32_t width = 0;
    uint32_t height = 0;
    bool imgui_context_created = false;
    bool imgui_sdl_initialized = false;
    bool imgui_dx11_initialized = false;
    bool imgui_frame_active = false;
    std::vector<ID3D11ShaderResourceView*> ui_textures;
    std::string device_name;
    std::string gpu_name;

    void destroy_mesh(GpuMesh& mesh) {
        release(mesh.vertex_buffer);
        release(mesh.index_buffer);
        mesh.index_count = 0;
        mesh.vertex_count = 0;
    }

    void destroy_chunks() {
        for (GpuMesh& mesh : world_chunk_meshes) {
            destroy_mesh(mesh);
        }
        world_chunk_meshes.clear();
        world_chunk_bounds.clear();
        shadow_dirty = true;
        use_world_chunks = false;
    }

    bool create_mesh(const RenderMesh& source, GpuMesh& output, std::string& error) {
        destroy_mesh(output);
        if (source.vertices.empty() || source.indices.empty()) {
            error = "mesh is empty";
            return false;
        }
        std::vector<GpuVertex> vertices;
        vertices.reserve(source.vertices.size());
        for (const RenderVertex& vertex : source.vertices) {
            GpuVertex gpu;
            gpu.position = {vertex.position.x, vertex.position.y, vertex.position.z};
            gpu.normal = {vertex.normal.x, vertex.normal.y, vertex.normal.z};
            gpu.color = {vertex.color.x, vertex.color.y, vertex.color.z};
            gpu.uv = {vertex.u, vertex.v};
            gpu.material = vertex.material;
            gpu.lightmap = {vertex.lightmap_u, vertex.lightmap_v};
            vertices.push_back(gpu);
        }
        return create_mesh_raw(vertices, source.indices, output, error);
    }

    bool create_skinned_mesh(const RenderSkinnedModel& source, GpuMesh& output,
                             std::string& error) {
        destroy_mesh(output);
        if (source.vertices.empty() || source.indices.empty()) {
            error = "skinned mesh is empty";
            return false;
        }
        std::vector<GpuVertex> vertices;
        vertices.reserve(source.vertices.size());
        for (const RenderSkinnedVertex& vertex : source.vertices) {
            GpuVertex gpu;
            gpu.position = {vertex.position.x, vertex.position.y, vertex.position.z};
            gpu.normal = {vertex.normal.x, vertex.normal.y, vertex.normal.z};
            gpu.color = {vertex.color.x, vertex.color.y, vertex.color.z};
            gpu.uv = {vertex.u, vertex.v};
            gpu.material = vertex.material;
            gpu.bone_weights = {vertex.weights[0], vertex.weights[1], vertex.weights[2],
                                vertex.weights[3]};
            gpu.bone_indices = {
                static_cast<float>(vertex.joints[0]), static_cast<float>(vertex.joints[1]),
                static_cast<float>(vertex.joints[2]), static_cast<float>(vertex.joints[3])};
            vertices.push_back(gpu);
        }
        return create_mesh_raw(vertices, source.indices, output, error);
    }

    bool create_mesh_raw(const std::vector<GpuVertex>& vertices,
                         const std::vector<uint32_t>& indices, GpuMesh& output,
                         std::string& error) {
        D3D11_BUFFER_DESC vertex_desc{};
        vertex_desc.ByteWidth = static_cast<UINT>(vertices.size() * sizeof(GpuVertex));
        vertex_desc.Usage = D3D11_USAGE_IMMUTABLE;
        vertex_desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA vertex_data{};
        vertex_data.pSysMem = vertices.data();
        if (FAILED(device->CreateBuffer(&vertex_desc, &vertex_data, &output.vertex_buffer))) {
            error = "CreateBuffer(vertex) failed";
            return false;
        }
        D3D11_BUFFER_DESC index_desc{};
        index_desc.ByteWidth = static_cast<UINT>(indices.size() * sizeof(uint32_t));
        index_desc.Usage = D3D11_USAGE_IMMUTABLE;
        index_desc.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA index_data{};
        index_data.pSysMem = indices.data();
        if (FAILED(device->CreateBuffer(&index_desc, &index_data, &output.index_buffer))) {
            error = "CreateBuffer(index) failed";
            destroy_mesh(output);
            return false;
        }
        output.index_count = static_cast<uint32_t>(indices.size());
        output.vertex_count = static_cast<uint32_t>(vertices.size());
        return true;
    }

    bool create_shadow_resources(std::string& error) {
        shadow_dirty = true;
        release(shadow_srv);
        release(shadow_dsv);
        release(shadow_texture);
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = shadow_size;
        desc.Height = shadow_size;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R32_TYPELESS;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, &shadow_texture))) {
            error = "shadow texture creation failed";
            return false;
        }
        D3D11_DEPTH_STENCIL_VIEW_DESC dsv{};
        dsv.Format = DXGI_FORMAT_D32_FLOAT;
        dsv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        if (FAILED(device->CreateDepthStencilView(shadow_texture, &dsv, &shadow_dsv))) {
            error = "shadow DSV creation failed";
            return false;
        }
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_R32_FLOAT;
        srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srv.Texture2D.MipLevels = 1;
        if (FAILED(device->CreateShaderResourceView(shadow_texture, &srv, &shadow_srv))) {
            error = "shadow SRV creation failed";
            return false;
        }
        return true;
    }

    bool create_material_texture(std::string& error) {
        return create_layer_array(LayerMap::color, material_texture, material_srv, error) &&
               create_layer_array(LayerMap::normal, normal_texture, normal_srv, error) &&
               create_layer_array(LayerMap::orm, orm_texture, orm_srv, error);
    }

    // One texture-array layer per material. Normal maps load from "<name>_normal.*" and
    // default to flat (DirectX convention: green = +V).
    enum class LayerMap { color, normal, orm };

    bool create_layer_array(LayerMap kind, ID3D11Texture2D*& array_texture,
                            ID3D11ShaderResourceView*& array_srv, std::string& error) {
        release(array_srv);
        release(array_texture);
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = kMaterialTextureSize;
        desc.Height = kMaterialTextureSize;
        desc.MipLevels = kMaterialMipLevels;
        const uint32_t layer_count = static_cast<uint32_t>(material_layer_names().size());
        desc.ArraySize = layer_count;
        const bool compress = kind != LayerMap::orm;
        const BcKind bc_kind = kind == LayerMap::normal ? BcKind::bc5 : BcKind::bc7;
        desc.Format = kind == LayerMap::color    ? DXGI_FORMAT_BC7_UNORM_SRGB
                      : kind == LayerMap::normal ? DXGI_FORMAT_BC5_UNORM
                                                 : DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        std::vector<std::vector<uint8_t>> images(layer_count);
        std::vector<std::vector<uint8_t>> mips(static_cast<std::size_t>(layer_count) *
                                               kMaterialMipLevels);
        std::vector<D3D11_SUBRESOURCE_DATA> data(mips.size());
        for (uint32_t layer = 0; layer < layer_count; ++layer) {
            std::string path{"assets/materials/"};
            path += material_layer_names()[layer];
            if (kind == LayerMap::normal) {
                path += "_normal";
            } else if (kind == LayerMap::orm) {
                path += "_orm";
            }
            bool loaded = false;
            for (const char* extension : {".png", ".jpg", ".jpeg", ".tga"}) {
                if (load_material_image(path + extension, kMaterialTextureSize, images[layer])) {
                    loaded = true;
                    break;
                }
            }
            if (!loaded && kind != LayerMap::color) {
                // Flat normal, or ORM "no occlusion, rough dielectric" (the pre-PBR look).
                const std::array<uint8_t, 4> flat = kind == LayerMap::normal
                                                        ? std::array<uint8_t, 4>{128, 128, 255, 255}
                                                        : std::array<uint8_t, 4>{255, 204, 0, 255};
                images[layer].resize(kMaterialTextureSize * kMaterialTextureSize * 4);
                for (std::size_t i = 0; i < images[layer].size(); i += 4) {
                    std::copy(flat.begin(), flat.end(),
                              images[layer].begin() + static_cast<std::ptrdiff_t>(i));
                }
            } else if (!loaded) {
                images[layer].resize(kMaterialTextureSize * kMaterialTextureSize * 4);
                const auto tint = material_tint(layer);
                for (uint32_t y = 0; y < kMaterialTextureSize; ++y) {
                    for (uint32_t x = 0; x < kMaterialTextureSize; ++x) {
                        const uint32_t noise = (x * 13u + y * 7u + layer * 31u) & 31u;
                        const std::size_t index =
                            (static_cast<std::size_t>(y) * kMaterialTextureSize + x) * 4;
                        images[layer][index] =
                            static_cast<uint8_t>(std::min(255u, tint[0] + noise));
                        images[layer][index + 1] =
                            static_cast<uint8_t>(std::min(255u, tint[1] + noise / 2u));
                        images[layer][index + 2] =
                            static_cast<uint8_t>(std::min(255u, tint[2] + noise / 3u));
                        images[layer][index + 3] = 255;
                    }
                }
            }
            // Colour is BC7 sRGB and normals are BC5 when an .osbc is present.
            // Otherwise the PNG (or the flat fallback) is encoded on load. ORM stays
            // linear RGBA: it is not a colour map.
            std::vector<std::vector<uint8_t>> compressed_mips;
            if (compress) {
                if (!read_osbc_mips(path + ".osbc", bc_kind, kMaterialTextureSize,
                                    kMaterialMipLevels, compressed_mips)) {
                    const std::vector<uint8_t> encoded = encode_osbc(
                        bc_kind, images[layer].data(), kMaterialTextureSize, kMaterialMipLevels);
                    OsbcView view;
                    if (!parse_osbc(encoded.data(), encoded.size(), bc_kind, kMaterialTextureSize,
                                    kMaterialMipLevels, view)) {
                        error = "material block encode failed";
                        return false;
                    }
                    copy_osbc_mips(view, kMaterialTextureSize, kMaterialMipLevels, compressed_mips);
                }
            }
            uint32_t mip_size = kMaterialTextureSize;
            for (uint32_t mip = 0; mip < kMaterialMipLevels; ++mip) {
                std::vector<uint8_t>& level = mips[layer * kMaterialMipLevels + mip];
                if (compress) {
                    level = std::move(compressed_mips[mip]);
                } else if (mip == 0) {
                    level = images[layer];
                } else {
                    const std::vector<uint8_t>& parent = mips[layer * kMaterialMipLevels + mip - 1];
                    const uint32_t parent_size = mip_size * 2;
                    level.resize(static_cast<std::size_t>(mip_size) * mip_size * 4);
                    for (uint32_t y = 0; y < mip_size; ++y) {
                        for (uint32_t x = 0; x < mip_size; ++x) {
                            for (uint32_t c = 0; c < 4; ++c) {
                                const auto at = [&](uint32_t px, uint32_t py) {
                                    return static_cast<uint32_t>(
                                        parent[(static_cast<std::size_t>(py) * parent_size + px) *
                                                   4 +
                                               c]);
                                };
                                level[(static_cast<std::size_t>(y) * mip_size + x) * 4 + c] =
                                    static_cast<uint8_t>((at(x * 2, y * 2) + at(x * 2 + 1, y * 2) +
                                                          at(x * 2, y * 2 + 1) +
                                                          at(x * 2 + 1, y * 2 + 1)) /
                                                         4);
                            }
                        }
                    }
                }
                D3D11_SUBRESOURCE_DATA& sub = data[layer * kMaterialMipLevels + mip];
                sub.pSysMem = level.data();
                if (compress) {
                    sub.SysMemPitch = bc_level_bytes(mip_size, 1u);
                    sub.SysMemSlicePitch = bc_level_bytes(mip_size, mip_size);
                } else {
                    sub.SysMemPitch = mip_size * 4;
                    sub.SysMemSlicePitch = mip_size * mip_size * 4;
                }
                mip_size = std::max(1u, mip_size / 2);
            }
        }
        if (FAILED(device->CreateTexture2D(&desc, data.data(), &array_texture))) {
            error = "material texture array creation failed";
            return false;
        }
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = desc.Format;
        srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        srv.Texture2DArray.MipLevels = kMaterialMipLevels;
        srv.Texture2DArray.ArraySize = layer_count;
        if (FAILED(device->CreateShaderResourceView(array_texture, &srv, &array_srv))) {
            error = "material SRV creation failed";
            return false;
        }
        return true;
    }

    // --- 1024 px hero material layers ------------------------------------------------
    // The world arrays stay at 512 px. A layer listed in assets/materials/hero_layers.txt is
    // uploaded a second time at 1024 px when its source is at least 1024 px on both axes, and a
    // per-layer slice buffer tells MeshPS which array to sample. See AGENTS.md.

    static std::uint32_t material_source_size(const std::string& base) {
        for (const char* extension : {".png", ".jpg", ".jpeg", ".tga"}) {
            int width = 0;
            int height = 0;
            int channels = 0;
            if (stbi_info((base + extension).c_str(), &width, &height, &channels) && width > 0 &&
                height > 0) {
                return static_cast<std::uint32_t>(std::min(width, height));
            }
        }
        return 0;
    }

    void scan_hero_sources() {
        hero_sources.clear();
        const std::vector<std::string>& names = material_layer_names();
        hero_sources.reserve(names.size());
        for (std::size_t i = 0; i < names.size(); ++i) {
            HeroSourceInfo info;
            info.layer = static_cast<int>(i);
            info.name = names[i];
            const std::string base = "assets/materials/" + names[i];
            info.colour_size = material_source_size(base);
            info.normal_size = material_source_size(base + "_normal");
            hero_sources.push_back(std::move(info));
        }
    }

    [[nodiscard]] std::vector<std::string> read_hero_manifest() const {
        std::ifstream in("assets/materials/hero_layers.txt");
        if (!in) {
            return {};
        }
        const std::string text{std::istreambuf_iterator<char>(in), {}};
        return parse_hero_manifest(text);
    }

    void release_hero_resources() {
        release(hero_material_srv);
        release(hero_material_texture);
        release(hero_normal_srv);
        release(hero_normal_texture);
        release(hero_colour_slice_srv);
        release(hero_colour_slice_buffer);
        release(hero_normal_slice_srv);
        release(hero_normal_slice_buffer);
    }

    bool create_hero_slice_buffer(const std::vector<int>& layers, bool normal_map,
                                  ID3D11Buffer** buffer, ID3D11ShaderResourceView** srv,
                                  std::string& error) {
        std::array<std::uint32_t, kMaxMaterialLayers> mapping{};
        for (std::size_t slice = 0; slice < layers.size(); ++slice) {
            const int layer = layers[slice];
            if (layer >= 0 && static_cast<std::size_t>(layer) < mapping.size()) {
                mapping[static_cast<std::size_t>(layer)] = static_cast<std::uint32_t>(slice) + 1u;
            }
        }
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = static_cast<UINT>(mapping.size() * sizeof(std::uint32_t));
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        desc.StructureByteStride = sizeof(std::uint32_t);
        D3D11_SUBRESOURCE_DATA data{};
        data.pSysMem = mapping.data();
        if (FAILED(device->CreateBuffer(&desc, &data, buffer))) {
            error = normal_map ? "hero normal slice buffer creation failed"
                               : "hero colour slice buffer creation failed";
            return false;
        }
        D3D11_SHADER_RESOURCE_VIEW_DESC view{};
        // Structured buffers require an UNKNOWN SRV format; the element size comes from
        // the buffer's StructureByteStride. R32_UINT is for typed buffers only.
        view.Format = DXGI_FORMAT_UNKNOWN;
        view.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
        view.Buffer.NumElements = static_cast<UINT>(mapping.size());
        if (FAILED(device->CreateShaderResourceView(*buffer, &view, srv))) {
            error = normal_map ? "hero normal slice SRV creation failed"
                               : "hero colour slice SRV creation failed";
            return false;
        }
        return true;
    }

    bool create_hero_array(const std::vector<int>& layers, bool normal_map,
                           ID3D11Texture2D** texture, ID3D11ShaderResourceView** srv,
                           std::string& error) {
        const std::uint32_t layer_count = static_cast<std::uint32_t>(layers.size());
        const BcKind kind = normal_map ? BcKind::bc5 : BcKind::bc7;
        std::vector<std::vector<uint8_t>> mips(static_cast<std::size_t>(layer_count) *
                                               kHeroMipLevels);
        std::vector<D3D11_SUBRESOURCE_DATA> data(mips.size());
        std::vector<uint8_t> image;
        for (std::uint32_t layer = 0; layer < layer_count; ++layer) {
            const int index = layers[layer];
            const std::string& name = material_layer_names()[static_cast<std::size_t>(index)];
            std::string path = "assets/materials/" + name;
            if (normal_map) {
                path += "_normal";
            }
            bool loaded = false;
            for (const char* extension : {".png", ".jpg", ".jpeg", ".tga"}) {
                if (load_material_image(path + extension, kHeroTextureSize, image)) {
                    loaded = true;
                    break;
                }
            }
            if (!loaded) {
                error = "hero source image missing: " + path;
                return false;
            }
            std::vector<std::vector<uint8_t>> compressed;
            if (!read_osbc_mips(path + "_hero.osbc", kind, kHeroTextureSize, kHeroMipLevels,
                                compressed)) {
                const double start = now_seconds();
                const std::vector<uint8_t> encoded =
                    encode_osbc(kind, image.data(), kHeroTextureSize, kHeroMipLevels);
                OsbcView view;
                if (!parse_osbc(encoded.data(), encoded.size(), kind, kHeroTextureSize,
                                kHeroMipLevels, view)) {
                    error = "hero block encode failed: " + path;
                    return false;
                }
                copy_osbc_mips(view, kHeroTextureSize, kHeroMipLevels, compressed);
                log::info("hero '{}'{} encoded in {:.0f} ms (no {}_hero.osbc cache)", name,
                          normal_map ? " normal" : "", (now_seconds() - start) * 1000.0, path);
            }
            std::uint32_t side = kHeroTextureSize;
            for (std::uint32_t mip = 0; mip < kHeroMipLevels; ++mip) {
                std::vector<uint8_t>& level =
                    mips[static_cast<std::size_t>(layer) * kHeroMipLevels + mip];
                level = std::move(compressed[mip]);
                D3D11_SUBRESOURCE_DATA& sub =
                    data[static_cast<std::size_t>(layer) * kHeroMipLevels + mip];
                sub.pSysMem = level.data();
                sub.SysMemPitch = bc_level_bytes(side, 1u);
                sub.SysMemSlicePitch = bc_level_bytes(side, side);
                side = std::max(1u, side / 2u);
            }
        }
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = kHeroTextureSize;
        desc.Height = kHeroTextureSize;
        desc.MipLevels = kHeroMipLevels;
        desc.ArraySize = layer_count;
        desc.Format = normal_map ? DXGI_FORMAT_BC5_UNORM : DXGI_FORMAT_BC7_UNORM_SRGB;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&desc, data.data(), texture))) {
            error = normal_map ? "hero normal array creation failed"
                               : "hero colour array creation failed";
            return false;
        }
        D3D11_SHADER_RESOURCE_VIEW_DESC view{};
        view.Format = desc.Format;
        view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        view.Texture2DArray.MipLevels = kHeroMipLevels;
        view.Texture2DArray.ArraySize = layer_count;
        if (FAILED(device->CreateShaderResourceView(*texture, &view, srv))) {
            error =
                normal_map ? "hero normal SRV creation failed" : "hero colour SRV creation failed";
            return false;
        }
        return true;
    }

    bool rebuild_hero_layers(std::string& error) {
        release_hero_resources();
        hero_plan = HeroLayerPlan{};
        if (hero_enabled) {
            hero_plan = plan_hero_layers(hero_sources, read_hero_manifest(), hero_budget_bytes);
        }
        for (const std::string& warning : hero_plan.warnings) {
            log::warn("hero textures: {}", warning);
        }
        if (!hero_plan.colour_layers.empty() &&
            !create_hero_array(hero_plan.colour_layers, false, &hero_material_texture,
                               &hero_material_srv, error)) {
            hero_plan = HeroLayerPlan{};
            return false;
        }
        if (!hero_plan.normal_layers.empty() &&
            !create_hero_array(hero_plan.normal_layers, true, &hero_normal_texture,
                               &hero_normal_srv, error)) {
            hero_plan = HeroLayerPlan{};
            return false;
        }
        if (!create_hero_slice_buffer(hero_plan.colour_layers, false, &hero_colour_slice_buffer,
                                      &hero_colour_slice_srv, error) ||
            !create_hero_slice_buffer(hero_plan.normal_layers, true, &hero_normal_slice_buffer,
                                      &hero_normal_slice_srv, error)) {
            hero_plan = HeroLayerPlan{};
            return false;
        }
        if (!hero_plan.empty()) {
            log::info("hero textures: {} colour, {} normal layers, {} of {}",
                      hero_plan.colour_layers.size(), hero_plan.normal_layers.size(),
                      format_mib(hero_plan.bytes), format_mib(hero_budget_bytes));
        } else {
            log::info("hero textures: off (512 px world path only)");
        }
        return true;
    }

    void set_hero_textures(bool enabled, int budget_mb) {
        const std::uint64_t budget =
            budget_mb < 0
                ? hero_budget_bytes
                : static_cast<std::uint64_t>(std::min(budget_mb, 512)) * 1024ull * 1024ull;
        if (enabled == hero_enabled && budget == hero_budget_bytes) {
            return;
        }
        hero_enabled = enabled;
        hero_budget_bytes = budget;
        hero_dirty = true;
    }

    void bind_hero_resources() {
        ID3D11ShaderResourceView* views[4]{
            hero_material_srv != nullptr ? hero_material_srv : material_srv,
            hero_normal_srv != nullptr ? hero_normal_srv : normal_srv,
            hero_colour_slice_srv,
            hero_normal_slice_srv,
        };
        context->PSSetShaderResources(6, 4, views);
    }

    [[nodiscard]] std::string material_table() const {
        std::array<int, kMaxMaterialLayers> colour_slice{};
        std::array<int, kMaxMaterialLayers> normal_slice{};
        colour_slice.fill(-1);
        normal_slice.fill(-1);
        for (std::size_t slice = 0; slice < hero_plan.colour_layers.size(); ++slice) {
            const int layer = hero_plan.colour_layers[slice];
            if (layer >= 0 && static_cast<std::size_t>(layer) < colour_slice.size()) {
                colour_slice[static_cast<std::size_t>(layer)] = static_cast<int>(slice);
            }
        }
        for (std::size_t slice = 0; slice < hero_plan.normal_layers.size(); ++slice) {
            const int layer = hero_plan.normal_layers[slice];
            if (layer >= 0 && static_cast<std::size_t>(layer) < normal_slice.size()) {
                normal_slice[static_cast<std::size_t>(layer)] = static_cast<int>(slice);
            }
        }
        std::string text = "material layers (512 world path, 1024 hero)\n";
        text += std::format("  {:>3}  {:<20} {:>9} {:>9} {:>7} {:>7}\n", "idx", "name", "colour",
                            "normal", "hero c", "hero n");
        std::uint64_t total = 0;
        for (std::size_t i = 0; i < material_layer_names().size(); ++i) {
            std::uint32_t colour = 0;
            std::uint32_t normal = 0;
            if (i < hero_sources.size()) {
                colour = hero_sources[i].colour_size;
                normal = hero_sources[i].normal_size;
            }
            const bool hero_c = colour_slice[i] >= 0;
            const bool hero_n = normal_slice[i] >= 0;
            // Per layer: BC7 colour + BC5 normal + RGBA8 ORM at 512, plus any hero chain.
            std::uint64_t bytes = 2ull * bc_chain_bytes(kMaterialTextureSize, kMaterialMipLevels) +
                                  rgba_chain_bytes(kMaterialTextureSize, kMaterialMipLevels);
            bytes += static_cast<std::uint64_t>(hero_c) * kHeroArrayBytes;
            bytes += static_cast<std::uint64_t>(hero_n) * kHeroArrayBytes;
            total += bytes;
            text += std::format("  {:>3}  {:<20} {:>9} {:>9} {:>7} {:>7}\n", static_cast<int>(i),
                                material_layer_names()[i],
                                colour == 0 ? "flat" : std::to_string(colour) + "px",
                                normal == 0 ? "flat" : std::to_string(normal) + "px",
                                hero_c ? "yes" : "-", hero_n ? "yes" : "-");
        }
        text += std::format("  materials: {} layers, {}\n", material_layer_names().size(),
                            format_mib(total));
        return text;
    }

    bool create_constant_buffer(const void* initial, UINT size, ID3D11Buffer** buffer) {
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = size;
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        D3D11_SUBRESOURCE_DATA data{};
        data.pSysMem = initial;
        return SUCCEEDED(device->CreateBuffer(&desc, initial != nullptr ? &data : nullptr, buffer));
    }

    bool create_pipeline(std::string& error) {
        constexpr const char* shader_name = "d3d11_mesh.hlsl";
        ID3DBlob* mesh_vs_blob = nullptr;
        ID3DBlob* skinned_vs_blob = nullptr;
        ID3DBlob* shadow_vs_blob = nullptr;
        ID3DBlob* shadow_ps_blob = nullptr;
        ID3DBlob* mesh_ps_blob = nullptr;
        ID3DBlob* sky_vs_blob = nullptr;
        ID3DBlob* sky_ps_blob = nullptr;
        ID3DBlob* upscale_ps_blob = nullptr;
        ID3DBlob* tonemap_ps_blob = nullptr;
        if (!compile_shader(shader_name, "MeshVS", "vs_5_0", &mesh_vs_blob, error) ||
            !compile_shader(shader_name, "SkinnedVS", "vs_5_0", &skinned_vs_blob, error) ||
            !compile_shader(shader_name, "ShadowVS", "vs_5_0", &shadow_vs_blob, error) ||
            !compile_shader(shader_name, "ShadowPS", "ps_5_0", &shadow_ps_blob, error) ||
            !compile_shader(shader_name, "MeshPS", "ps_5_0", &mesh_ps_blob, error) ||
            !compile_shader(shader_name, "SkyVS", "vs_5_0", &sky_vs_blob, error) ||
            !compile_shader(shader_name, "SkyPS", "ps_5_0", &sky_ps_blob, error) ||
            !compile_shader(shader_name, "UpscalePS", "ps_5_0", &upscale_ps_blob, error) ||
            !compile_shader(shader_name, "TonemapPS", "ps_5_0", &tonemap_ps_blob, error)) {
            for (ID3DBlob* blob : {mesh_vs_blob, skinned_vs_blob, shadow_vs_blob, shadow_ps_blob,
                                   mesh_ps_blob, sky_vs_blob, sky_ps_blob, upscale_ps_blob,
                                   tonemap_ps_blob}) {
                release(blob);
            }
            return false;
        }
        const auto create_vs = [&](ID3DBlob* blob, ID3D11VertexShader** shader) {
            return SUCCEEDED(device->CreateVertexShader(blob->GetBufferPointer(),
                                                        blob->GetBufferSize(), nullptr, shader));
        };
        const auto create_ps = [&](ID3DBlob* blob, ID3D11PixelShader** shader) {
            return SUCCEEDED(device->CreatePixelShader(blob->GetBufferPointer(),
                                                       blob->GetBufferSize(), nullptr, shader));
        };
        const bool ok =
            create_vs(mesh_vs_blob, &mesh_vs) && create_vs(skinned_vs_blob, &skinned_vs) &&
            create_vs(shadow_vs_blob, &shadow_vs) && create_ps(shadow_ps_blob, &shadow_ps) &&
            create_ps(mesh_ps_blob, &mesh_ps) && create_vs(sky_vs_blob, &sky_vs) &&
            create_ps(sky_ps_blob, &sky_ps) && create_ps(upscale_ps_blob, &upscale_ps) &&
            create_ps(tonemap_ps_blob, &tonemap_ps);

        const std::array<D3D11_INPUT_ELEMENT_DESC, 8> mesh_elements{{
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(GpuVertex, position),
             D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(GpuVertex, normal),
             D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(GpuVertex, color),
             D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(GpuVertex, uv),
             D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 1, DXGI_FORMAT_R32_FLOAT, 0, offsetof(GpuVertex, material),
             D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(GpuVertex, lightmap),
             D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"BLENDWEIGHT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(GpuVertex, bone_weights),
             D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"BLENDINDICES", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0,
             offsetof(GpuVertex, bone_indices), D3D11_INPUT_PER_VERTEX_DATA, 0},
        }};
        if (ok &&
            (FAILED(device->CreateInputLayout(mesh_elements.data(), 8,
                                              mesh_vs_blob->GetBufferPointer(),
                                              mesh_vs_blob->GetBufferSize(), &mesh_layout)) ||
             FAILED(device->CreateInputLayout(mesh_elements.data(), 8,
                                              skinned_vs_blob->GetBufferPointer(),
                                              skinned_vs_blob->GetBufferSize(), &skinned_layout)) ||
             FAILED(device->CreateInputLayout(mesh_elements.data(), 8,
                                              shadow_vs_blob->GetBufferPointer(),
                                              shadow_vs_blob->GetBufferSize(), &shadow_layout)))) {
            error = "CreateInputLayout failed";
            release(mesh_vs_blob);
            release(skinned_vs_blob);
            release(shadow_vs_blob);
            release(shadow_ps_blob);
            release(mesh_ps_blob);
            release(sky_vs_blob);
            release(sky_ps_blob);
            release(upscale_ps_blob);
            release(tonemap_ps_blob);
            return false;
        }
        release(mesh_vs_blob);
        release(skinned_vs_blob);
        release(shadow_vs_blob);
        release(shadow_ps_blob);
        release(mesh_ps_blob);
        release(sky_vs_blob);
        release(sky_ps_blob);
        release(upscale_ps_blob);
        release(tonemap_ps_blob);
        return ok;
    }

    bool create_states(std::string& error) {
        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode = D3D11_FILL_SOLID;
        raster.CullMode = D3D11_CULL_NONE;
        raster.DepthClipEnable = TRUE;
        if (FAILED(device->CreateRasterizerState(&raster, &rasterizer))) {
            error = "CreateRasterizerState failed";
            return false;
        }
        // Shadow casters get a slope-scaled depth bias so lit surfaces don't shadow themselves.
        D3D11_RASTERIZER_DESC shadow_raster = raster;
        shadow_raster.DepthBias = 1500;
        shadow_raster.SlopeScaledDepthBias = 2.0f;
        shadow_raster.DepthBiasClamp = 0.005f;
        if (FAILED(device->CreateRasterizerState(&shadow_raster, &shadow_rasterizer))) {
            error = "CreateRasterizerState (shadow) failed";
            return false;
        }
        D3D11_DEPTH_STENCIL_DESC depth{};
        depth.DepthEnable = TRUE;
        depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        depth.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        if (FAILED(device->CreateDepthStencilState(&depth, &depth_write))) {
            error = "CreateDepthStencilState failed";
            return false;
        }
        depth.DepthEnable = FALSE;
        depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        if (FAILED(device->CreateDepthStencilState(&depth, &depth_disabled))) {
            error = "CreateDepthStencilState failed";
            return false;
        }
        D3D11_SAMPLER_DESC comparison{};
        comparison.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        comparison.AddressU = comparison.AddressV = comparison.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        comparison.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
        comparison.MaxAnisotropy = 1;
        if (FAILED(device->CreateSamplerState(&comparison, &shadow_sampler))) {
            error = "Shadow comparison sampler creation failed";
            return false;
        }
        return create_material_sampler(error);
    }

    // Default 8x anisotropic (16x measured ~0.2 ms dearer for no visible gain).
    int texture_filtering = 4;
    bool create_material_sampler(std::string& error) {
        shadow_dirty = true;
        release(material_sampler);
        D3D11_SAMPLER_DESC sampler{};
        sampler.Filter = texture_filtering == 0   ? D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT
                         : texture_filtering == 1 ? D3D11_FILTER_MIN_MAG_MIP_LINEAR
                                                  : D3D11_FILTER_ANISOTROPIC;
        sampler.MaxAnisotropy =
            texture_filtering >= 2 ? (1u << static_cast<uint32_t>(texture_filtering - 1)) : 1u;
        sampler.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
        sampler.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
        sampler.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sampler.MipLODBias = lod_bias;
        sampler.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(device->CreateSamplerState(&sampler, &material_sampler))) {
            error = "CreateSamplerState failed";
            return false;
        }
        if (linear_sampler == nullptr) {
            D3D11_SAMPLER_DESC linear = sampler;
            linear.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
            linear.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
            linear.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
            linear.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
            linear.MipLODBias = 0.0f;
            linear.MaxAnisotropy = 1;
            if (FAILED(device->CreateSamplerState(&linear, &linear_sampler))) {
                error = "CreateSamplerState (upscale) failed";
                return false;
            }
        }
        return true;
    }

    void set_world_lights(std::span<const RenderLight> lights) {
        if (world_light_buffer == nullptr) {
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth = static_cast<UINT>(kMaxWorldLights * sizeof(GpuLight));
            desc.Usage = D3D11_USAGE_DEFAULT;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
            desc.StructureByteStride = sizeof(GpuLight);
            D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.Format = DXGI_FORMAT_UNKNOWN;
            srv.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
            srv.Buffer.NumElements = static_cast<UINT>(kMaxWorldLights);
            if (FAILED(device->CreateBuffer(&desc, nullptr, &world_light_buffer)) ||
                FAILED(
                    device->CreateShaderResourceView(world_light_buffer, &srv, &world_light_srv))) {
                log::error("World light buffer creation failed");
                release(world_light_srv);
                release(world_light_buffer);
                return;
            }
        }
        std::array<GpuLight, kMaxWorldLights> gpu{};
        world_light_count = static_cast<uint32_t>(std::min(lights.size(), kMaxWorldLights));
        for (uint32_t i = 0; i < world_light_count; ++i) {
            const RenderLight& light = lights[i];
            glm::vec3 aim{light.direction.x, light.direction.y, light.direction.z};
            aim = glm::length(aim) < 1.0e-4f ? glm::vec3{0.0f, 0.0f, -1.0f} : glm::normalize(aim);
            const float cos_outer = std::cos(glm::radians(light.cone_degrees));
            const float cos_inner = std::cos(glm::radians(light.cone_degrees * 0.8f));
            gpu[i].position_radius = {light.position.x, light.position.y, light.position.z,
                                      light.radius};
            gpu[i].color_intensity = {light.color.x, light.color.y, light.color.z, light.intensity};
            gpu[i].direction_cone = {aim.x, aim.y, aim.z, cos_outer};
            gpu[i].flags = {light.dynamic ? 1.0f : 0.0f, light.spot ? 1.0f : 0.0f, cos_inner, 0.0f};
        }
        context->UpdateSubresource(world_light_buffer, 0, nullptr, gpu.data(), 0, 0);
    }

    void set_world_lightmap(uint32_t atlas_width, uint32_t atlas_height,
                            std::span<const uint8_t> rgb) {
        release(lightmap_srv);
        release(lightmap_texture);
        const std::size_t texels = static_cast<std::size_t>(atlas_width) * atlas_height;
        if (texels == 0 || rgb.size() != texels * 3) {
            return;
        }
        std::vector<uint8_t> rgba(texels * 4, 255);
        for (std::size_t i = 0; i < texels; ++i) {
            rgba[i * 4 + 0] = rgb[i * 3 + 0];
            rgba[i * 4 + 1] = rgb[i * 3 + 1];
            rgba[i * 4 + 2] = rgb[i * 3 + 2];
        }
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = atlas_width;
        desc.Height = atlas_height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{};
        data.pSysMem = rgba.data();
        data.SysMemPitch = atlas_width * 4;
        if (FAILED(device->CreateTexture2D(&desc, &data, &lightmap_texture)) ||
            FAILED(device->CreateShaderResourceView(lightmap_texture, nullptr, &lightmap_srv))) {
            log::error("World lightmap upload failed");
            release(lightmap_srv);
            release(lightmap_texture);
        }
    }

    bool create_bone_buffer(std::string& error) {
        release(bone_srv);
        release(bone_buffer);
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = kMaxSkinnedPlayers * kMaxSkinJoints * sizeof(glm::mat4);
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        desc.StructureByteStride = sizeof(glm::mat4);
        if (FAILED(device->CreateBuffer(&desc, nullptr, &bone_buffer))) {
            error = "bone buffer creation failed";
            return false;
        }
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_UNKNOWN;
        srv.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
        srv.Buffer.FirstElement = 0;
        srv.Buffer.NumElements = kMaxSkinnedPlayers * kMaxSkinJoints;
        if (FAILED(device->CreateShaderResourceView(bone_buffer, &srv, &bone_srv))) {
            error = "bone SRV creation failed";
            return false;
        }
        return true;
    }

    static TextureFormatClass texture_format_class(DXGI_FORMAT format) {
        switch (format) {
        case DXGI_FORMAT_BC7_UNORM:
        case DXGI_FORMAT_BC7_UNORM_SRGB:
            return TextureFormatClass::bc7;
        case DXGI_FORMAT_BC5_UNORM:
            return TextureFormatClass::bc5;
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
            return TextureFormatClass::rgba16f;
        case DXGI_FORMAT_R32_TYPELESS:
        case DXGI_FORMAT_D32_FLOAT:
            return TextureFormatClass::depth32;
        default:
            return TextureFormatClass::rgba8;
        }
    }

    // Reads the real allocation back from the resource so the report cannot drift from what
    // CreateTexture2D actually committed.
    static void collect_texture(ID3D11Texture2D* texture, std::string_view name,
                                std::vector<TextureAllocation>& out) {
        if (texture == nullptr) {
            return;
        }
        D3D11_TEXTURE2D_DESC desc{};
        texture->GetDesc(&desc);
        TextureAllocation item;
        item.name = std::string{name};
        item.format = texture_format_class(desc.Format);
        item.width = desc.Width;
        item.height = desc.Height;
        item.mips = desc.MipLevels;
        item.layers = desc.ArraySize;
        item.samples = desc.SampleDesc.Count;
        out.push_back(std::move(item));
    }

    [[nodiscard]] std::vector<TextureAllocation> texture_allocations() const {
        std::vector<TextureAllocation> items;
        items.reserve(16);
        collect_texture(backbuffer_texture, "backbuffer", items);
        collect_texture(msaa_texture, "msaa_target", items);
        collect_texture(scene_texture, "scene_target", items);
        collect_texture(depth_texture, "depth_target", items);
        collect_texture(shadow_texture, "shadow_map", items);
        collect_texture(material_texture, "material_colour", items);
        collect_texture(normal_texture, "material_normal", items);
        collect_texture(orm_texture, "material_orm", items);
        collect_texture(hero_material_texture, "hero_colour", items);
        collect_texture(hero_normal_texture, "hero_normal", items);
        collect_texture(blur_copy, "blur_copy", items);
        for (std::size_t i = 0; i < blur_tex.size(); ++i) {
            collect_texture(blur_tex[i], "blur_target" + std::to_string(i), items);
        }
        return items;
    }

    [[nodiscard]] std::uint64_t texture_memory_bytes() const {
        std::uint64_t total = 0;
        for (const TextureAllocation& item : texture_allocations()) {
            total += item.bytes();
        }
        return total;
    }

    [[nodiscard]] std::uint64_t mesh_memory_bytes() const {
        const auto size_of = [](const GpuMesh& mesh) -> std::uint64_t {
            return static_cast<std::uint64_t>(mesh.index_count) * sizeof(std::uint32_t) +
                   static_cast<std::uint64_t>(mesh.vertex_count) * sizeof(GpuVertex);
        };
        std::uint64_t total = size_of(world_mesh) + size_of(effect_mesh) + size_of(viewmodel_mesh) +
                              size_of(viewmodel_skinned_mesh);
        for (const GpuMesh& mesh : world_chunk_meshes) {
            total += size_of(mesh);
        }
        for (const GpuMesh& mesh : skinned_meshes) {
            total += size_of(mesh);
        }
        for (const GpuMesh& mesh : world_weapon_meshes) {
            total += size_of(mesh);
        }
        return total;
    }

    [[nodiscard]] std::uint64_t hero_memory_bytes() const {
        return hero_plan.bytes;
    }

    [[nodiscard]] std::string texture_memory_report() const {
        return ose::texture_memory_report(texture_allocations(), hero_memory_bytes(),
                                          hero_budget_bytes, mesh_memory_bytes());
    }

    bool create_render_targets(std::string& error) {
        release(depth_srv);
        release(depth_dsv);
        release(depth_texture);
        release(msaa_rtv);
        release(msaa_texture);
        release(scene_srv);
        release(scene_rtv);
        release(scene_texture);
        release(backbuffer_rtv);
        release(backbuffer_texture);
        release(capture_staging);
        capture_ready = false;
        if (swapchain == nullptr) {
            return false;
        }
        if (FAILED(swapchain->GetBuffer(0, __uuidof(ID3D11Texture2D),
                                        reinterpret_cast<void**>(&backbuffer_texture)))) {
            error = "GetBuffer failed";
            return false;
        }
        if (FAILED(device->CreateRenderTargetView(backbuffer_texture, nullptr, &backbuffer_rtv))) {
            error = "CreateRenderTargetView failed";
            return false;
        }
        DXGI_SWAP_CHAIN_DESC swap_desc{};
        swapchain->GetDesc(&swap_desc);
        width = swap_desc.BufferDesc.Width;
        height = swap_desc.BufferDesc.Height;
        scene_w =
            std::max(1u, static_cast<uint32_t>(static_cast<float>(width) * render_scale + 0.5f));
        scene_h =
            std::max(1u, static_cast<uint32_t>(static_cast<float>(height) * render_scale + 0.5f));

        sample_count = 1;
        if (msaa_request > 1) {
            UINT levels = 0;
            // The scene target is linear HDR; check support for that format, not the old UNORM.
            if (SUCCEEDED(device->CheckMultisampleQualityLevels(
                    DXGI_FORMAT_R16G16B16A16_FLOAT, static_cast<UINT>(msaa_request), &levels)) &&
                levels > 0) {
                sample_count = static_cast<UINT>(msaa_request);
            }
        }
        if (sample_count > 1) {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = scene_w;
            desc.Height = scene_h;
            desc.MipLevels = 1;
            desc.ArraySize = 1;
            desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            desc.SampleDesc.Count = sample_count;
            desc.Usage = D3D11_USAGE_DEFAULT;
            desc.BindFlags = D3D11_BIND_RENDER_TARGET;
            if (FAILED(device->CreateTexture2D(&desc, nullptr, &msaa_texture)) ||
                FAILED(device->CreateRenderTargetView(msaa_texture, nullptr, &msaa_rtv))) {
                error = "MSAA target creation failed";
                return false;
            }
        }

        // Linear HDR scene target. It is the MSAA resolve destination and the post-process source,
        // so it exists even at native scale with MSAA off.
        D3D11_TEXTURE2D_DESC scene{};
        scene.Width = scene_w;
        scene.Height = scene_h;
        scene.MipLevels = 1;
        scene.ArraySize = 1;
        scene.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        scene.SampleDesc.Count = 1;
        scene.Usage = D3D11_USAGE_DEFAULT;
        scene.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&scene, nullptr, &scene_texture)) ||
            FAILED(device->CreateRenderTargetView(scene_texture, nullptr, &scene_rtv)) ||
            FAILED(device->CreateShaderResourceView(scene_texture, nullptr, &scene_srv))) {
            error = "scene target creation failed";
            return false;
        }

        // Typeless depth so it can be both a depth-stencil view and a shader resource. Screen-space
        // effects (SSAO, volumetric smoke) read it; the DSV must be unbound before sampling.
        D3D11_TEXTURE2D_DESC depth{};
        depth.Width = scene_w;
        depth.Height = scene_h;
        depth.MipLevels = 1;
        depth.ArraySize = 1;
        depth.Format = DXGI_FORMAT_R32_TYPELESS;
        depth.SampleDesc.Count = sample_count;
        depth.Usage = D3D11_USAGE_DEFAULT;
        depth.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&depth, nullptr, &depth_texture))) {
            error = "depth target creation failed";
            return false;
        }
        D3D11_DEPTH_STENCIL_VIEW_DESC dsv{};
        dsv.Format = DXGI_FORMAT_D32_FLOAT;
        dsv.ViewDimension = sample_count > 1 ? D3D11_DSV_DIMENSION_TEXTURE2DMS
                                             : D3D11_DSV_DIMENSION_TEXTURE2D;
        if (FAILED(device->CreateDepthStencilView(depth_texture, &dsv, &depth_dsv))) {
            error = "depth target creation failed";
            return false;
        }
        D3D11_SHADER_RESOURCE_VIEW_DESC dsrv{};
        dsrv.Format = DXGI_FORMAT_R32_FLOAT;
        dsrv.ViewDimension = sample_count > 1 ? D3D11_SRV_DIMENSION_TEXTURE2DMS
                                              : D3D11_SRV_DIMENSION_TEXTURE2D;
        if (sample_count <= 1) {
            dsrv.Texture2D.MostDetailedMip = 0;
            dsrv.Texture2D.MipLevels = 1;
        }
        if (FAILED(device->CreateShaderResourceView(depth_texture, &dsrv, &depth_srv))) {
            error = "depth SRV creation failed";
            return false;
        }
        return true;
    }

    bool resize(std::string& error) {
        int new_width = 0;
        int new_height = 0;
        platform->get_window_size(new_width, new_height);
        if (new_width <= 0 || new_height <= 0 ||
            (static_cast<uint32_t>(new_width) == width &&
             static_cast<uint32_t>(new_height) == height)) {
            return true;
        }
        context->OMSetRenderTargets(0, nullptr, nullptr);
        release(capture_staging);
        capture_ready = false;
        release(depth_srv);
        release(depth_dsv);
        release(depth_texture);
        release(msaa_rtv);
        release(msaa_texture);
        release(scene_srv);
        release(scene_rtv);
        release(scene_texture);
        release(backbuffer_rtv);
        release(backbuffer_texture);
        release(capture_staging);
        capture_ready = false;
        if (FAILED(swapchain->ResizeBuffers(
                0, static_cast<UINT>(new_width), static_cast<UINT>(new_height), DXGI_FORMAT_UNKNOWN,
                tearing_supported ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0))) {
            error = "ResizeBuffers failed";
            return false;
        }
        return create_render_targets(error);
    }

    void apply_frame_latency() {
        IDXGIDevice1* dxgi_device = nullptr;
        if (FAILED(device->QueryInterface(__uuidof(IDXGIDevice1),
                                          reinterpret_cast<void**>(&dxgi_device)))) {
            return;
        }
        dxgi_device->SetMaximumFrameLatency(static_cast<UINT>(frame_latency(low_latency)));
        dxgi_device->SetGPUThreadPriority(gpu_thread_priority(low_latency));
        dxgi_device->Release();
    }

    bool init(std::string& error) {
        HWND hwnd = static_cast<HWND>(platform->native_window_handle());
        if (hwnd == nullptr) {
            error = "Direct3D 11 requires a native Windows HWND";
            return false;
        }
        int window_width = 0;
        int window_height = 0;
        platform->get_window_size(window_width, window_height);
        DXGI_SWAP_CHAIN_DESC swap_desc{};
        swap_desc.BufferCount = 2;
        swap_desc.BufferDesc.Width = static_cast<UINT>(std::max(window_width, 1));
        swap_desc.BufferDesc.Height = static_cast<UINT>(std::max(window_height, 1));
        swap_desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        swap_desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        swap_desc.OutputWindow = hwnd;
        swap_desc.SampleDesc.Count = 1;
        swap_desc.Windowed = TRUE;
        // Flip model: lower latency and less copying than the legacy blit model. Tearing support
        // lets VSync-off frames present immediately (required for uncapped FPS with flip).
        {
            IDXGIFactory5* factory5 = nullptr;
            if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory5),
                                             reinterpret_cast<void**>(&factory5)))) {
                BOOL allow = FALSE;
                tearing_supported =
                    SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING,
                                                            &allow, sizeof(allow))) &&
                    allow == TRUE;
                factory5->Release();
            }
        }
        swap_desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        swap_desc.Flags = tearing_supported ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
        const std::array<D3D_FEATURE_LEVEL, 2> levels{D3D_FEATURE_LEVEL_11_1,
                                                      D3D_FEATURE_LEVEL_11_0};
        D3D_FEATURE_LEVEL selected{};
        if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                                                 levels.data(), static_cast<UINT>(levels.size()),
                                                 D3D11_SDK_VERSION, &swap_desc, &swapchain, &device,
                                                 &selected, &context))) {
            error = "D3D11CreateDeviceAndSwapChain failed";
            return false;
        }
        apply_frame_latency();
        const char* level_name = selected == D3D_FEATURE_LEVEL_11_1 ? "11.1" : "11.0";
        device_name = std::string{"Direct3D 11 ("} + level_name + ")";
        {
            // Adapter name for the benchmark report ("NVIDIA GeForce RTX ...").
            IDXGIDevice* dxgi_device = nullptr;
            if (SUCCEEDED(device->QueryInterface(__uuidof(IDXGIDevice),
                                                 reinterpret_cast<void**>(&dxgi_device)))) {
                IDXGIAdapter* adapter = nullptr;
                if (SUCCEEDED(dxgi_device->GetAdapter(&adapter))) {
                    DXGI_ADAPTER_DESC adapter_desc{};
                    if (SUCCEEDED(adapter->GetDesc(&adapter_desc))) {
                        char text[256]{};
                        const int written =
                            WideCharToMultiByte(CP_UTF8, 0, adapter_desc.Description, -1, text,
                                                static_cast<int>(sizeof(text)), nullptr, nullptr);
                        if (written > 0) {
                            gpu_name.assign(text, static_cast<std::size_t>(written - 1));
                        }
                    }
                    adapter->Release();
                }
                dxgi_device->Release();
            }
            if (gpu_name.empty()) {
                gpu_name = device_name;
            }
        }
        FrameConstants frame{};
        ObjectConstants object{};
        if (!create_constant_buffer(&frame, sizeof(frame), &frame_cb) ||
            !create_constant_buffer(&object, sizeof(object), &object_cb) ||
            !create_bone_buffer(error) || !create_material_texture(error) ||
            !create_shadow_resources(error) || !create_states(error) || !create_pipeline(error) ||
            !create_render_targets(error)) {
            return false;
        }
        scan_hero_sources();
        if (!rebuild_hero_layers(error)) {
            // Hero textures are an optional quality path; a failure must not stop the game.
            log::error("hero textures disabled: {}", error);
            error.clear();
            hero_plan = HeroLayerPlan{};
        }
        if (!ImGui::GetCurrentContext()) {
            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.LogFilename = nullptr;
            ImGui::StyleColorsDark();
            add_default_ui_font(io);
            imgui_context_created = true;
        }
        auto* window = static_cast<SDL_Window*>(platform->native_window());
        if (window == nullptr || !ImGui_ImplSDL3_InitForD3D(window) ||
            !ImGui_ImplDX11_Init(device, context)) {
            error = "ImGui Direct3D 11 initialization failed";
            return false;
        }
        imgui_sdl_initialized = true;
        imgui_dx11_initialized = true;
        log::info("Direct3D 11 renderer ready: {}x{}, {}x MSAA, shadow {}", width, height,
                  sample_count, shadow_size);
        return true;
    }

    void set_world_bounds(const RenderMesh& mesh) {
        if (mesh.vertices.empty()) {
            world_bounds_valid = false;
            return;
        }
        world_bounds_min = {mesh.vertices.front().position.x, mesh.vertices.front().position.y,
                            mesh.vertices.front().position.z};
        world_bounds_max = world_bounds_min;
        for (const RenderVertex& vertex : mesh.vertices) {
            world_bounds_min =
                glm::min(world_bounds_min,
                         glm::vec3{vertex.position.x, vertex.position.y, vertex.position.z});
            world_bounds_max =
                glm::max(world_bounds_max,
                         glm::vec3{vertex.position.x, vertex.position.y, vertex.position.z});
        }
        world_bounds_valid = true;
    }

    void update_frame_constants() {
        const float aspect = static_cast<float>(width) / static_cast<float>(std::max(1u, height));
        const glm::vec3 eye{camera.position.x, camera.position.y, camera.position.z};
        const float yaw = glm::radians(camera.yaw_degrees);
        const float pitch = glm::radians(camera.pitch_degrees);
        const glm::vec3 forward{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw),
                                std::sin(pitch)};
        glm::vec3 right = glm::cross(forward, glm::vec3{0.0f, 0.0f, 1.0f});
        if (glm::length(right) < 0.0001f) {
            right = {0.0f, 1.0f, 0.0f};
        }
        right = glm::normalize(right);
        const glm::vec3 up = glm::normalize(glm::cross(right, forward));
        const glm::mat4 view = glm::lookAt(eye, eye + forward, glm::vec3{0.0f, 0.0f, 1.0f});
        glm::mat4 projection =
            glm::perspectiveRH_ZO(glm::radians(camera.fov_degrees), aspect, kNearPlane, kFarPlane);
        FrameConstants frame{};
        frame.view_proj = projection * view;
        frame.sun_direction = {sun.direction.x, sun.direction.y, sun.direction.z, 0.0f};
        frame.sun_color = {sun.color.x, sun.color.y, sun.color.z, sun.intensity};
        frame.ambient = {sun.ambient.x, sun.ambient.y, sun.ambient.z, sun.shadow_strength};
        const float texel = 1.0f / static_cast<float>(shadow_size);
        frame.shadow_params = {texel, sun.shadow_softness, sun.shadows_enabled ? 1.0f : 0.0f,
                               static_cast<float>(shadow_quality)};
        frame.camera_position = {eye.x, eye.y, eye.z, 1.0f};
        const float tan_half = std::tan(glm::radians(camera.fov_degrees) * 0.5f);
        frame.camera_forward_tan = {forward.x, forward.y, forward.z, tan_half};
        frame.camera_right_aspect = {right.x, right.y, right.z, aspect};
        frame.camera_up = {up.x, up.y, up.z, 0.0f};
        frame.quality_params = {ambient_occlusion_strength(video.ambient_occlusion),
                                video.shader_detail > 0 ? 1.0f : 0.0f,
                                video.parallax > 0 ? 1.0f : 0.0f, video.hdr > 0 ? 1.0f : 0.0f};
        const bool hero_active = hero_material_srv != nullptr || hero_normal_srv != nullptr;
        frame.hero_params = {hero_active ? 1.0f : 0.0f,
                             static_cast<float>(hero_plan.colour_layers.size()),
                             static_cast<float>(hero_plan.normal_layers.size()), 0.0f};
        frame.light_params = {static_cast<float>(world_light_count),
                              lightmap_srv != nullptr ? 1.0f : 0.0f, 0.0f, 0.0f};
        frame.post_params = {exposure, 0.0f, 0.0f, 0.0f};
        frame.present_params = {static_cast<float>(scene_w), static_cast<float>(scene_h),
                                1.0f / static_cast<float>(std::max(1u, width)),
                                1.0f / static_cast<float>(std::max(1u, height))};

        if (world_bounds_valid) {
            const glm::vec3 center = (world_bounds_min + world_bounds_max) * 0.5f;
            const glm::vec3 extent = (world_bounds_max - world_bounds_min) * 0.5f;
            const float radius = std::max(glm::length(extent), 256.0f);
            glm::vec3 light_direction{sun.direction.x, sun.direction.y, sun.direction.z};
            if (glm::length(light_direction) < 0.0001f) {
                light_direction = {0.0f, 0.0f, 1.0f};
            }
            light_direction = glm::normalize(light_direction);
            const glm::vec3 light_position = center + light_direction * radius * 2.5f;
            const glm::mat4 light_view =
                glm::lookAt(light_position, center, glm::vec3{0.0f, 0.0f, 1.0f});
            const glm::mat4 light_projection =
                glm::orthoRH_ZO(-radius * 1.35f, radius * 1.35f, -radius * 1.35f, radius * 1.35f,
                                1.0f, radius * 5.5f);
            frame.light_view_proj = light_projection * light_view;
            // World size of one shadow-map texel, used for the normal-offset bias.
            frame.camera_up.w = radius * 2.7f / static_cast<float>(shadow_size);
        }

        current_view_proj = frame.view_proj;
        current_frame = frame;
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context->Map(frame_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            std::memcpy(mapped.pData, &frame, sizeof(frame));
            context->Unmap(frame_cb, 0);
        }
    }

    void update_object_constants(const glm::mat4& model, const glm::vec4& tint, int joint_base) {
        ObjectConstants object{};
        object.model = model;
        object.tint = tint;
        object.joint_base = {joint_base, 0, 0, 0};
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context->Map(object_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            std::memcpy(mapped.pData, &object, sizeof(object));
            context->Unmap(object_cb, 0);
        }
    }

    void upload_bones() {
        if (bone_buffer == nullptr) {
            return;
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context->Map(bone_buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            return;
        }
        auto* matrices = static_cast<glm::mat4*>(mapped.pData);
        for (std::size_t player = 0; player < kMaxSkinnedPlayers; ++player) {
            // The last palette slot belongs to the animated viewmodel.
            const bool viewmodel_slot = player == kViewmodelPaletteSlot;
            if (!viewmodel_slot && player >= skinned_players.size()) {
                continue;
            }
            const auto& joints = viewmodel_slot ? viewmodel_joints : skinned_players[player].joints;
            for (std::size_t joint = 0; joint < kMaxSkinJoints; ++joint) {
                glm::mat4 matrix{1.0f};
                if (joint < joints.size()) {
                    for (std::size_t column = 0; column < 4; ++column) {
                        for (std::size_t row = 0; row < 4; ++row) {
                            matrix[column][row] = joints[joint][column * 4 + row];
                        }
                    }
                }
                matrices[player * kMaxSkinJoints + joint] = matrix;
            }
        }
        context->Unmap(bone_buffer, 0);
    }

    void draw_gpu_mesh(const GpuMesh& mesh, GpuPass pass) {
        if (mesh.index_count == 0) {
            return;
        }
        const UINT stride = sizeof(GpuVertex);
        const UINT offset = 0;
        context->IASetVertexBuffers(0, 1, &mesh.vertex_buffer, &stride, &offset);
        context->IASetIndexBuffer(mesh.index_buffer, DXGI_FORMAT_R32_UINT, 0);
        context->DrawIndexed(mesh.index_count, 0, 0);
        frame_stats.add(pass, mesh.index_count);
    }

    // One fullscreen triangle (sky, upscale). Counted as a triangle in `pass`.
    void draw_fullscreen(GpuPass pass) {
        context->Draw(3, 0);
        frame_stats.add(pass, 3);
    }

    void draw_world(GpuPass pass) {
        const glm::mat4 identity{1.0f};
        update_object_constants(identity, glm::vec4(1.0f), 0);
        if (use_world_chunks) {
            for (std::size_t i = 0; i < world_chunk_meshes.size(); ++i) {
                const GpuMesh& mesh = world_chunk_meshes[i];
                if (mesh.index_count == 0) {
                    continue;
                }
                // The shadow pass keeps every chunk so a brush outside the view can
                // still cast a shadow into it. The camera pass skips the draw only.
                if (pass != GpuPass::shadow) {
                    if (i < world_chunk_visible.size() && world_chunk_visible[i] == 0) {
                        continue;
                    }
                    const ChunkBounds& chunk = world_chunk_bounds[i];
                    if (!aabb_in_frustum(glm::value_ptr(current_view_proj), chunk.min,
                                         chunk.max)) {
                        continue;
                    }
                }
                draw_gpu_mesh(mesh, pass);
            }
        } else {
            draw_gpu_mesh(world_mesh, pass);
        }
    }

    void draw(float red, float green, float blue) {
        last_submit_cpu_ms = 0.0;
        last_gpu_ms = -1.0;
        frame_stats.reset();
        if (device == nullptr || context == nullptr || swapchain == nullptr) {
            return;
        }
        std::string error;
        if (!resize(error)) {
            log::error("{}", error);
            return;
        }
        if (hero_dirty) {
            // Rebuild between frames: unbind the hero slots first so no in-flight draw keeps a
            // released texture alive, then recreate the arrays and the slice buffers.
            hero_dirty = false;
            shadow_dirty = true;
            ID3D11ShaderResourceView* unbound_hero[4]{};
            context->PSSetShaderResources(6, 4, unbound_hero);
            std::string hero_error;
            if (!rebuild_hero_layers(hero_error)) {
                log::error("hero textures disabled: {}", hero_error);
            }
        }
        const double submit_start = gpu_timing_enabled ? now_seconds() : 0.0;
        if (gpu_timing_enabled) {
            poll_gpu_timing();
            begin_gpu_timing();
        }
        update_frame_constants();

        ID3D11ShaderResourceView* null_srv[3]{nullptr, nullptr, nullptr};
        context->PSSetShaderResources(0, 3, null_srv);
        context->VSSetShaderResources(0, 3, null_srv);
        context->OMSetRenderTargets(0, nullptr, nullptr);

        // The orthographic sun projection is independent of the camera. Only static
        // world geometry contributes to this texture, including alpha-tested surfaces.
        if (shadow_dirty && shadow_dsv && world_bounds_valid && sun.shadows_enabled &&
            scene_visible) {
            D3D11_VIEWPORT viewport{};
            viewport.Width = static_cast<float>(shadow_size);
            viewport.Height = static_cast<float>(shadow_size);
            viewport.MaxDepth = 1.0f;
            context->RSSetViewports(1, &viewport);
            context->OMSetRenderTargets(0, nullptr, shadow_dsv);
            context->OMSetDepthStencilState(depth_write, 0);
            context->ClearDepthStencilView(shadow_dsv, D3D11_CLEAR_DEPTH, 1.0f, 0);
            context->RSSetState(shadow_rasterizer);
            context->IASetInputLayout(shadow_layout);
            context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            context->VSSetShader(shadow_vs, nullptr, 0);
            context->PSSetShader(shadow_ps, nullptr, 0);
            context->PSSetShaderResources(0, 1, &material_srv);
            context->PSSetSamplers(0, 1, &material_sampler);
            bind_hero_resources();
            context->VSSetConstantBuffers(0, 1, &frame_cb);
            context->VSSetConstantBuffers(1, 1, &object_cb);
            context->PSSetConstantBuffers(0, 1, &frame_cb);
            draw_world(GpuPass::shadow);
            shadow_dirty = false;
        }
        mark_gpu_pass(1);

        const bool scaled = render_scale < 0.999f;
        ID3D11RenderTargetView* target = sample_count > 1 ? msaa_rtv : scene_rtv;
        context->OMSetRenderTargets(1, &target, depth_dsv);
        const float clear[4]{red, green, blue, 1.0f};
        context->ClearRenderTargetView(target, clear);
        context->ClearDepthStencilView(depth_dsv, D3D11_CLEAR_DEPTH, 1.0f, 0);
        D3D11_VIEWPORT viewport{};
        viewport.Width = static_cast<float>(scene_w);
        viewport.Height = static_cast<float>(scene_h);
        viewport.MaxDepth = 1.0f;
        context->RSSetViewports(1, &viewport);
        context->RSSetState(rasterizer);
        context->OMSetDepthStencilState(depth_disabled, 0);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->IASetInputLayout(nullptr);
        context->VSSetShader(sky_vs, nullptr, 0);
        context->PSSetShader(sky_ps, nullptr, 0);
        context->VSSetConstantBuffers(0, 1, &frame_cb);
        context->PSSetConstantBuffers(0, 1, &frame_cb);
        draw_fullscreen(GpuPass::world);

        context->OMSetDepthStencilState(depth_write, 0);
        context->IASetInputLayout(mesh_layout);
        context->VSSetShader(mesh_vs, nullptr, 0);
        context->PSSetShader(mesh_ps, nullptr, 0);
        context->VSSetConstantBuffers(0, 1, &frame_cb);
        context->VSSetConstantBuffers(1, 1, &object_cb);
        context->PSSetConstantBuffers(0, 1, &frame_cb);
        context->PSSetSamplers(0, 1, &material_sampler);
        context->PSSetShaderResources(0, 1, &material_srv);
        context->PSSetSamplers(1, 1, &shadow_sampler);
        context->PSSetSamplers(2, 1, &linear_sampler);
        context->PSSetShaderResources(1, 1, &shadow_srv);
        context->PSSetShaderResources(3, 1, &normal_srv);
        context->PSSetShaderResources(4, 1, &orm_srv);
        bind_hero_resources();
        context->PSSetShaderResources(10, 1, &world_light_srv);
        context->PSSetShaderResources(11, 1, &lightmap_srv);
        if (scene_visible) {
            draw_world(GpuPass::world);
            draw_gpu_mesh(effect_mesh, GpuPass::world);
        }
        mark_gpu_pass(2);

        const bool skinned_viewmodel = viewmodel_visible &&
                                       viewmodel_skinned_mesh.index_count > 0 &&
                                       !viewmodel_joints.empty();
        if (scene_visible && (!skinned_players.empty() || skinned_viewmodel)) {
            upload_bones();
            context->IASetInputLayout(skinned_layout);
            context->VSSetShader(skinned_vs, nullptr, 0);
            context->PSSetShader(mesh_ps, nullptr, 0);
            context->VSSetShaderResources(2, 1, &bone_srv);
            const UINT stride = sizeof(GpuVertex);
            const UINT offset = 0;
            for (std::size_t i = 0; i < skinned_players.size(); ++i) {
                const RenderSkinnedPlayer& player = skinned_players[i];
                const GpuMesh& skinned_mesh = skinned_meshes[static_cast<std::size_t>(
                    std::clamp(player.model, 0, kMaxSkinnedModels - 1))];
                if (player.joints.empty() || skinned_mesh.index_count == 0) {
                    continue;
                }
                context->IASetVertexBuffers(0, 1, &skinned_mesh.vertex_buffer, &stride, &offset);
                context->IASetIndexBuffer(skinned_mesh.index_buffer, DXGI_FORMAT_R32_UINT, 0);
                glm::mat4 model =
                    glm::translate(glm::mat4(1.0f), glm::vec3{player.position.x, player.position.y,
                                                              player.position.z});
                model = glm::rotate(model, glm::radians(player.yaw_degrees),
                                    glm::vec3{0.0f, 0.0f, 1.0f});
                model = glm::scale(model, glm::vec3{std::max(player.scale, 0.01f)});
                const float contrast = player_contrast ? 2.0f : 1.0f;
                update_object_constants(model,
                                        {player.tint.x, player.tint.y, player.tint.z, contrast},
                                        static_cast<int>(i * kMaxSkinJoints));
                context->DrawIndexed(skinned_mesh.index_count, 0, 0);
                frame_stats.add(GpuPass::characters, skinned_mesh.index_count);
            }
        }

        if (scene_visible) {
            context->IASetInputLayout(mesh_layout);
            context->VSSetShader(mesh_vs, nullptr, 0);
            context->PSSetShader(mesh_ps, nullptr, 0);
            for (const RenderSkinnedPlayer& player : skinned_players) {
                if (player.weapon_slot <= 0 || player.weapon_slot >= kMaxWorldWeaponModels) {
                    continue;
                }
                const GpuMesh& weapon =
                    world_weapon_meshes[static_cast<std::size_t>(player.weapon_slot)];
                if (weapon.index_count == 0) {
                    continue;
                }
                glm::mat4 weapon_matrix{1.0f};
                for (std::size_t column = 0; column < 4; ++column) {
                    for (std::size_t row = 0; row < 4; ++row) {
                        weapon_matrix[column][row] = player.weapon_transform[column * 4 + row];
                    }
                }
                update_object_constants(
                    weapon_matrix, glm::vec4(1.0f, 1.0f, 1.0f, player_contrast ? 2.0f : 1.0f), 0);
                draw_gpu_mesh(weapon, GpuPass::characters);
            }
        }
        mark_gpu_pass(3);
        // Empty for now; SSAO and the volumetric smoke pass fill these spans in the next steps.
        mark_gpu_pass(4);
        mark_gpu_pass(5);

        if (viewmodel_visible && (viewmodel_mesh.index_count > 0 || skinned_viewmodel)) {
            context->ClearDepthStencilView(depth_dsv, D3D11_CLEAR_DEPTH, 1.0f, 0);
            const float aspect =
                static_cast<float>(width) / static_cast<float>(std::max(1u, height));
            glm::mat4 projection =
                glm::perspectiveRH_ZO(glm::radians(viewmodel.fov_degrees), aspect, 0.01f, 100.0f);
            FrameConstants frame = current_frame;
            frame.view_proj = projection;
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (SUCCEEDED(context->Map(frame_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
                std::memcpy(mapped.pData, &frame, sizeof(frame));
                context->Unmap(frame_cb, 0);
            }
            glm::mat4 model = glm::translate(
                glm::mat4(1.0f),
                glm::vec3{viewmodel.position.x, viewmodel.position.y, viewmodel.position.z});
            model = glm::rotate(model, glm::radians(viewmodel.rotation_degrees.z),
                                glm::vec3{0.0f, 0.0f, 1.0f});
            model = glm::rotate(model, glm::radians(viewmodel.rotation_degrees.y),
                                glm::vec3{0.0f, 1.0f, 0.0f});
            model = glm::rotate(model, glm::radians(viewmodel.rotation_degrees.x),
                                glm::vec3{1.0f, 0.0f, 0.0f});
            const float scale = std::max(viewmodel.scale, 0.001f);
            model = glm::scale(model, glm::vec3{viewmodel.mirrored ? -scale : scale, scale, scale});
            if (skinned_viewmodel) {
                if (!scene_visible) {
                    upload_bones();
                }
                update_object_constants(model, glm::vec4(1.0f),
                                        static_cast<int>(kViewmodelPaletteSlot * kMaxSkinJoints));
                const UINT stride = sizeof(GpuVertex);
                const UINT offset = 0;
                context->IASetInputLayout(skinned_layout);
                context->VSSetShader(skinned_vs, nullptr, 0);
                context->PSSetShader(mesh_ps, nullptr, 0);
                context->VSSetShaderResources(2, 1, &bone_srv);
                context->IASetVertexBuffers(0, 1, &viewmodel_skinned_mesh.vertex_buffer, &stride,
                                            &offset);
                context->IASetIndexBuffer(viewmodel_skinned_mesh.index_buffer, DXGI_FORMAT_R32_UINT,
                                          0);
                context->DrawIndexed(viewmodel_skinned_mesh.index_count, 0, 0);
                frame_stats.add(GpuPass::viewmodel, viewmodel_skinned_mesh.index_count);
            } else {
                update_object_constants(model, glm::vec4(1.0f), 0);
                context->IASetInputLayout(mesh_layout);
                context->VSSetShader(mesh_vs, nullptr, 0);
                context->PSSetShader(mesh_ps, nullptr, 0);
                draw_gpu_mesh(viewmodel_mesh, GpuPass::viewmodel);
            }
        }
        mark_gpu_pass(6);

        // MSAA resolve into the linear HDR scene target. The depth target is dropped from the
        // pipeline now so the following fullscreen passes can sample the scene without a hazard.
        if (sample_count > 1) {
            context->ResolveSubresource(scene_texture, 0, msaa_texture, 0,
                                        DXGI_FORMAT_R16G16B16A16_FLOAT);
        }
        ID3D11ShaderResourceView* no_srv = nullptr;
        context->PSSetShaderResources(5, 1, &no_srv);

        // Present: tone map, plus a spatial upscale first when the scene is rendered below native.
        // Both variants end in the same ACES curve so the image matches at native scale.
        if (tonemap_ps != nullptr) {
            context->OMSetRenderTargets(0, nullptr, nullptr);
            context->OMSetRenderTargets(1, &backbuffer_rtv, nullptr);
            D3D11_VIEWPORT full{};
            full.Width = static_cast<float>(width);
            full.Height = static_cast<float>(height);
            full.MaxDepth = 1.0f;
            context->RSSetViewports(1, &full);
            context->OMSetDepthStencilState(depth_disabled, 0);
            context->IASetInputLayout(nullptr);
            context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            context->VSSetShader(sky_vs, nullptr, 0);
            context->PSSetShader(scaled ? upscale_ps : tonemap_ps, nullptr, 0);
            context->VSSetConstantBuffers(0, 1, &frame_cb);
            context->PSSetConstantBuffers(0, 1, &frame_cb);
            context->PSSetShaderResources(5, 1, &scene_srv);
            context->PSSetSamplers(2, 1, &linear_sampler);
            draw_fullscreen(GpuPass::post);
            context->PSSetShaderResources(5, 1, &no_srv);
        }
        mark_gpu_pass(7);
        context->OMSetRenderTargets(1, &backbuffer_rtv, nullptr);
        apply_backdrop_blur();
        if (imgui_frame_active) {
            ImGui::Render();
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            imgui_frame_active = false;
        }
        mark_gpu_pass(8);
        if (gpu_timing_enabled) {
            end_gpu_timing();
            last_submit_cpu_ms = (now_seconds() - submit_start) * 1000.0;
        }
        if (capture_next_frame) {
            std::string capture_error;
            if (!stage_backbuffer(capture_error)) {
                log::warn("Backbuffer capture staging failed: {}", capture_error);
            }
            capture_next_frame = false;
        }
        swapchain->Present(vsync ? 1 : 0,
                           !vsync && tearing_supported ? DXGI_PRESENT_ALLOW_TEARING : 0);
    }

    bool stage_backbuffer(std::string& error) {
        if (device == nullptr || context == nullptr || backbuffer_texture == nullptr) {
            error = "renderer has no back buffer";
            return false;
        }
        D3D11_TEXTURE2D_DESC desc{};
        backbuffer_texture->GetDesc(&desc);
        const bool is_rgba = desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM ||
                             desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        const bool is_bgra = desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM ||
                             desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        if (!is_rgba && !is_bgra) {
            error = "unsupported back buffer format";
            return false;
        }
        if (capture_staging == nullptr || capture_width != desc.Width ||
            capture_height != desc.Height || capture_format != desc.Format) {
            release(capture_staging);
            D3D11_TEXTURE2D_DESC staging{};
            staging.Width = desc.Width;
            staging.Height = desc.Height;
            staging.MipLevels = 1;
            staging.ArraySize = 1;
            staging.Format = desc.Format;
            staging.SampleDesc.Count = 1;
            staging.Usage = D3D11_USAGE_STAGING;
            staging.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(device->CreateTexture2D(&staging, nullptr, &capture_staging))) {
                error = "CreateTexture2D(staging) failed";
                return false;
            }
            capture_width = desc.Width;
            capture_height = desc.Height;
            capture_format = desc.Format;
        }
        context->CopyResource(capture_staging, backbuffer_texture);
        capture_ready = true;
        return true;
    }

    bool capture_backbuffer(const std::string& path, std::string& error) {
        if (!capture_ready && !stage_backbuffer(error)) {
            return false;
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context->Map(capture_staging, 0, D3D11_MAP_READ, 0, &mapped))) {
            release(capture_staging);
            capture_ready = false;
            error = "Map(capture_staging) failed";
            return false;
        }
        const std::size_t mapped_bytes = static_cast<std::size_t>(mapped.RowPitch) * capture_height;
        const bool is_bgra = capture_format == DXGI_FORMAT_B8G8R8A8_UNORM ||
                             capture_format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        const std::vector<std::uint8_t> rgba = unpack_backbuffer_rgba(
            std::span<const std::uint8_t>{static_cast<const std::uint8_t*>(mapped.pData),
                                          mapped_bytes},
            capture_width, capture_height, mapped.RowPitch, is_bgra);
        context->Unmap(capture_staging, 0);
        release(capture_staging);
        capture_ready = false;
        return write_png_rgba(path, capture_width, capture_height, rgba, error);
    }

    bool begin_ui_frame() {
        if (!imgui_dx11_initialized) {
            return false;
        }
        ImGui_ImplSDL3_NewFrame();
        ImGui_ImplDX11_NewFrame();
        ImGui::NewFrame();
        imgui_frame_active = true;
        return true;
    }

    void shutdown() {
        release_gpu_timing();
        gpu_timing_enabled = false;
        if (imgui_dx11_initialized) {
            ImGui_ImplDX11_Shutdown();
            imgui_dx11_initialized = false;
        }
        if (imgui_sdl_initialized) {
            ImGui_ImplSDL3_Shutdown();
            imgui_sdl_initialized = false;
        }
        if (imgui_context_created) {
            ImGui::DestroyContext();
            imgui_context_created = false;
        }
        for (ID3D11ShaderResourceView*& texture : ui_textures) {
            release(texture);
        }
        ui_textures.clear();
        for (GpuMesh& mesh : skinned_meshes) {
            destroy_mesh(mesh);
        }
        for (GpuMesh* mesh :
             {&world_mesh, &effect_mesh, &viewmodel_mesh, &viewmodel_skinned_mesh}) {
            destroy_mesh(*mesh);
        }
        for (GpuMesh& weapon : world_weapon_meshes) {
            destroy_mesh(weapon);
        }
        destroy_chunks();
        release(lightmap_srv);
        release(lightmap_texture);
        release(world_light_srv);
        release(world_light_buffer);
        release(bone_srv);
        release(bone_buffer);
        release(shadow_srv);
        release(shadow_dsv);
        release(shadow_texture);
        release(material_srv);
        release(material_texture);
        release(normal_srv);
        release(normal_texture);
        release(orm_srv);
        release(orm_texture);
        release(material_sampler);
        release_blur();
        release(depth_dsv);
        release(depth_texture);
        release(msaa_rtv);
        release(msaa_texture);
        release(scene_srv);
        release(scene_rtv);
        release(scene_texture);
        release(backbuffer_rtv);
        release(backbuffer_texture);
        release(capture_staging);
        capture_ready = false;
        release(frame_cb);
        release(object_cb);
        release(mesh_vs);
        release(skinned_vs);
        release(shadow_vs);
        release(shadow_ps);
        release(sky_vs);
        release(sky_ps);
        release(upscale_ps);
        release(tonemap_ps);
        release(linear_sampler);
        release(shadow_sampler);
        release(mesh_ps);
        release(mesh_layout);
        release(skinned_layout);
        release(shadow_layout);
        release(rasterizer);
        release(shadow_rasterizer);
        release(depth_write);
        release(depth_disabled);
        release(swapchain);
        release(context);
        release(device);
    }
};

Renderer::Renderer() = default;
Renderer::~Renderer() {
    shutdown();
}

bool Renderer::init(Platform& platform, std::string& error) {
    shutdown();
    impl_ = std::make_unique<Impl>();
    impl_->platform = &platform;
    if (!impl_->init(error)) {
        log::error("Direct3D 11 init failed: {}", error);
        impl_->shutdown();
        impl_.reset();
        return false;
    }
    return true;
}

void Renderer::shutdown() {
    if (impl_) {
        impl_->shutdown();
        impl_.reset();
    }
}

void Renderer::set_camera(const RenderCamera& camera) {
    if (impl_)
        impl_->camera = camera;
}
void Renderer::set_sun(const RenderSun& sun) {
    if (!impl_)
        return;
    const Vec3 previous = impl_->sun.direction;
    if (previous.x != sun.direction.x || previous.y != sun.direction.y ||
        previous.z != sun.direction.z) {
        impl_->shadow_dirty = true;
    }
    impl_->sun = sun;
}
void Renderer::set_texture_filtering(int mode) {
    if (!impl_)
        return;
    const int clamped = std::clamp(mode, 0, 5);
    if (clamped == impl_->texture_filtering && impl_->material_sampler != nullptr)
        return;
    impl_->texture_filtering = clamped;
    std::string error;
    if (!impl_->create_material_sampler(error)) {
        log::error("{}", error);
    }
}

void Renderer::set_shadow_quality(int quality) {
    if (!impl_)
        return;
    const int clamped = std::clamp(quality, 0, 3);
    const uint32_t size = 1u << static_cast<uint32_t>(9 + clamped);
    if (size != impl_->shadow_size) {
        impl_->shadow_quality = static_cast<uint32_t>(clamped);
        impl_->shadow_size = size;
        std::string error;
        if (!impl_->create_shadow_resources(error)) {
            log::error("{}", error);
        }
    } else if (impl_->shadow_quality != static_cast<uint32_t>(clamped)) {
        impl_->shadow_quality = static_cast<uint32_t>(clamped);
        impl_->shadow_dirty = true; // comparison filter footprint changes with the preset
    }
}
void Renderer::set_msaa_samples(int samples) {
    if (!impl_)
        return;
    const int clamped = std::clamp(samples, 1, 8);
    if (impl_->msaa_request == clamped) {
        return;
    }
    impl_->msaa_request = clamped;
    std::string error;
    if (!impl_->create_render_targets(error)) {
        log::error("{}", error);
    }
}
void Renderer::set_vsync(bool enabled) {
    if (impl_ && impl_->vsync != enabled) {
        impl_->vsync = enabled;
        log::info("VSync {}", enabled ? "enabled" : "disabled");
    }
}
void Renderer::set_video_quality(const VideoQuality& quality) {
    if (!impl_) {
        return;
    }
    const float scale = fsr_render_scale(quality.fsr);
    const float bias = model_lod_bias(quality.model_detail);
    const int samples = msaa_sample_count(quality.anti_aliasing);
    const int filtering = std::clamp(quality.texture_filtering, 0, 5);
    const bool recreate_sampler = filtering != impl_->texture_filtering || bias != impl_->lod_bias;
    const bool recreate_targets =
        samples != impl_->msaa_request || std::abs(scale - impl_->render_scale) > 0.001f;
    impl_->video = quality;
    impl_->lod_bias = bias;
    impl_->render_scale = scale;
    impl_->texture_filtering = filtering;
    impl_->msaa_request = samples;
    if (recreate_sampler) {
        std::string error;
        if (!impl_->create_material_sampler(error)) {
            log::error("{}", error);
        }
    }
    if (recreate_targets) {
        std::string error;
        if (!impl_->create_render_targets(error)) {
            log::error("{}", error);
        }
    }
}
void Renderer::set_player_contrast(bool enabled) {
    if (impl_) {
        impl_->player_contrast = enabled;
    }
}
void Renderer::set_exposure(float exposure) {
    if (impl_) {
        impl_->exposure = std::clamp(exposure, 0.1f, 8.0f);
    }
}
void Renderer::set_vrr(bool enabled) {
    if (impl_) {
        impl_->vrr = enabled;
    }
}
void Renderer::set_low_latency(int mode) {
    if (!impl_) {
        return;
    }
    const int clamped = std::clamp(mode, 0, 2);
    if (clamped == impl_->low_latency) {
        return;
    }
    impl_->low_latency = clamped;
    impl_->apply_frame_latency();
}
void Renderer::set_viewmodel(const RenderViewmodel& viewmodel) {
    if (impl_)
        impl_->viewmodel = viewmodel;
}
void Renderer::set_world_boxes(std::span<const RenderBox> boxes) {
    if (impl_)
        set_world_mesh(make_box_mesh(boxes));
}
void Renderer::set_world_mesh(const RenderMesh& mesh) {
    if (!impl_)
        return;
    impl_->destroy_chunks();
    impl_->use_world_chunks = false;
    impl_->set_world_bounds(mesh);
    std::string error;
    if (!impl_->create_mesh(mesh, impl_->world_mesh, error)) {
        log::error("World mesh upload failed: {}", error);
    }
}
void Renderer::set_world_visibility(std::span<const std::uint8_t> visible) {
    if (!impl_)
        return;
    impl_->world_chunk_visible.assign(visible.begin(), visible.end());
}
void Renderer::set_world_chunks(std::span<const RenderChunk> chunks) {
    if (!impl_)
        return;
    impl_->world_chunk_visible.clear();
    impl_->destroy_chunks();
    impl_->world_chunk_bounds.reserve(chunks.size());
    impl_->use_world_chunks = true;
    impl_->world_bounds_valid = false;
    impl_->world_chunk_meshes.resize(chunks.size());
    for (std::size_t i = 0; i < chunks.size(); ++i) {
        const RenderChunk& chunk = chunks[i];
        impl_->world_chunk_bounds.push_back({chunk.bounds_min, chunk.bounds_max});
        std::string error;
        if (!impl_->create_mesh(chunk.mesh, impl_->world_chunk_meshes[i], error)) {
            log::error("World chunk upload failed: {}", error);
            continue;
        }
        const glm::vec3 min{chunk.bounds_min.x, chunk.bounds_min.y, chunk.bounds_min.z};
        const glm::vec3 max{chunk.bounds_max.x, chunk.bounds_max.y, chunk.bounds_max.z};
        if (!impl_->world_bounds_valid) {
            impl_->world_bounds_min = min;
            impl_->world_bounds_max = max;
            impl_->world_bounds_valid = true;
        } else {
            impl_->world_bounds_min = glm::min(impl_->world_bounds_min, min);
            impl_->world_bounds_max = glm::max(impl_->world_bounds_max, max);
        }
    }
}
void Renderer::set_world_lights(std::span<const RenderLight> lights) {
    if (!impl_)
        return;
    impl_->set_world_lights(lights);
}
void Renderer::set_world_lightmap(std::uint32_t width, std::uint32_t height,
                                  std::span<const std::uint8_t> rgb) {
    if (!impl_)
        return;
    impl_->set_world_lightmap(width, height, rgb);
}
void Renderer::set_effect_mesh(const RenderMesh& mesh) {
    if (!impl_)
        return;
    std::string error;
    if (!impl_->create_mesh(mesh, impl_->effect_mesh, error)) {
        impl_->destroy_mesh(impl_->effect_mesh);
    }
}
void Renderer::set_viewmodel_mesh(const RenderMesh& mesh) {
    if (!impl_)
        return;
    std::string error;
    if (!impl_->create_mesh(mesh, impl_->viewmodel_mesh, error)) {
        impl_->destroy_mesh(impl_->viewmodel_mesh);
    }
}
void Renderer::set_viewmodel_skinned(const RenderSkinnedModel& model) {
    if (!impl_)
        return;
    std::string error;
    impl_->destroy_mesh(impl_->viewmodel_skinned_mesh);
    impl_->viewmodel_joints.clear();
    if (!model.vertices.empty() &&
        !impl_->create_skinned_mesh(model, impl_->viewmodel_skinned_mesh, error)) {
        impl_->destroy_mesh(impl_->viewmodel_skinned_mesh);
    }
}
void Renderer::set_viewmodel_joints(std::span<const std::array<float, 16>> joints) {
    if (!impl_)
        return;
    impl_->viewmodel_joints.assign(
        joints.begin(), joints.begin() + std::min<std::size_t>(joints.size(), kMaxSkinJoints));
}
void Renderer::set_skinned_model(const RenderSkinnedModel& model, int slot) {
    if (!impl_ || slot < 0 || slot >= kMaxSkinnedModels)
        return;
    std::string error;
    GpuMesh& target = impl_->skinned_meshes[static_cast<std::size_t>(slot)];
    impl_->destroy_mesh(target);
    if (!impl_->create_skinned_mesh(model, target, error)) {
        impl_->destroy_mesh(target);
    }
}
void Renderer::set_skinned_players(std::span<const RenderSkinnedPlayer> players) {
    if (!impl_)
        return;
    impl_->skinned_players.assign(players.begin(), players.end());
    if (impl_->skinned_players.size() > kViewmodelPaletteSlot) {
        impl_->skinned_players.resize(kViewmodelPaletteSlot);
    }
}
void Renderer::set_world_weapon_model(int slot, const RenderMesh& mesh) {
    if (!impl_ || slot <= 0 || slot >= kMaxWorldWeaponModels)
        return;
    std::string error;
    GpuMesh& target = impl_->world_weapon_meshes[static_cast<std::size_t>(slot)];
    if (!impl_->create_mesh(mesh, target, error)) {
        impl_->destroy_mesh(target);
    }
}
Renderer::UiTextureHandle Renderer::create_ui_texture(const std::string& path, std::string& error) {
    if (!impl_ || impl_->device == nullptr) {
        error = "renderer is not initialized";
        return 0;
    }
    int width = 0;
    int height = 0;
    int channels = 0;
    unsigned char* image = stbi_load(path.c_str(), &width, &height, &channels, 4);
    if (image == nullptr) {
        error = "cannot load image: " + path;
        return 0;
    }
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(width);
    desc.Height = static_cast<UINT>(height);
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data{};
    data.pSysMem = image;
    data.SysMemPitch = static_cast<UINT>(width * 4);
    ID3D11Texture2D* texture = nullptr;
    if (FAILED(impl_->device->CreateTexture2D(&desc, &data, &texture))) {
        stbi_image_free(image);
        error = "CreateTexture2D(ui) failed";
        return 0;
    }
    stbi_image_free(image);
    ID3D11ShaderResourceView* srv = nullptr;
    if (FAILED(impl_->device->CreateShaderResourceView(texture, nullptr, &srv))) {
        release(texture);
        error = "CreateShaderResourceView(ui) failed";
        return 0;
    }
    release(texture);
    impl_->ui_textures.push_back(srv);
    return reinterpret_cast<Renderer::UiTextureHandle>(srv);
}
std::uint64_t Renderer::ui_texture_id(UiTextureHandle handle) const {
    return handle;
}
void Renderer::set_backdrop_blur(float strength, float darken) {
    if (impl_) {
        impl_->blur_strength = std::clamp(strength, 0.0f, 1.0f);
        impl_->blur_darken = std::clamp(darken, 0.0f, 1.0f);
    }
}
void Renderer::set_scene_visible(bool visible) {
    if (impl_)
        impl_->scene_visible = visible;
}
void Renderer::set_viewmodel_visible(bool visible) {
    if (impl_)
        impl_->viewmodel_visible = visible;
}
bool Renderer::draw(float r, float g, float b) {
    if (!impl_)
        return false;
    impl_->draw(r, g, b);
    return true;
}
void Renderer::set_gpu_timing(bool enabled) {
    if (impl_)
        impl_->gpu_timing_enabled = enabled;
}
double Renderer::last_submit_cpu_ms() const {
    return impl_ ? impl_->last_submit_cpu_ms : 0.0;
}
double Renderer::last_gpu_ms() const {
    return impl_ ? impl_->last_gpu_ms : -1.0;
}
std::uint64_t Renderer::gpu_sample_serial() const {
    return impl_ ? impl_->gpu_sample_serial : 0;
}
const GpuPassTimes& Renderer::last_gpu_passes() const {
    static const GpuPassTimes empty;
    return impl_ ? impl_->last_gpu_passes : empty;
}
const RenderFrameStats& Renderer::last_frame_stats() const {
    static const RenderFrameStats empty;
    return impl_ ? impl_->frame_stats : empty;
}
std::uint64_t Renderer::texture_memory_bytes() const {
    return impl_ ? impl_->texture_memory_bytes() : 0;
}
std::uint64_t Renderer::mesh_memory_bytes() const {
    return impl_ ? impl_->mesh_memory_bytes() : 0;
}
std::string Renderer::texture_memory_report() const {
    return impl_ ? impl_->texture_memory_report() : std::string{};
}
std::string Renderer::material_table() const {
    return impl_ ? impl_->material_table() : std::string{};
}
void Renderer::set_hero_textures(bool enabled, int budget_mb) {
    if (impl_) {
        impl_->set_hero_textures(enabled, budget_mb);
    }
}
bool Renderer::hero_textures_enabled() const {
    return impl_ ? impl_->hero_enabled : false;
}
std::uint32_t Renderer::hero_layer_count() const {
    return impl_ ? static_cast<std::uint32_t>(impl_->hero_plan.layer_count()) : 0;
}
int Renderer::msaa_samples() const {
    return impl_ ? static_cast<int>(impl_->sample_count) : 1;
}
const std::string& Renderer::gpu_name() const {
    static const std::string empty;
    return impl_ ? impl_->gpu_name : empty;
}
void Renderer::request_backbuffer_capture() {
    if (impl_) {
        impl_->capture_next_frame = true;
    }
}
bool Renderer::capture_backbuffer(const std::string& path, std::string& error) {
    if (!impl_) {
        error = "renderer not initialized";
        return false;
    }
    return impl_->capture_backbuffer(path, error);
}
bool Renderer::begin_ui_frame() {
    return impl_ && impl_->begin_ui_frame();
}
bool Renderer::ui_available() const {
    return impl_ && impl_->imgui_dx11_initialized;
}
bool Renderer::valid() const {
    return impl_ && impl_->device != nullptr;
}
const std::string& Renderer::device_name() const {
    static const std::string empty;
    return impl_ ? impl_->device_name : empty;
}

} // namespace ose

#endif // OS_RENDERER_D3D11
