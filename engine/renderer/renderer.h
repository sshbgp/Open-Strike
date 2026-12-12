#pragma once

#include "engine/core/math.h"
#include "engine/renderer/render_stats.h"
#include "engine/renderer/video_quality.h"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace ose {

class Platform;

struct RenderBox {
    Vec3 center{};
    Vec3 half{};
    Vec3 color{0.5f, 0.5f, 0.5f};
};

struct RenderVertex {
    Vec3 position{};
    Vec3 normal{0.0f, 0.0f, 1.0f};
    Vec3 color{0.5f, 0.5f, 0.5f};
    float u = 0.0f;
    float v = 0.0f;
    float material = 0.0f;
    // Lightmap atlas UV in [0, 1]; negative = not lightmapped (lit per pixel by every light).
    float lightmap_u = -1.0f;
    float lightmap_v = -1.0f;
};

struct RenderMesh {
    std::vector<RenderVertex> vertices;
    std::vector<std::uint32_t> indices;
};

struct RenderChunk {
    RenderMesh mesh;
    Vec3 bounds_min{};
    Vec3 bounds_max{};
};

struct RenderSkinnedVertex {
    Vec3 position{};
    Vec3 normal{0.0f, 0.0f, 1.0f};
    Vec3 color{0.5f, 0.5f, 0.5f};
    float u = 0.0f;
    float v = 0.0f;
    float material = 0.0f;
    std::array<std::uint32_t, 4> joints{};
    std::array<float, 4> weights{};
};

struct RenderSkinnedModel {
    std::vector<RenderSkinnedVertex> vertices;
    std::vector<std::uint32_t> indices;
};

// World-weapon model slots: 0 is "none", catalog weapon N uses slot N + 1.
inline constexpr int kMaxWorldWeaponModels = 64;

// Skinned character model slots (e.g. 0 attackers, 1 defenders).
inline constexpr int kMaxSkinnedModels = 4;

struct RenderSkinnedPlayer {
    Vec3 position{};
    Vec3 tint{1.0f, 1.0f, 1.0f};
    float yaw_degrees = 0.0f;
    float scale = 1.0f;
    std::vector<std::array<float, 16>> joints;
    int model = 0; // skinned model slot, see set_skinned_model
    // 0 = no world weapon, otherwise weapon catalog id + 1 (see set_world_weapon_model). The
    // transform is the complete weapon-to-world matrix produced from the character hand/socket
    // palette.
    int weapon_slot = 0;
    std::array<float, 16> weapon_transform{1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
                                           0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
};

struct RenderViewmodel {
    Vec3 position{};
    Vec3 rotation_degrees{};
    float fov_degrees = 60.0f;
    float scale = 1.0f;
    bool mirrored = false;
};

struct RenderCamera {
    Vec3 position{};
    float yaw_degrees = 0.0f;
    float pitch_degrees = 0.0f;
    float fov_degrees = 90.0f;
};

// A local light for the world shader. A `dynamic` light is also evaluated per pixel on lightmapped
// surfaces; every other light is already in the lightmap there and is evaluated only on props and
// effects. Spot lights use `direction` and `cone_degrees` (outer half-angle).
struct RenderLight {
    Vec3 position{};
    Vec3 color{1.0f, 0.95f, 0.85f};
    float intensity = 1.0f;
    float radius = 512.0f;
    bool spot = false;
    bool dynamic = false;
    Vec3 direction{0.0f, 0.0f, -1.0f};
    float cone_degrees = 45.0f;
};

struct RenderSun {
    Vec3 direction{-0.35f, -0.45f, 0.82f}; // points toward the sun
    Vec3 color{1.0f, 0.96f, 0.88f};
    Vec3 ambient{0.24f, 0.29f, 0.38f};
    float intensity = 1.15f;
    float shadow_strength = 0.72f;
    float shadow_softness = 1.25f;
    bool shadows_enabled = true;
};

// Realtime renderer interface for the world, shadow, effect and first-person viewmodel passes.
class Renderer {
  public:
    Renderer();
    ~Renderer();

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    [[nodiscard]] bool init(Platform& platform, std::string& error);
    void shutdown();

    // Sets the world camera used for the next frame.
    void set_camera(const RenderCamera& camera);
    void set_sun(const RenderSun& sun);
    void set_shadow_quality(int quality); // 0 low, 1 medium, 2 high, 3 ultra
    void set_msaa_samples(int samples);   // 1, 2, 4, 8 where supported
    // 0 bilinear, 1 trilinear, 2..5 anisotropic 2x/4x/8x/16x (the reference game's Texture
    // Filtering Mode).
    void set_texture_filtering(int mode);
    void set_vsync(bool enabled);
    // MSAA, texture filtering, mip bias, FSR scale, and the shader quality switches.
    void set_video_quality(const VideoQuality& quality);
    void set_player_contrast(bool enabled);
    // ACES exposure applied once in the post tone-map. 2.3 is the shipped default.
    void set_exposure(float exposure);
    // Keeps the tearing-capable flip present that G-Sync and FreeSync need. VSync still wins.
    void set_vrr(bool enabled);
    // 0 queues three frames, 1 queues one, 2 queues one and raises GPU thread priority.
    void set_low_latency(int mode);
    void set_viewmodel(const RenderViewmodel& viewmodel);
    void set_world_boxes(std::span<const RenderBox> boxes);
    void set_world_mesh(const RenderMesh& mesh);
    void set_world_chunks(std::span<const RenderChunk> chunks);
    // One byte per world chunk (same order as set_world_chunks): 0 skips the chunk in the camera
    // pass. Empty means draw all. Shadows always draw every chunk.
    void set_world_visibility(std::span<const std::uint8_t> visible);
    // Local lights for the world, props and effects (at most 32 are used).
    void set_world_lights(std::span<const RenderLight> lights);
    // Baked RGB8 lightmap atlas (width * height * 3 bytes). An empty atlas clears it.
    void set_world_lightmap(std::uint32_t width, std::uint32_t height,
                            std::span<const std::uint8_t> rgb);
    void set_effect_mesh(const RenderMesh& mesh);
    void set_viewmodel_mesh(const RenderMesh& mesh);
    // Animated first-person model (arms + weapon rig). When set and joints are supplied it is
    // drawn instead of the static viewmodel mesh. Joint matrices are column-major and map the
    // model's bind space to viewmodel space (same space as set_viewmodel_mesh vertices).
    void set_viewmodel_skinned(const RenderSkinnedModel& model);
    void set_viewmodel_joints(std::span<const std::array<float, 16>> joints);
    void set_skinned_model(const RenderSkinnedModel& model, int slot = 0);
    void set_skinned_players(std::span<const RenderSkinnedPlayer> players);
    void set_world_weapon_model(int slot, const RenderMesh& mesh);
    // Blurs the rendered scene behind the UI (0 = off, 1 = full). `darken` dims the blur.
    void set_backdrop_blur(float strength, float darken = 0.0f);
    void set_scene_visible(bool visible);
    void set_viewmodel_visible(bool visible);
    [[nodiscard]] bool draw(float r, float g, float b);

    // GPU timestamp queries are issued only while this is true. Default is off.
    void set_gpu_timing(bool enabled);
    // CPU time inside the last draw(), up to Present. Zero when timing is off or draw did not run.
    [[nodiscard]] double last_submit_cpu_ms() const;
    // Latest completed GPU frame, in milliseconds. Negative when none is ready.
    [[nodiscard]] double last_gpu_ms() const;
    // The same frame broken down per pass. All values are negative until a sample completes.
    // These keep their last value between samples; compare gpu_sample_serial() to tell fresh from
    // repeated data.
    [[nodiscard]] const GpuPassTimes& last_gpu_passes() const;
    // Counts completed GPU samples. Changes exactly when last_gpu_passes() received new data.
    [[nodiscard]] std::uint64_t gpu_sample_serial() const;
    // Draws and triangles the last draw() submitted, per pass. ImGui draws are excluded.
    [[nodiscard]] const RenderFrameStats& last_frame_stats() const;
    // Resident renderer textures (material arrays, targets, shadow map) and mesh buffers.
    [[nodiscard]] std::uint64_t texture_memory_bytes() const;
    [[nodiscard]] std::uint64_t mesh_memory_bytes() const;
    [[nodiscard]] std::string texture_memory_report() const;
    // One line per material layer: index, source resolution, 512/1024 target and bytes.
    [[nodiscard]] std::string material_table() const;

    // 1024 px hero material layers. Applied on the next frame; `budget_mb` caps the arrays.
    // A negative budget means "keep the current budget"; disabling releases the arrays.
    void set_hero_textures(bool enabled, int budget_mb);
    [[nodiscard]] bool hero_textures_enabled() const;
    [[nodiscard]] std::uint32_t hero_layer_count() const;
    // Actual MSAA sample count after device capability checks (1 when MSAA is off/unavailable).
    [[nodiscard]] int msaa_samples() const;

    // Adapter description ("NVIDIA GeForce ..."), empty before init.
    [[nodiscard]] const std::string& gpu_name() const;

    // Stages the rendered back buffer just before Present() on the next draw() call so a
    // flip-model swap chain (FLIP_DISCARD) can be captured reliably.
    void request_backbuffer_capture();
    // Writes the captured (or current) back buffer as a PNG. Returns false and fills `error` on
    // failure. The capture path waits for the GPU; use it for benchmarks, not per frame.
    [[nodiscard]] bool capture_backbuffer(const std::string& path, std::string& error);

    // Starts an ImGui frame. The client builds UI between this and draw().
    [[nodiscard]] bool begin_ui_frame();
    [[nodiscard]] bool ui_available() const;

    // Registers an image file as an ImGui texture. Handles stay valid across
    // swapchain recreation; call ui_texture_id() each frame to get the current id.
    using UiTextureHandle = std::uint64_t;
    [[nodiscard]] UiTextureHandle create_ui_texture(const std::string& path, std::string& error);
    [[nodiscard]] std::uint64_t ui_texture_id(UiTextureHandle handle) const;

    [[nodiscard]] bool valid() const;
    [[nodiscard]] const std::string& device_name() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace ose
