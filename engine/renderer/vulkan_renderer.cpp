#include "engine/renderer/renderer.h"

#include "engine/renderer/ui_font.h"

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include "engine/core/log.h"
#include "engine/platform/platform.h"

#include <vulkan/vulkan.h>

#include <SDL3/SDL.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

namespace ose {
namespace {

constexpr uint32_t kFramesInFlight = 2;
constexpr uint32_t kMaterialLayerCount = 10;
constexpr uint32_t kMaterialTextureSize = 64;
constexpr std::array<const char*, 10> kMaterialNames{"default",  "concrete",  "brick", "metal",
                                                     "wood",     "floor",     "trim",  "glass",
                                                     "dev_grey", "dev_orange"};

[[nodiscard]] bool vk_ok(VkResult result, const char* what, std::string& error) {
    if (result == VK_SUCCESS) {
        return true;
    }
    error =
        std::string{what} + " failed (VkResult " + std::to_string(static_cast<int>(result)) + ")";
    return false;
}

struct QueueFamilies {
    uint32_t graphics = std::numeric_limits<uint32_t>::max();
    uint32_t present = std::numeric_limits<uint32_t>::max();

    [[nodiscard]] bool complete() const {
        return graphics != std::numeric_limits<uint32_t>::max() &&
               present != std::numeric_limits<uint32_t>::max();
    }
};

[[nodiscard]] QueueFamilies find_queue_families(VkPhysicalDevice device, VkSurfaceKHR surface) {
    uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
    std::vector<VkQueueFamilyProperties> properties(count);
    vkGetPhysicalDeviceQueueFamilyProperties(device, &count, properties.data());

    QueueFamilies result;
    for (uint32_t i = 0; i < count; ++i) {
        const bool graphics = (properties[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
        if (graphics && result.graphics == std::numeric_limits<uint32_t>::max()) {
            result.graphics = i;
        }

        VkBool32 present_supported = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(device, i, surface, &present_supported);
        if (present_supported && result.present == std::numeric_limits<uint32_t>::max()) {
            result.present = i;
        }
    }
    return result;
}

[[nodiscard]] bool has_swapchain_support(VkPhysicalDevice device) {
    uint32_t count = 0;
    vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> properties(count);
    vkEnumerateDeviceExtensionProperties(device, nullptr, &count, properties.data());

    for (const auto& property : properties) {
        if (std::strcmp(property.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0) {
            return true;
        }
    }
    return false;
}

struct SwapchainSupport {
    VkSurfaceCapabilitiesKHR capabilities{};
    std::vector<VkSurfaceFormatKHR> formats;
    std::vector<VkPresentModeKHR> present_modes;

    [[nodiscard]] bool adequate() const {
        return !formats.empty() && !present_modes.empty();
    }
};

[[nodiscard]] SwapchainSupport query_swapchain_support(VkPhysicalDevice device,
                                                       VkSurfaceKHR surface) {
    SwapchainSupport support;
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device, surface, &support.capabilities);

    uint32_t format_count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(device, surface, &format_count, nullptr);
    support.formats.resize(format_count);
    if (format_count > 0) {
        vkGetPhysicalDeviceSurfaceFormatsKHR(device, surface, &format_count,
                                             support.formats.data());
    }

    uint32_t mode_count = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(device, surface, &mode_count, nullptr);
    support.present_modes.resize(mode_count);
    if (mode_count > 0) {
        vkGetPhysicalDeviceSurfacePresentModesKHR(device, surface, &mode_count,
                                                  support.present_modes.data());
    }

    return support;
}

[[nodiscard]] VkSurfaceFormatKHR
choose_surface_format(const std::vector<VkSurfaceFormatKHR>& formats) {
    for (const auto& format : formats) {
        if (format.format == VK_FORMAT_B8G8R8A8_SRGB &&
            format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            return format;
        }
    }
    return formats.front();
}

[[nodiscard]] VkPresentModeKHR choose_present_mode(const std::vector<VkPresentModeKHR>& modes,
                                                   bool vsync) {
    if (vsync) {
        for (const auto mode : modes) {
            if (mode == VK_PRESENT_MODE_FIFO_KHR) {
                return mode;
            }
        }
    }
    for (const auto mode : modes) {
        if (mode == VK_PRESENT_MODE_MAILBOX_KHR) {
            return mode;
        }
    }
    return VK_PRESENT_MODE_FIFO_KHR;
}

[[nodiscard]] std::vector<char> read_binary_file(const std::string& path, std::string& error) {
    std::ifstream file{path, std::ios::ate | std::ios::binary};
    if (!file) {
        error = "failed to open shader: " + path;
        return {};
    }
    const auto size = static_cast<std::size_t>(file.tellg());
    if (size == 0) {
        error = "shader file is empty: " + path;
        return {};
    }
    std::vector<char> buffer(size);
    file.seekg(0);
    file.read(buffer.data(), static_cast<std::streamsize>(size));
    return buffer;
}

constexpr std::size_t kMaxSkinJoints = 64;
constexpr std::size_t kMaxSkinnedPlayers = 64;
constexpr VkDeviceSize kSkinPaletteStride = 8192; // 1024-byte aligned
constexpr VkDeviceSize kSkinPaletteRange = 4112;  // 64 mat4 + tint vec4

struct SkinPalette {
    std::array<glm::mat4, kMaxSkinJoints> joints{};
    glm::vec4 tint{1.0f, 1.0f, 1.0f, 1.0f};
};
static_assert(sizeof(SkinPalette) == kSkinPaletteRange,
              "skin palette layout must match the shader std430 block");

struct MeshVertex {
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec3 color;
    glm::vec2 uv;
    float material = 0.0f;
    glm::vec4 bone_weights{0.0f};
    glm::vec4 bone_indices{0.0f};
};

struct MeshData {
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;
};

struct GpuMesh {
    VkBuffer vertex_buffer = VK_NULL_HANDLE;
    VkDeviceMemory vertex_memory = VK_NULL_HANDLE;
    VkBuffer index_buffer = VK_NULL_HANDLE;
    VkDeviceMemory index_memory = VK_NULL_HANDLE;
    uint32_t index_count = 0;
};

struct PushConstants {
    glm::mat4 model;
    glm::mat4 view_proj;
};
static_assert(sizeof(PushConstants) == 128, "push constants must fit 128 bytes");

struct SkyPushConstants {
    glm::vec4 forward_tan{0.0f, 1.0f, 0.0f, 1.0f};
    glm::vec4 right_aspect{1.0f, 0.0f, 0.0f, 1.0f};
    glm::vec4 up{0.0f, 0.0f, 1.0f, 0.0f};
    glm::vec4 sun_direction{0.0f, 0.0f, 1.0f, 1.0f};
    glm::vec4 sun_color{1.0f, 1.0f, 1.0f, 1.0f};
    glm::vec4 sky_ambient{0.24f, 0.29f, 0.38f, 1.0f};
};
static_assert(sizeof(SkyPushConstants) <= 128, "sky push constants must fit the layout");

void append_quad(MeshData& mesh, glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d,
                 glm::vec3 color, glm::vec3 normal, float material = 0.0f) {
    const glm::vec3 u_axis = glm::normalize(b - a);
    const glm::vec3 v_axis = glm::normalize(glm::cross(normal, u_axis));
    const auto push = [&](const glm::vec3& point) {
        const glm::vec3 offset = point - a;
        mesh.vertices.push_back(
            {point,
             normal,
             color,
             {glm::dot(offset, u_axis) / 64.0f, glm::dot(offset, v_axis) / 64.0f},
             material});
    };
    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    push(a);
    push(b);
    push(c);
    push(d);
    mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

void append_box(MeshData& mesh, glm::vec3 center, glm::vec3 half, glm::vec3 color,
                float shade = 0.0f) {
    const glm::vec3 min = center - half;
    const glm::vec3 max = center + half;
    const glm::vec3 c_top = color * (1.15f + shade);
    const glm::vec3 c_side = color * (0.85f + shade);
    const glm::vec3 c_front = color * (1.0f + shade);
    const glm::vec3 c_back = color * (0.7f + shade);

    // +Z / -Z
    append_quad(mesh, {min.x, min.y, max.z}, {max.x, min.y, max.z}, {max.x, max.y, max.z},
                {min.x, max.y, max.z}, c_top, {0.0f, 0.0f, 1.0f});
    append_quad(mesh, {min.x, min.y, min.z}, {min.x, max.y, min.z}, {max.x, max.y, min.z},
                {max.x, min.y, min.z}, c_back, {0.0f, 0.0f, -1.0f});
    // +X / -X
    append_quad(mesh, {max.x, min.y, min.z}, {max.x, max.y, min.z}, {max.x, max.y, max.z},
                {max.x, min.y, max.z}, c_side, {1.0f, 0.0f, 0.0f});
    append_quad(mesh, {min.x, min.y, min.z}, {min.x, min.y, max.z}, {min.x, max.y, max.z},
                {min.x, max.y, min.z}, c_side, {-1.0f, 0.0f, 0.0f});
    // +Y / -Y
    append_quad(mesh, {min.x, max.y, min.z}, {min.x, max.y, max.z}, {max.x, max.y, max.z},
                {max.x, max.y, min.z}, c_front, {0.0f, 1.0f, 0.0f});
    append_quad(mesh, {min.x, min.y, min.z}, {max.x, min.y, min.z}, {max.x, min.y, max.z},
                {min.x, min.y, max.z}, c_side, {0.0f, -1.0f, 0.0f});
}
[[nodiscard]] MeshData make_world_mesh_from_boxes(std::span<const RenderBox> boxes) {
    MeshData mesh;
    for (const RenderBox& box : boxes) {
        append_box(
            mesh, {box.center.x, box.center.y, box.center.z},
            {std::max(box.half.x, 0.01f), std::max(box.half.y, 0.01f), std::max(box.half.z, 0.01f)},
            {box.color.x, box.color.y, box.color.z});
    }
    return mesh;
}

[[nodiscard]] MeshData make_mesh_from_skinned_model(const RenderSkinnedModel& source) {
    MeshData mesh;
    mesh.vertices.reserve(source.vertices.size());
    for (const RenderSkinnedVertex& vertex : source.vertices) {
        MeshVertex output;
        output.position = {vertex.position.x, vertex.position.y, vertex.position.z};
        output.normal = {vertex.normal.x, vertex.normal.y, vertex.normal.z};
        output.color = {vertex.color.x, vertex.color.y, vertex.color.z};
        output.uv = {vertex.u, vertex.v};
        output.material = vertex.material;
        output.bone_weights = {vertex.weights[0], vertex.weights[1], vertex.weights[2],
                               vertex.weights[3]};
        output.bone_indices = {
            static_cast<float>(vertex.joints[0]), static_cast<float>(vertex.joints[1]),
            static_cast<float>(vertex.joints[2]), static_cast<float>(vertex.joints[3])};
        mesh.vertices.push_back(output);
    }
    mesh.indices = source.indices;
    return mesh;
}

[[nodiscard]] MeshData make_world_mesh_from_render_mesh(const RenderMesh& source) {
    MeshData mesh;
    mesh.vertices.reserve(source.vertices.size());
    for (const RenderVertex& vertex : source.vertices) {
        mesh.vertices.push_back({{vertex.position.x, vertex.position.y, vertex.position.z},
                                 {vertex.normal.x, vertex.normal.y, vertex.normal.z},
                                 {vertex.color.x, vertex.color.y, vertex.color.z},
                                 {vertex.u, vertex.v},
                                 vertex.material});
    }
    mesh.indices = source.indices;
    return mesh;
}

[[nodiscard]] bool aabb_visible(const glm::mat4& view_proj, const glm::vec3& min,
                                const glm::vec3& max) {
    const glm::vec3 center = (min + max) * 0.5f;
    const glm::vec3 extent = (max - min) * 0.5f;
    const std::array<glm::vec4, 6> planes{
        glm::vec4{view_proj[0][3] + view_proj[0][0], view_proj[1][3] + view_proj[1][0],
                  view_proj[2][3] + view_proj[2][0], view_proj[3][3] + view_proj[3][0]},
        glm::vec4{view_proj[0][3] - view_proj[0][0], view_proj[1][3] - view_proj[1][0],
                  view_proj[2][3] - view_proj[2][0], view_proj[3][3] - view_proj[3][0]},
        glm::vec4{view_proj[0][3] + view_proj[0][1], view_proj[1][3] + view_proj[1][1],
                  view_proj[2][3] + view_proj[2][1], view_proj[3][3] + view_proj[3][1]},
        glm::vec4{view_proj[0][3] - view_proj[0][1], view_proj[1][3] - view_proj[1][1],
                  view_proj[2][3] - view_proj[2][1], view_proj[3][3] - view_proj[3][1]},
        glm::vec4{view_proj[0][3] + view_proj[0][2], view_proj[1][3] + view_proj[1][2],
                  view_proj[2][3] + view_proj[2][2], view_proj[3][3] + view_proj[3][2]},
        glm::vec4{view_proj[0][3] - view_proj[0][2], view_proj[1][3] - view_proj[1][2],
                  view_proj[2][3] - view_proj[2][2], view_proj[3][3] - view_proj[3][2]},
    };
    for (const glm::vec4& plane : planes) {
        const glm::vec3 normal{plane};
        const float radius = extent.x * std::abs(normal.x) + extent.y * std::abs(normal.y) +
                             extent.z * std::abs(normal.z);
        if (glm::dot(normal, center) + plane.w + radius < 0.0f) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] VkExtent2D choose_extent(const VkSurfaceCapabilitiesKHR& capabilities, int width,
                                       int height) {
    if (capabilities.currentExtent.width != std::numeric_limits<uint32_t>::max()) {
        return capabilities.currentExtent;
    }

    VkExtent2D extent{static_cast<uint32_t>(std::max(width, 1)),
                      static_cast<uint32_t>(std::max(height, 1))};
    extent.width = std::clamp(extent.width, capabilities.minImageExtent.width,
                              capabilities.maxImageExtent.width);
    extent.height = std::clamp(extent.height, capabilities.minImageExtent.height,
                               capabilities.maxImageExtent.height);
    return extent;
}

[[nodiscard]] bool layer_available(const char* name) {
    uint32_t count = 0;
    vkEnumerateInstanceLayerProperties(&count, nullptr);
    std::vector<VkLayerProperties> properties(count);
    vkEnumerateInstanceLayerProperties(&count, properties.data());
    for (const auto& property : properties) {
        if (std::strcmp(property.layerName, name) == 0) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool instance_extension_available(const char* name) {
    uint32_t count = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> properties(count);
    vkEnumerateInstanceExtensionProperties(nullptr, &count, properties.data());
    for (const auto& property : properties) {
        if (std::strcmp(property.extensionName, name) == 0) {
            return true;
        }
    }
    return false;
}

VKAPI_ATTR VkBool32 VKAPI_CALL vulkan_debug_callback(
    VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT /*types*/,
    const VkDebugUtilsMessengerCallbackDataEXT* data, void* /*user_data*/) {
    if (data == nullptr || data->pMessage == nullptr) {
        return VK_FALSE;
    }
    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        log::error("[Vulkan] {}", data->pMessage);
    } else if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        log::warn("[Vulkan] {}", data->pMessage);
    } else {
        log::debug("[Vulkan] {}", data->pMessage);
    }
    return VK_FALSE;
}

[[nodiscard]] bool validation_requested() {
    if (const char* value = std::getenv("OS_VULKAN_VALIDATION")) {
        return std::strcmp(value, "0") != 0;
    }
#ifndef NDEBUG
    return true;
#else
    return false;
#endif
}

} // namespace

[[nodiscard]] bool load_material_image(const std::string& path, uint32_t size,
                                       std::vector<std::uint8_t>& pixels, uint32_t layer) {
    int width = 0;
    int height = 0;
    int channels = 0;
    unsigned char* image = stbi_load(path.c_str(), &width, &height, &channels, 4);
    if (image == nullptr || width <= 0 || height <= 0) {
        if (image != nullptr) {
            stbi_image_free(image);
        }
        return false;
    }

    const std::size_t layer_stride = static_cast<std::size_t>(size) * size * 4;
    for (uint32_t y = 0; y < size; ++y) {
        for (uint32_t x = 0; x < size; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) * static_cast<float>(width) /
                            static_cast<float>(size);
            const float v = (static_cast<float>(y) + 0.5f) * static_cast<float>(height) /
                            static_cast<float>(size);
            const int sx = std::clamp(static_cast<int>(u), 0, width - 1);
            const int sy = std::clamp(static_cast<int>(v), 0, height - 1);
            const unsigned char* source = image + (static_cast<std::size_t>(sy) * width + sx) * 4;
            const std::size_t offset =
                layer * layer_stride + (static_cast<std::size_t>(y) * size + x) * 4;
            pixels[offset + 0] = source[0];
            pixels[offset + 1] = source[1];
            pixels[offset + 2] = source[2];
            pixels[offset + 3] = source[3];
        }
    }
    stbi_image_free(image);
    return true;
}

struct Renderer::Impl {
    Platform* platform = nullptr;

    VkInstance instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT debug_messenger = VK_NULL_HANDLE;
    bool validation_enabled = false;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    uint64_t surface_raw = 0;

    VkPhysicalDevice physical_device = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue graphics_queue = VK_NULL_HANDLE;
    VkQueue present_queue = VK_NULL_HANDLE;
    uint32_t graphics_family = 0;
    uint32_t present_family = 0;

    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkFormat swapchain_format = VK_FORMAT_UNDEFINED;
    VkExtent2D swapchain_extent{};
    std::vector<VkImage> swapchain_images;
    std::vector<VkImageView> image_views;
    VkRenderPass render_pass = VK_NULL_HANDLE;
    VkRenderPass overlay_render_pass = VK_NULL_HANDLE;
    VkDescriptorSetLayout material_descriptor_layout = VK_NULL_HANDLE;
    VkDescriptorPool material_descriptor_pool = VK_NULL_HANDLE;
    VkDescriptorSet material_descriptor_set = VK_NULL_HANDLE;
    VkImage material_image = VK_NULL_HANDLE;
    VkDeviceMemory material_memory = VK_NULL_HANDLE;
    VkImageView material_view = VK_NULL_HANDLE;
    VkSampler material_sampler = VK_NULL_HANDLE;
    VkBuffer light_ubo = VK_NULL_HANDLE;
    VkDeviceMemory light_ubo_memory = VK_NULL_HANDLE;
    void* light_ubo_mapped = nullptr;
    VkImage shadow_image = VK_NULL_HANDLE;
    VkDeviceMemory shadow_memory = VK_NULL_HANDLE;
    VkImageView shadow_view = VK_NULL_HANDLE;
    VkSampler shadow_sampler = VK_NULL_HANDLE;
    VkRenderPass shadow_render_pass = VK_NULL_HANDLE;
    VkFramebuffer shadow_framebuffer = VK_NULL_HANDLE;
    VkPipeline shadow_pipeline = VK_NULL_HANDLE;
    glm::mat4 light_view_proj{1.0f};
    RenderSun sun;
    uint32_t shadow_quality = 3;
    uint32_t shadow_size = 4096;
    struct LightUniform {
        glm::mat4 light_view_proj{1.0f};
        glm::vec4 sun_direction{0.0f, 0.0f, 1.0f, 0.0f};
        glm::vec4 sun_color{1.0f, 1.0f, 1.0f, 1.0f};
        glm::vec4 ambient{0.2f, 0.2f, 0.2f, 0.7f};
        glm::vec4 shadow_params{0.0f, 1.0f, 1.0f, 0.0f};
        glm::vec4 camera_position{0.0f, 0.0f, 0.0f, 1.0f};
    };
    glm::vec3 world_bounds_min{};
    glm::vec3 world_bounds_max{};
    bool world_bounds_valid = false;
    VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
    VkPipeline graphics_pipeline = VK_NULL_HANDLE;
    VkPipeline skinned_pipeline = VK_NULL_HANDLE;
    VkPipeline sky_pipeline = VK_NULL_HANDLE;
    std::vector<VkFramebuffer> framebuffers;
    std::vector<VkFramebuffer> overlay_framebuffers;

    VkImage depth_image = VK_NULL_HANDLE;
    VkDeviceMemory depth_memory = VK_NULL_HANDLE;
    VkImageView depth_view = VK_NULL_HANDLE;
    VkImage msaa_color_image = VK_NULL_HANDLE;
    VkDeviceMemory msaa_color_memory = VK_NULL_HANDLE;
    VkImageView msaa_color_view = VK_NULL_HANDLE;
    VkSampleCountFlagBits msaa_samples = VK_SAMPLE_COUNT_1_BIT;
    int msaa_request = 4;
    bool msaa_selected = false;
    bool vsync = false;

    struct WorldChunk {
        GpuMesh mesh;
        glm::vec3 bounds_min{};
        glm::vec3 bounds_max{};
    };

    GpuMesh world_mesh;
    std::vector<WorldChunk> world_chunks;
    bool use_world_chunks = false;
    GpuMesh effect_mesh;
    GpuMesh viewmodel_mesh;
    GpuMesh skinned_mesh;
    std::array<GpuMesh, 3> world_weapon_meshes{};
    std::vector<RenderSkinnedPlayer> skinned_players;
    VkBuffer skin_palette_buffer = VK_NULL_HANDLE;
    VkDeviceMemory skin_palette_memory = VK_NULL_HANDLE;
    void* skin_palette_mapped = nullptr;
    RenderCamera camera;
    RenderViewmodel viewmodel;
    bool scene_visible = true;
    bool viewmodel_visible = true;

    bool imgui_context_created = false;
    bool imgui_sdl_initialized = false;
    bool imgui_vulkan_initialized = false;
    bool imgui_frame_active = false;

    struct UiTexture {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkDescriptorSet descriptor = VK_NULL_HANDLE;
    };
    std::vector<UiTexture> ui_textures;

    VkCommandPool command_pool = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> command_buffers;

    std::array<VkSemaphore, kFramesInFlight> image_available{};
    // One presentation semaphore per swapchain image: presentation may still hold a
    // semaphore after vkQueuePresentKHR returns, so a per-frame semaphore is unsafe.
    std::vector<VkSemaphore> render_finished;
    std::array<VkFence, kFramesInFlight> in_flight_fences{};
    std::vector<VkFence> images_in_flight;

    uint32_t current_frame = 0;
    std::string device_name;

    bool create_instance(std::string& error) {
        VkApplicationInfo app_info{};
        app_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        app_info.pApplicationName = "Open-Strike";
        app_info.applicationVersion = VK_MAKE_VERSION(0, 1, 0);
        app_info.pEngineName = "Open-Strike Engine";
        app_info.engineVersion = VK_MAKE_VERSION(0, 1, 0);
        app_info.apiVersion = VK_API_VERSION_1_3;

        const std::vector<std::string> extensions = platform->vulkan_instance_extensions();
        if (extensions.empty()) {
            error = "no Vulkan instance extensions returned by the platform";
            return false;
        }

        std::vector<const char*> extension_names;
        extension_names.reserve(extensions.size() + 1);
        for (const auto& extension : extensions) {
            extension_names.push_back(extension.c_str());
            log::debug("Vulkan instance extension: {}", extension);
        }

        const bool want_validation = validation_requested();
        const bool layer_found = layer_available("VK_LAYER_KHRONOS_validation");
        std::vector<const char*> layer_names;
        validation_enabled = want_validation && layer_found;

        if (validation_enabled) {
            if (instance_extension_available(VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) {
                extension_names.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
                layer_names.push_back("VK_LAYER_KHRONOS_validation");
                log::info("Vulkan validation enabled");
            } else {
                validation_enabled = false;
                log::warn("Vulkan validation layer found but VK_EXT_debug_utils is "
                          "unavailable; validation disabled");
            }
        } else if (want_validation) {
            log::warn("Vulkan validation requested but VK_LAYER_KHRONOS_validation was "
                      "not found. Set VK_LAYER_PATH (see BUILDING.txt).");
        }

        VkInstanceCreateInfo create_info{};
        create_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        create_info.pApplicationInfo = &app_info;
        create_info.enabledLayerCount = static_cast<uint32_t>(layer_names.size());
        create_info.ppEnabledLayerNames = layer_names.empty() ? nullptr : layer_names.data();
        create_info.enabledExtensionCount = static_cast<uint32_t>(extension_names.size());
        create_info.ppEnabledExtensionNames = extension_names.data();

        if (!vk_ok(vkCreateInstance(&create_info, nullptr, &instance), "vkCreateInstance", error)) {
            return false;
        }

        if (validation_enabled) {
            const auto create_messenger = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));
            if (create_messenger == nullptr) {
                validation_enabled = false;
                log::warn("vkCreateDebugUtilsMessengerEXT not available");
                return true;
            }

            VkDebugUtilsMessengerCreateInfoEXT messenger_info{};
            messenger_info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
            messenger_info.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                             VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
            messenger_info.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                                         VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                         VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
            messenger_info.pfnUserCallback = vulkan_debug_callback;

            if (!vk_ok(create_messenger(instance, &messenger_info, nullptr, &debug_messenger),
                       "vkCreateDebugUtilsMessengerEXT", error)) {
                validation_enabled = false;
            }
        }

        return true;
    }

    bool create_surface(std::string& error) {
        if (!platform->create_vulkan_surface(instance, &surface_raw)) {
            error = "platform failed to create a Vulkan surface";
            return false;
        }
        surface = reinterpret_cast<VkSurfaceKHR>(static_cast<uintptr_t>(surface_raw));
        return true;
    }

    bool pick_physical_device(std::string& error) {
        uint32_t device_count = 0;
        vkEnumeratePhysicalDevices(instance, &device_count, nullptr);
        if (device_count == 0) {
            error = "no Vulkan physical devices found";
            return false;
        }

        std::vector<VkPhysicalDevice> devices(device_count);
        vkEnumeratePhysicalDevices(instance, &device_count, devices.data());

        int best_score = -1;
        for (const VkPhysicalDevice candidate : devices) {
            if (!has_swapchain_support(candidate)) {
                continue;
            }

            const QueueFamilies families = find_queue_families(candidate, surface);
            if (!families.complete()) {
                continue;
            }

            const SwapchainSupport support = query_swapchain_support(candidate, surface);
            if (!support.adequate()) {
                continue;
            }

            VkPhysicalDeviceProperties properties{};
            vkGetPhysicalDeviceProperties(candidate, &properties);

            int score = 0;
            switch (properties.deviceType) {
            case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
                score += 1000;
                break;
            case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
                score += 500;
                break;
            case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
                score += 250;
                break;
            default:
                score += 100;
                break;
            }
            score += static_cast<int>(properties.limits.maxImageDimension2D / 1024);

            if (score > best_score) {
                best_score = score;
                physical_device = candidate;
                graphics_family = families.graphics;
                present_family = families.present;
                device_name = properties.deviceName;
            }
        }

        if (physical_device == VK_NULL_HANDLE) {
            error = "no suitable Vulkan device (graphics + present + swapchain)";
            return false;
        }
        log::info("Vulkan device: {}", device_name);
        return true;
    }

    bool create_device(std::string& error) {
        float priority = 1.0f;

        std::array<uint32_t, 2> unique_families{graphics_family, present_family};
        uint32_t unique_count = 1;
        if (present_family != graphics_family) {
            unique_count = 2;
        }

        std::array<VkDeviceQueueCreateInfo, 2> queue_infos{};
        for (uint32_t i = 0; i < unique_count; ++i) {
            queue_infos[i].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
            queue_infos[i].queueFamilyIndex = unique_families[i];
            queue_infos[i].queueCount = 1;
            queue_infos[i].pQueuePriorities = &priority;
        }

        const char* device_extensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};

        VkDeviceCreateInfo create_info{};
        create_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        create_info.queueCreateInfoCount = unique_count;
        create_info.pQueueCreateInfos = queue_infos.data();
        create_info.enabledExtensionCount = 1;
        create_info.ppEnabledExtensionNames = device_extensions;

        if (!vk_ok(vkCreateDevice(physical_device, &create_info, nullptr, &device),
                   "vkCreateDevice", error)) {
            return false;
        }

        vkGetDeviceQueue(device, graphics_family, 0, &graphics_queue);
        vkGetDeviceQueue(device, present_family, 0, &present_queue);
        return true;
    }

    bool create_command_pool(std::string& error) {
        VkCommandPoolCreateInfo create_info{};
        create_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        create_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        create_info.queueFamilyIndex = graphics_family;

        if (!vk_ok(vkCreateCommandPool(device, &create_info, nullptr, &command_pool),
                   "vkCreateCommandPool", error)) {
            return false;
        }

        command_buffers.resize(kFramesInFlight);
        VkCommandBufferAllocateInfo alloc_info{};
        alloc_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        alloc_info.commandPool = command_pool;
        alloc_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        alloc_info.commandBufferCount = kFramesInFlight;

        return vk_ok(vkAllocateCommandBuffers(device, &alloc_info, command_buffers.data()),
                     "vkAllocateCommandBuffers", error);
    }

    bool create_sync_objects(std::string& error) {
        VkSemaphoreCreateInfo semaphore_info{};
        semaphore_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

        VkFenceCreateInfo fence_info{};
        fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;

        for (uint32_t i = 0; i < kFramesInFlight; ++i) {
            if (!vk_ok(vkCreateSemaphore(device, &semaphore_info, nullptr, &image_available[i]),
                       "vkCreateSemaphore(image_available)", error)) {
                return false;
            }
            if (!vk_ok(vkCreateFence(device, &fence_info, nullptr, &in_flight_fences[i]),
                       "vkCreateFence", error)) {
                return false;
            }
        }
        return true;
    }

    bool create_material_descriptor_layout(std::string& error) {
        std::array<VkDescriptorSetLayoutBinding, 4> bindings{};
        bindings[0].binding = 0;
        bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bindings[0].descriptorCount = 1;
        bindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        bindings[1].binding = 1;
        bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        bindings[1].descriptorCount = 1;
        bindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        bindings[2].binding = 2;
        bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bindings[2].descriptorCount = 1;
        bindings[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        bindings[3].binding = 3;
        bindings[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
        bindings[3].descriptorCount = 1;
        bindings[3].stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

        VkDescriptorSetLayoutCreateInfo create_info{};
        create_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        create_info.bindingCount = static_cast<uint32_t>(bindings.size());
        create_info.pBindings = bindings.data();
        return vk_ok(
            vkCreateDescriptorSetLayout(device, &create_info, nullptr, &material_descriptor_layout),
            "vkCreateDescriptorSetLayout", error);
    }

    bool create_pipeline_layout(std::string& error) {
        VkPushConstantRange range{};
        range.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
        range.offset = 0;
        range.size = sizeof(PushConstants);

        VkPipelineLayoutCreateInfo create_info{};
        create_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        create_info.setLayoutCount = 1;
        create_info.pSetLayouts = &material_descriptor_layout;
        create_info.pushConstantRangeCount = 1;
        create_info.pPushConstantRanges = &range;
        return vk_ok(vkCreatePipelineLayout(device, &create_info, nullptr, &pipeline_layout),
                     "vkCreatePipelineLayout", error);
    }

    [[nodiscard]] uint32_t find_memory_type(uint32_t type_bits,
                                            VkMemoryPropertyFlags properties) const {
        VkPhysicalDeviceMemoryProperties memory{};
        vkGetPhysicalDeviceMemoryProperties(physical_device, &memory);
        for (uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
            if ((type_bits & (1u << i)) != 0 &&
                (memory.memoryTypes[i].propertyFlags & properties) == properties) {
                return i;
            }
        }
        return 0;
    }

    bool create_buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer& buffer,
                       VkDeviceMemory& memory, std::string& error) {
        VkBufferCreateInfo buffer_info{};
        buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        buffer_info.size = size;
        buffer_info.usage = usage;
        buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

        if (!vk_ok(vkCreateBuffer(device, &buffer_info, nullptr, &buffer), "vkCreateBuffer",
                   error)) {
            return false;
        }

        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device, buffer, &requirements);

        VkMemoryAllocateInfo alloc_info{};
        alloc_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        alloc_info.allocationSize = requirements.size;
        alloc_info.memoryTypeIndex =
            find_memory_type(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

        if (!vk_ok(vkAllocateMemory(device, &alloc_info, nullptr, &memory), "vkAllocateMemory",
                   error)) {
            return false;
        }
        if (!vk_ok(vkBindBufferMemory(device, buffer, memory, 0), "vkBindBufferMemory", error)) {
            return false;
        }
        return true;
    }

    bool create_gpu_mesh(const MeshData& data, GpuMesh& mesh, std::string& error) {
        if (data.vertices.empty() || data.indices.empty()) {
            error = "mesh is empty";
            return false;
        }

        const VkDeviceSize vertex_size = sizeof(MeshVertex) * data.vertices.size();
        const VkDeviceSize index_size = sizeof(uint32_t) * data.indices.size();

        if (!create_buffer(vertex_size, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, mesh.vertex_buffer,
                           mesh.vertex_memory, error)) {
            return false;
        }
        if (!create_buffer(index_size, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, mesh.index_buffer,
                           mesh.index_memory, error)) {
            return false;
        }

        void* mapped = nullptr;
        if (!vk_ok(vkMapMemory(device, mesh.vertex_memory, 0, vertex_size, 0, &mapped),
                   "vkMapMemory(vertex)", error)) {
            return false;
        }
        std::memcpy(mapped, data.vertices.data(), static_cast<std::size_t>(vertex_size));
        vkUnmapMemory(device, mesh.vertex_memory);

        if (!vk_ok(vkMapMemory(device, mesh.index_memory, 0, index_size, 0, &mapped),
                   "vkMapMemory(index)", error)) {
            return false;
        }
        std::memcpy(mapped, data.indices.data(), static_cast<std::size_t>(index_size));
        vkUnmapMemory(device, mesh.index_memory);

        mesh.index_count = static_cast<uint32_t>(data.indices.size());
        return true;
    }

    void destroy_gpu_mesh(GpuMesh& mesh) {
        if (mesh.index_buffer != VK_NULL_HANDLE) {
            vkDestroyBuffer(device, mesh.index_buffer, nullptr);
            mesh.index_buffer = VK_NULL_HANDLE;
        }
        if (mesh.index_memory != VK_NULL_HANDLE) {
            vkFreeMemory(device, mesh.index_memory, nullptr);
            mesh.index_memory = VK_NULL_HANDLE;
        }
        if (mesh.vertex_buffer != VK_NULL_HANDLE) {
            vkDestroyBuffer(device, mesh.vertex_buffer, nullptr);
            mesh.vertex_buffer = VK_NULL_HANDLE;
        }
        if (mesh.vertex_memory != VK_NULL_HANDLE) {
            vkFreeMemory(device, mesh.vertex_memory, nullptr);
            mesh.vertex_memory = VK_NULL_HANDLE;
        }
        mesh.index_count = 0;
    }

    VkCommandBuffer begin_single_time_commands(std::string& error) {
        VkCommandBufferAllocateInfo alloc_info{};
        alloc_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        alloc_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        alloc_info.commandPool = command_pool;
        alloc_info.commandBufferCount = 1;

        VkCommandBuffer command_buffer = VK_NULL_HANDLE;
        if (!vk_ok(vkAllocateCommandBuffers(device, &alloc_info, &command_buffer),
                   "vkAllocateCommandBuffers(texture)", error)) {
            return VK_NULL_HANDLE;
        }
        VkCommandBufferBeginInfo begin_info{};
        begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (!vk_ok(vkBeginCommandBuffer(command_buffer, &begin_info),
                   "vkBeginCommandBuffer(texture)", error)) {
            return VK_NULL_HANDLE;
        }
        return command_buffer;
    }

    bool end_single_time_commands(VkCommandBuffer command_buffer, std::string& error) {
        if (!vk_ok(vkEndCommandBuffer(command_buffer), "vkEndCommandBuffer(texture)", error)) {
            return false;
        }
        VkSubmitInfo submit_info{};
        submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit_info.commandBufferCount = 1;
        submit_info.pCommandBuffers = &command_buffer;
        if (!vk_ok(vkQueueSubmit(graphics_queue, 1, &submit_info, VK_NULL_HANDLE),
                   "vkQueueSubmit(texture)", error)) {
            return false;
        }
        if (!vk_ok(vkQueueWaitIdle(graphics_queue), "vkQueueWaitIdle(texture)", error)) {
            return false;
        }
        vkFreeCommandBuffers(device, command_pool, 1, &command_buffer);
        return true;
    }

    void destroy_material_resources() {
        if (skin_palette_buffer != VK_NULL_HANDLE) {
            vkDestroyBuffer(device, skin_palette_buffer, nullptr);
            skin_palette_buffer = VK_NULL_HANDLE;
        }
        if (skin_palette_memory != VK_NULL_HANDLE) {
            vkFreeMemory(device, skin_palette_memory, nullptr);
            skin_palette_memory = VK_NULL_HANDLE;
        }
        skin_palette_mapped = nullptr;
        if (material_descriptor_pool != VK_NULL_HANDLE) {
            vkDestroyDescriptorPool(device, material_descriptor_pool, nullptr);
            material_descriptor_pool = VK_NULL_HANDLE;
            material_descriptor_set = VK_NULL_HANDLE;
        }
        if (material_sampler != VK_NULL_HANDLE) {
            vkDestroySampler(device, material_sampler, nullptr);
            material_sampler = VK_NULL_HANDLE;
        }
        if (material_view != VK_NULL_HANDLE) {
            vkDestroyImageView(device, material_view, nullptr);
            material_view = VK_NULL_HANDLE;
        }
        if (material_image != VK_NULL_HANDLE) {
            vkDestroyImage(device, material_image, nullptr);
            material_image = VK_NULL_HANDLE;
        }
        if (material_memory != VK_NULL_HANDLE) {
            vkFreeMemory(device, material_memory, nullptr);
            material_memory = VK_NULL_HANDLE;
        }
    }

    bool create_material_texture(std::string& error) {
        destroy_material_resources();

        const uint32_t size = kMaterialTextureSize;
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(size) * size * 4 *
                                         kMaterialLayerCount);
        for (uint32_t layer = 0; layer < kMaterialLayerCount; ++layer) {
            for (uint32_t y = 0; y < size; ++y) {
                for (uint32_t x = 0; x < size; ++x) {
                    std::uint32_t hash = x * 374761393u + y * 668265263u + layer * 1442695041u;
                    hash = (hash ^ (hash >> 13u)) * 1274126177u;
                    const uint32_t noise = hash >> 24u;
                    int value = 190 + static_cast<int>(noise % 24u);
                    if (layer == 0) {
                        if (x % 32u == 0u || y % 32u == 0u) {
                            value = 166;
                        }
                    } else if (layer == 1) {
                        value = 166 + static_cast<int>(noise % 36u);
                        if (x % 16u == 0u || y % 16u == 0u) {
                            value -= 24;
                        }
                    } else if (layer == 2) {
                        const uint32_t row = y / 12u;
                        const uint32_t offset = (row % 2u) * 12u;
                        const bool mortar = y % 12u == 0u || (x + offset) % 24u == 0u;
                        value = mortar ? 82 : 176 + static_cast<int>(noise % 32u);
                    } else if (layer == 3) {
                        value = 154 + static_cast<int>(noise % 28u);
                        if (y % 8u == 0u) {
                            value += 18;
                        }
                    } else if (layer == 4) {
                        value = 158 + static_cast<int>(noise % 28u);
                        if ((x + static_cast<uint32_t>(noise / 9u)) % 9u == 0u) {
                            value -= 24;
                        }
                    } else if (layer == 5) {
                        const bool grout = x % 16u == 0u || y % 16u == 0u;
                        value = grout ? 92 : 164 + static_cast<int>(noise % 34u);
                    } else if (layer == 6) {
                        value = 126 + static_cast<int>(noise % 22u);
                        if ((x + y) % 10u == 0u) {
                            value = 72;
                        }
                    } else if (layer == 7) {
                        value = 172 + static_cast<int>(noise % 28u);
                        if (x % 16u == 0u || y % 16u == 0u) {
                            value = 118;
                        }
                    } else if (layer == 8) {
                        value = 150 + static_cast<int>(noise % 22u);
                        if (x % 16u == 0u || y % 16u == 0u) {
                            value = 102;
                        }
                        if (x % 64u == 0u || y % 64u == 0u) {
                            value = 188;
                        }
                    } else {
                        value = 160 + static_cast<int>(noise % 20u);
                    }
                    const std::size_t offset =
                        ((static_cast<std::size_t>(layer) * size + y) * size + x) * 4;
                    std::uint8_t red = static_cast<std::uint8_t>(std::clamp(value, 0, 255));
                    std::uint8_t green = red;
                    std::uint8_t blue = static_cast<std::uint8_t>(
                        std::clamp(value + (layer == 7 ? 24 : 0), 0, 255));
                    if (layer == 9) {
                        const bool line = x % 16u == 0u || y % 16u == 0u;
                        const bool major = x % 64u == 0u || y % 64u == 0u;
                        red = line ? 96 : 214;
                        green = line ? 48 : 116;
                        blue = line ? 24 : 42;
                        if (major && !line) {
                            red = 236;
                            green = 138;
                            blue = 54;
                        }
                    }
                    pixels[offset + 0] = red;
                    pixels[offset + 1] = green;
                    pixels[offset + 2] = blue;
                    pixels[offset + 3] = 255;
                }
            }
        }

        for (uint32_t layer = 0; layer < kMaterialLayerCount; ++layer) {
            for (const char* extension : {".png", ".jpg", ".jpeg", ".tga"}) {
                const std::string path =
                    std::string{"assets/materials/"} + kMaterialNames[layer] + extension;
                if (load_material_image(path, size, pixels, layer)) {
                    log::info("Loaded material texture: {}", path);
                    break;
                }
            }
        }

        const VkDeviceSize image_size = static_cast<VkDeviceSize>(pixels.size());
        VkBuffer staging_buffer = VK_NULL_HANDLE;
        VkDeviceMemory staging_memory = VK_NULL_HANDLE;
        if (!create_buffer(image_size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, staging_buffer,
                           staging_memory, error)) {
            return false;
        }
        void* mapped = nullptr;
        if (!vk_ok(vkMapMemory(device, staging_memory, 0, image_size, 0, &mapped),
                   "vkMapMemory(texture)", error)) {
            vkDestroyBuffer(device, staging_buffer, nullptr);
            vkFreeMemory(device, staging_memory, nullptr);
            return false;
        }
        std::memcpy(mapped, pixels.data(), static_cast<std::size_t>(image_size));
        vkUnmapMemory(device, staging_memory);

        VkImageCreateInfo image_info{};
        image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        image_info.imageType = VK_IMAGE_TYPE_2D;
        image_info.extent = {size, size, 1};
        image_info.mipLevels = 1;
        image_info.arrayLayers = kMaterialLayerCount;
        image_info.format = VK_FORMAT_R8G8B8A8_UNORM;
        image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
        image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        image_info.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        image_info.samples = VK_SAMPLE_COUNT_1_BIT;
        image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

        if (!vk_ok(vkCreateImage(device, &image_info, nullptr, &material_image),
                   "vkCreateImage(material)", error)) {
            vkDestroyBuffer(device, staging_buffer, nullptr);
            vkFreeMemory(device, staging_memory, nullptr);
            return false;
        }
        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device, material_image, &requirements);
        VkMemoryAllocateInfo alloc_info{};
        alloc_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        alloc_info.allocationSize = requirements.size;
        alloc_info.memoryTypeIndex =
            find_memory_type(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (!vk_ok(vkAllocateMemory(device, &alloc_info, nullptr, &material_memory),
                   "vkAllocateMemory(material)", error) ||
            !vk_ok(vkBindImageMemory(device, material_image, material_memory, 0),
                   "vkBindImageMemory(material)", error)) {
            vkDestroyBuffer(device, staging_buffer, nullptr);
            vkFreeMemory(device, staging_memory, nullptr);
            return false;
        }

        VkCommandBuffer command_buffer = begin_single_time_commands(error);
        if (command_buffer == VK_NULL_HANDLE) {
            vkDestroyBuffer(device, staging_buffer, nullptr);
            vkFreeMemory(device, staging_memory, nullptr);
            return false;
        }

        VkImageMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = material_image;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, kMaterialLayerCount};
        barrier.srcAccessMask = 0;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(command_buffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                             &barrier);

        std::array<VkBufferImageCopy, kMaterialLayerCount> regions{};
        const VkDeviceSize layer_size = static_cast<VkDeviceSize>(size) * size * 4;
        for (uint32_t layer = 0; layer < kMaterialLayerCount; ++layer) {
            regions[layer].bufferOffset = layer * layer_size;
            regions[layer].bufferRowLength = 0;
            regions[layer].bufferImageHeight = 0;
            regions[layer].imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, layer, 1};
            regions[layer].imageOffset = {0, 0, 0};
            regions[layer].imageExtent = {size, size, 1};
        }
        vkCmdCopyBufferToImage(command_buffer, staging_buffer, material_image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               static_cast<uint32_t>(regions.size()), regions.data());

        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(command_buffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                             &barrier);

        if (!end_single_time_commands(command_buffer, error)) {
            vkDestroyBuffer(device, staging_buffer, nullptr);
            vkFreeMemory(device, staging_memory, nullptr);
            return false;
        }
        vkDestroyBuffer(device, staging_buffer, nullptr);
        vkFreeMemory(device, staging_memory, nullptr);

        VkImageViewCreateInfo view_info{};
        view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view_info.image = material_image;
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        view_info.format = VK_FORMAT_R8G8B8A8_UNORM;
        view_info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, kMaterialLayerCount};
        if (!vk_ok(vkCreateImageView(device, &view_info, nullptr, &material_view),
                   "vkCreateImageView(material)", error)) {
            return false;
        }

        VkSamplerCreateInfo sampler_info{};
        sampler_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sampler_info.magFilter = VK_FILTER_LINEAR;
        sampler_info.minFilter = VK_FILTER_LINEAR;
        sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sampler_info.anisotropyEnable = VK_FALSE;
        sampler_info.maxAnisotropy = 1.0f;
        sampler_info.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
        sampler_info.unnormalizedCoordinates = VK_FALSE;
        sampler_info.compareEnable = VK_FALSE;
        sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        if (!vk_ok(vkCreateSampler(device, &sampler_info, nullptr, &material_sampler),
                   "vkCreateSampler(material)", error)) {
            return false;
        }

        std::array<VkDescriptorPoolSize, 3> pool_sizes{};
        pool_sizes[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        pool_sizes[0].descriptorCount = 2;
        pool_sizes[1].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        pool_sizes[1].descriptorCount = 1;
        pool_sizes[2].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
        pool_sizes[2].descriptorCount = 1;
        VkDescriptorPoolCreateInfo pool_info{};
        pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pool_info.maxSets = 1;
        pool_info.poolSizeCount = static_cast<uint32_t>(pool_sizes.size());
        pool_info.pPoolSizes = pool_sizes.data();
        if (!vk_ok(vkCreateDescriptorPool(device, &pool_info, nullptr, &material_descriptor_pool),
                   "vkCreateDescriptorPool(material)", error)) {
            return false;
        }
        VkDescriptorSetAllocateInfo set_info{};
        set_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        set_info.descriptorPool = material_descriptor_pool;
        set_info.descriptorSetCount = 1;
        set_info.pSetLayouts = &material_descriptor_layout;
        if (!vk_ok(vkAllocateDescriptorSets(device, &set_info, &material_descriptor_set),
                   "vkAllocateDescriptorSets(material)", error)) {
            return false;
        }

        VkDescriptorImageInfo image_info_descriptor{};
        image_info_descriptor.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        image_info_descriptor.imageView = material_view;
        image_info_descriptor.sampler = material_sampler;
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = material_descriptor_set;
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo = &image_info_descriptor;
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);

        const VkDeviceSize palette_size = kSkinPaletteStride * kMaxSkinnedPlayers;
        if (!create_buffer(palette_size,
                           VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                           skin_palette_buffer, skin_palette_memory, error)) {
            return false;
        }
        if (!vk_ok(
                vkMapMemory(device, skin_palette_memory, 0, palette_size, 0, &skin_palette_mapped),
                "vkMapMemory(skin palette)", error)) {
            return false;
        }
        std::memset(skin_palette_mapped, 0, static_cast<std::size_t>(palette_size));

        VkDescriptorBufferInfo palette_info{};
        palette_info.buffer = skin_palette_buffer;
        palette_info.offset = 0;
        palette_info.range = kSkinPaletteRange;
        VkWriteDescriptorSet palette_write{};
        palette_write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        palette_write.dstSet = material_descriptor_set;
        palette_write.dstBinding = 3;
        palette_write.descriptorCount = 1;
        palette_write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
        palette_write.pBufferInfo = &palette_info;
        vkUpdateDescriptorSets(device, 1, &palette_write, 0, nullptr);
        return true;
    }

    void destroy_shadow_resources() {
        if (shadow_pipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(device, shadow_pipeline, nullptr);
            shadow_pipeline = VK_NULL_HANDLE;
        }
        if (shadow_framebuffer != VK_NULL_HANDLE) {
            vkDestroyFramebuffer(device, shadow_framebuffer, nullptr);
            shadow_framebuffer = VK_NULL_HANDLE;
        }
        if (shadow_render_pass != VK_NULL_HANDLE) {
            vkDestroyRenderPass(device, shadow_render_pass, nullptr);
            shadow_render_pass = VK_NULL_HANDLE;
        }
        if (shadow_sampler != VK_NULL_HANDLE) {
            vkDestroySampler(device, shadow_sampler, nullptr);
            shadow_sampler = VK_NULL_HANDLE;
        }
        if (shadow_view != VK_NULL_HANDLE) {
            vkDestroyImageView(device, shadow_view, nullptr);
            shadow_view = VK_NULL_HANDLE;
        }
        if (shadow_image != VK_NULL_HANDLE) {
            vkDestroyImage(device, shadow_image, nullptr);
            shadow_image = VK_NULL_HANDLE;
        }
        if (shadow_memory != VK_NULL_HANDLE) {
            vkFreeMemory(device, shadow_memory, nullptr);
            shadow_memory = VK_NULL_HANDLE;
        }
        if (light_ubo_memory != VK_NULL_HANDLE) {
            vkFreeMemory(device, light_ubo_memory, nullptr);
            light_ubo_memory = VK_NULL_HANDLE;
        }
        if (light_ubo != VK_NULL_HANDLE) {
            vkDestroyBuffer(device, light_ubo, nullptr);
            light_ubo = VK_NULL_HANDLE;
        }
        light_ubo_mapped = nullptr;
    }

    void clear_ui_texture_descriptors() {
        for (UiTexture& texture : ui_textures) {
            texture.descriptor = VK_NULL_HANDLE;
        }
    }

    void refresh_ui_texture_descriptors() {
        if (!imgui_vulkan_initialized) {
            return;
        }
        for (UiTexture& texture : ui_textures) {
            if (texture.view != VK_NULL_HANDLE) {
                texture.descriptor = ImGui_ImplVulkan_AddTexture(
                    texture.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            }
        }
    }

    std::uint64_t create_ui_texture(const std::string& path, std::string& error) {
        if (device == VK_NULL_HANDLE) {
            error = "renderer device is not ready";
            return 0;
        }
        int width = 0;
        int height = 0;
        int channels = 0;
        stbi_uc* pixels = stbi_load(path.c_str(), &width, &height, &channels, 4);
        if (pixels == nullptr || width <= 0 || height <= 0) {
            error = "cannot load image: " + path;
            if (pixels != nullptr) {
                stbi_image_free(pixels);
            }
            return 0;
        }
        const VkDeviceSize image_size =
            static_cast<VkDeviceSize>(width) * static_cast<VkDeviceSize>(height) * 4;
        VkBuffer staging_buffer = VK_NULL_HANDLE;
        VkDeviceMemory staging_memory = VK_NULL_HANDLE;
        if (!create_buffer(image_size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, staging_buffer,
                           staging_memory, error)) {
            stbi_image_free(pixels);
            return 0;
        }
        void* mapped = nullptr;
        if (!vk_ok(vkMapMemory(device, staging_memory, 0, image_size, 0, &mapped),
                   "vkMapMemory(ui texture)", error)) {
            vkDestroyBuffer(device, staging_buffer, nullptr);
            vkFreeMemory(device, staging_memory, nullptr);
            stbi_image_free(pixels);
            return 0;
        }
        std::memcpy(mapped, pixels, static_cast<std::size_t>(image_size));
        vkUnmapMemory(device, staging_memory);
        stbi_image_free(pixels);

        UiTexture texture;
        VkImageCreateInfo image_info{};
        image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        image_info.imageType = VK_IMAGE_TYPE_2D;
        image_info.extent = {static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1};
        image_info.mipLevels = 1;
        image_info.arrayLayers = 1;
        image_info.format = VK_FORMAT_R8G8B8A8_UNORM;
        image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
        image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        image_info.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        image_info.samples = VK_SAMPLE_COUNT_1_BIT;
        image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (!vk_ok(vkCreateImage(device, &image_info, nullptr, &texture.image),
                   "vkCreateImage(ui texture)", error)) {
            vkDestroyBuffer(device, staging_buffer, nullptr);
            vkFreeMemory(device, staging_memory, nullptr);
            return 0;
        }
        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device, texture.image, &requirements);
        VkMemoryAllocateInfo alloc_info{};
        alloc_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        alloc_info.allocationSize = requirements.size;
        alloc_info.memoryTypeIndex =
            find_memory_type(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (!vk_ok(vkAllocateMemory(device, &alloc_info, nullptr, &texture.memory),
                   "vkAllocateMemory(ui texture)", error) ||
            !vk_ok(vkBindImageMemory(device, texture.image, texture.memory, 0),
                   "vkBindImageMemory(ui texture)", error)) {
            vkDestroyImage(device, texture.image, nullptr);
            if (texture.memory != VK_NULL_HANDLE) {
                vkFreeMemory(device, texture.memory, nullptr);
            }
            vkDestroyBuffer(device, staging_buffer, nullptr);
            vkFreeMemory(device, staging_memory, nullptr);
            return 0;
        }

        VkCommandBuffer command_buffer = begin_single_time_commands(error);
        if (command_buffer == VK_NULL_HANDLE) {
            vkDestroyImage(device, texture.image, nullptr);
            vkFreeMemory(device, texture.memory, nullptr);
            vkDestroyBuffer(device, staging_buffer, nullptr);
            vkFreeMemory(device, staging_memory, nullptr);
            return 0;
        }
        VkImageMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = texture.image;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        barrier.srcAccessMask = 0;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(command_buffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                             &barrier);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1};
        vkCmdCopyBufferToImage(command_buffer, staging_buffer, texture.image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(command_buffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                             &barrier);
        if (!end_single_time_commands(command_buffer, error)) {
            vkDestroyImage(device, texture.image, nullptr);
            vkFreeMemory(device, texture.memory, nullptr);
            vkDestroyBuffer(device, staging_buffer, nullptr);
            vkFreeMemory(device, staging_memory, nullptr);
            return 0;
        }
        vkDestroyBuffer(device, staging_buffer, nullptr);
        vkFreeMemory(device, staging_memory, nullptr);

        VkImageViewCreateInfo view_info{};
        view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view_info.image = texture.image;
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view_info.format = VK_FORMAT_R8G8B8A8_UNORM;
        view_info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (!vk_ok(vkCreateImageView(device, &view_info, nullptr, &texture.view),
                   "vkCreateImageView(ui texture)", error)) {
            vkDestroyImage(device, texture.image, nullptr);
            vkFreeMemory(device, texture.memory, nullptr);
            return 0;
        }
        if (imgui_vulkan_initialized) {
            texture.descriptor =
                ImGui_ImplVulkan_AddTexture(texture.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
        ui_textures.push_back(texture);
        return ui_textures.size();
    }

    std::uint64_t ui_texture_id(std::uint64_t handle) const {
        if (handle == 0 || handle > ui_textures.size()) {
            return 0;
        }
        const UiTexture& texture = ui_textures[static_cast<std::size_t>(handle - 1)];
        return reinterpret_cast<std::uintptr_t>(texture.descriptor);
    }

    void destroy_ui_textures() {
        if (imgui_vulkan_initialized) {
            for (UiTexture& texture : ui_textures) {
                if (texture.descriptor != VK_NULL_HANDLE) {
                    ImGui_ImplVulkan_RemoveTexture(texture.descriptor);
                    texture.descriptor = VK_NULL_HANDLE;
                }
            }
        }
        for (UiTexture& texture : ui_textures) {
            if (texture.view != VK_NULL_HANDLE) {
                vkDestroyImageView(device, texture.view, nullptr);
            }
            if (texture.image != VK_NULL_HANDLE) {
                vkDestroyImage(device, texture.image, nullptr);
            }
            if (texture.memory != VK_NULL_HANDLE) {
                vkFreeMemory(device, texture.memory, nullptr);
            }
        }
        ui_textures.clear();
    }

    [[nodiscard]] VkSampleCountFlagBits choose_msaa_samples(int requested) const {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(physical_device, &properties);
        const VkSampleCountFlags counts = properties.limits.framebufferColorSampleCounts &
                                          properties.limits.framebufferDepthSampleCounts;
        if (requested >= 8 && (counts & VK_SAMPLE_COUNT_8_BIT) != 0) {
            return VK_SAMPLE_COUNT_8_BIT;
        }
        if (requested >= 4 && (counts & VK_SAMPLE_COUNT_4_BIT) != 0) {
            return VK_SAMPLE_COUNT_4_BIT;
        }
        if (requested >= 2 && (counts & VK_SAMPLE_COUNT_2_BIT) != 0) {
            return VK_SAMPLE_COUNT_2_BIT;
        }
        return VK_SAMPLE_COUNT_1_BIT;
    }

    void set_msaa_samples(int requested) {
        if (msaa_selected && requested == msaa_request) {
            return;
        }
        msaa_request = requested;
        const VkSampleCountFlagBits chosen = choose_msaa_samples(requested);
        msaa_selected = true;
        if (chosen == msaa_samples) {
            return;
        }
        if (device != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(device);
        }
        msaa_samples = chosen;
        if (device == VK_NULL_HANDLE) {
            return;
        }
        std::string error;
        if (!recreate_swapchain(error)) {
            log::error("MSAA change failed: {}", error);
        }
    }

    void set_vsync(bool enabled) {
        if (vsync == enabled) {
            return;
        }
        vsync = enabled;
        if (device == VK_NULL_HANDLE) {
            return;
        }
        vkDeviceWaitIdle(device);
        std::string error;
        if (!recreate_swapchain(error)) {
            log::error("VSync change failed: {}", error);
        }
    }

    bool create_shadow_resources(std::string& error) {
        destroy_shadow_resources();

        const uint32_t shadow_extent = shadow_size;
        VkImageCreateInfo image_info{};
        image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        image_info.imageType = VK_IMAGE_TYPE_2D;
        image_info.extent = {shadow_extent, shadow_extent, 1};
        image_info.mipLevels = 1;
        image_info.arrayLayers = 1;
        image_info.format = VK_FORMAT_D32_SFLOAT;
        image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
        image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        image_info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        image_info.samples = VK_SAMPLE_COUNT_1_BIT;
        image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (!vk_ok(vkCreateImage(device, &image_info, nullptr, &shadow_image),
                   "vkCreateImage(shadow)", error)) {
            return false;
        }
        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device, shadow_image, &requirements);
        VkMemoryAllocateInfo alloc_info{};
        alloc_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        alloc_info.allocationSize = requirements.size;
        alloc_info.memoryTypeIndex =
            find_memory_type(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (!vk_ok(vkAllocateMemory(device, &alloc_info, nullptr, &shadow_memory),
                   "vkAllocateMemory(shadow)", error) ||
            !vk_ok(vkBindImageMemory(device, shadow_image, shadow_memory, 0),
                   "vkBindImageMemory(shadow)", error)) {
            return false;
        }

        VkImageViewCreateInfo view_info{};
        view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view_info.image = shadow_image;
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view_info.format = VK_FORMAT_D32_SFLOAT;
        view_info.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
        if (!vk_ok(vkCreateImageView(device, &view_info, nullptr, &shadow_view),
                   "vkCreateImageView(shadow)", error)) {
            return false;
        }

        // Put the shadow map in a safe sampled layout before the first shadow pass.
        // This matters for empty/loading scenes where the world shader can sample
        // the map before any shadow pass has run.
        VkCommandBuffer shadow_command = begin_single_time_commands(error);
        if (shadow_command == VK_NULL_HANDLE) {
            return false;
        }
        VkImageMemoryBarrier shadow_barrier{};
        shadow_barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        shadow_barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        shadow_barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        shadow_barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        shadow_barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        shadow_barrier.image = shadow_image;
        shadow_barrier.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
        shadow_barrier.srcAccessMask = 0;
        shadow_barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(shadow_command, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                             &shadow_barrier);
        if (!end_single_time_commands(shadow_command, error)) {
            return false;
        }

        VkSamplerCreateInfo sampler_info{};
        sampler_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sampler_info.magFilter = VK_FILTER_LINEAR;
        sampler_info.minFilter = VK_FILTER_LINEAR;
        sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        sampler_info.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
        sampler_info.unnormalizedCoordinates = VK_FALSE;
        sampler_info.compareEnable = VK_FALSE;
        sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        if (!vk_ok(vkCreateSampler(device, &sampler_info, nullptr, &shadow_sampler),
                   "vkCreateSampler(shadow)", error)) {
            return false;
        }

        VkAttachmentDescription attachment{};
        attachment.format = VK_FORMAT_D32_SFLOAT;
        attachment.samples = VK_SAMPLE_COUNT_1_BIT;
        attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachment.initialLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        attachment.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkAttachmentReference depth_reference{};
        depth_reference.attachment = 0;
        depth_reference.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 0;
        subpass.pDepthStencilAttachment = &depth_reference;

        std::array<VkSubpassDependency, 2> dependencies{};
        dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        dependencies[0].dstSubpass = 0;
        dependencies[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dependencies[0].dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        dependencies[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        dependencies[0].dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        dependencies[1].srcSubpass = 0;
        dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        dependencies[1].srcStageMask = VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        dependencies[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dependencies[1].srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        dependencies[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

        VkRenderPassCreateInfo pass_info{};
        pass_info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        pass_info.attachmentCount = 1;
        pass_info.pAttachments = &attachment;
        pass_info.subpassCount = 1;
        pass_info.pSubpasses = &subpass;
        pass_info.dependencyCount = static_cast<uint32_t>(dependencies.size());
        pass_info.pDependencies = dependencies.data();
        if (!vk_ok(vkCreateRenderPass(device, &pass_info, nullptr, &shadow_render_pass),
                   "vkCreateRenderPass(shadow)", error)) {
            return false;
        }

        VkFramebufferCreateInfo framebuffer_info{};
        framebuffer_info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        framebuffer_info.renderPass = shadow_render_pass;
        framebuffer_info.attachmentCount = 1;
        framebuffer_info.pAttachments = &shadow_view;
        framebuffer_info.width = shadow_extent;
        framebuffer_info.height = shadow_extent;
        framebuffer_info.layers = 1;
        if (!vk_ok(vkCreateFramebuffer(device, &framebuffer_info, nullptr, &shadow_framebuffer),
                   "vkCreateFramebuffer(shadow)", error)) {
            return false;
        }

        if (!create_buffer(sizeof(LightUniform), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, light_ubo,
                           light_ubo_memory, error)) {
            return false;
        }
        if (!vk_ok(vkMapMemory(device, light_ubo_memory, 0, sizeof(LightUniform), 0,
                               &light_ubo_mapped),
                   "vkMapMemory(light)", error)) {
            return false;
        }

        VkDescriptorBufferInfo buffer_info{};
        buffer_info.buffer = light_ubo;
        buffer_info.offset = 0;
        buffer_info.range = sizeof(LightUniform);
        VkDescriptorImageInfo image_descriptor{};
        image_descriptor.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        image_descriptor.imageView = shadow_view;
        image_descriptor.sampler = shadow_sampler;
        std::array<VkWriteDescriptorSet, 2> writes{};
        writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[0].dstSet = material_descriptor_set;
        writes[0].dstBinding = 1;
        writes[0].descriptorCount = 1;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[0].pBufferInfo = &buffer_info;
        writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[1].dstSet = material_descriptor_set;
        writes[1].dstBinding = 2;
        writes[1].descriptorCount = 1;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[1].pImageInfo = &image_descriptor;
        vkUpdateDescriptorSets(device, static_cast<uint32_t>(writes.size()), writes.data(), 0,
                               nullptr);
        return true;
    }

    void set_world_bounds_from_mesh(const MeshData& mesh) {
        if (mesh.vertices.empty()) {
            world_bounds_valid = false;
            return;
        }
        glm::vec3 min = mesh.vertices.front().position;
        glm::vec3 max = min;
        for (const MeshVertex& vertex : mesh.vertices) {
            min = glm::min(min, vertex.position);
            max = glm::max(max, vertex.position);
        }
        world_bounds_min = min;
        world_bounds_max = max;
        world_bounds_valid = true;
    }

    void update_light_matrix() {
        if (!world_bounds_valid || light_ubo_mapped == nullptr) {
            return;
        }
        const glm::vec3 center = (world_bounds_min + world_bounds_max) * 0.5f;
        const glm::vec3 extent = (world_bounds_max - world_bounds_min) * 0.5f;
        const float radius = std::max(glm::length(extent), 256.0f);
        glm::vec3 sun_direction{sun.direction.x, sun.direction.y, sun.direction.z};
        if (glm::length(sun_direction) < 0.0001f) {
            sun_direction = {0.0f, 0.0f, 1.0f};
        }
        sun_direction = glm::normalize(sun_direction);
        const glm::vec3 light_position = center + sun_direction * radius * 2.5f;
        const glm::mat4 light_view =
            glm::lookAt(light_position, center, glm::vec3{0.0f, 0.0f, 1.0f});
        glm::mat4 light_projection = glm::ortho(-radius * 1.35f, radius * 1.35f, -radius * 1.35f,
                                                radius * 1.35f, 1.0f, radius * 5.5f);
        for (int column = 0; column < 4; ++column) {
            light_projection[column][2] =
                0.5f * light_projection[column][2] + 0.5f * light_projection[column][3];
        }
        light_view_proj = light_projection * light_view;
        LightUniform uniform;
        uniform.light_view_proj = light_view_proj;
        uniform.sun_direction = {sun_direction.x, sun_direction.y, sun_direction.z, 0.0f};
        uniform.sun_color = {sun.color.x, sun.color.y, sun.color.z, sun.intensity};
        uniform.ambient = {sun.ambient.x, sun.ambient.y, sun.ambient.z, sun.shadow_strength};
        const float texel = 1.0f / static_cast<float>(shadow_size);
        uniform.shadow_params = {texel, sun.shadow_softness, sun.shadows_enabled ? 1.0f : 0.0f,
                                 static_cast<float>(shadow_quality)};
        uniform.camera_position = {camera.position.x, camera.position.y, camera.position.z, 1.0f};
        std::memcpy(light_ubo_mapped, &uniform, sizeof(uniform));
    }

    void set_shadow_quality(int quality) {
        const int clamped = std::clamp(quality, 0, 3);
        const uint32_t new_size = 1u << static_cast<uint32_t>(9 + clamped);
        if (new_size == shadow_size) {
            shadow_quality = static_cast<uint32_t>(clamped);
            return;
        }
        if (device != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(device);
        }
        shadow_quality = static_cast<uint32_t>(clamped);
        shadow_size = new_size;
        if (device == VK_NULL_HANDLE) {
            return;
        }
        std::string error;
        if (!create_shadow_resources(error) || !create_shadow_pipeline(error)) {
            log::error("Shadow quality change failed: {}", error);
        }
    }

    bool create_test_meshes(std::string&) {
        destroy_world_chunks();
        world_bounds_valid = false;
        return true;
    }

    void set_world_boxes(std::span<const RenderBox> boxes) {
        if (device == VK_NULL_HANDLE) {
            return;
        }
        vkDeviceWaitIdle(device);
        destroy_gpu_mesh(world_mesh);
        const MeshData mesh = make_world_mesh_from_boxes(boxes);
        if (mesh.vertices.empty()) {
            return;
        }
        set_world_bounds_from_mesh(mesh);
        std::string error;
        if (!create_gpu_mesh(mesh, world_mesh, error)) {
            log::error("World mesh upload failed: {}", error);
        }
    }

    void set_effect_mesh(const RenderMesh& source) {
        if (device == VK_NULL_HANDLE) {
            return;
        }
        vkDeviceWaitIdle(device);
        destroy_gpu_mesh(effect_mesh);
        const MeshData mesh = make_world_mesh_from_render_mesh(source);
        if (mesh.vertices.empty()) {
            return;
        }
        std::string error;
        if (!create_gpu_mesh(mesh, effect_mesh, error)) {
            log::error("Effect mesh upload failed: {}", error);
        }
    }

    void set_viewmodel_mesh(const RenderMesh& source) {
        if (device == VK_NULL_HANDLE) {
            return;
        }
        vkDeviceWaitIdle(device);
        destroy_gpu_mesh(viewmodel_mesh);
        const MeshData mesh = make_world_mesh_from_render_mesh(source);
        if (mesh.vertices.empty()) {
            return;
        }
        std::string error;
        if (!create_gpu_mesh(mesh, viewmodel_mesh, error)) {
            log::error("Viewmodel mesh upload failed: {}", error);
        }
    }

    void set_skinned_model(const RenderSkinnedModel& source) {
        if (device == VK_NULL_HANDLE) {
            return;
        }
        vkDeviceWaitIdle(device);
        destroy_gpu_mesh(skinned_mesh);
        const MeshData mesh = make_mesh_from_skinned_model(source);
        if (mesh.vertices.empty() || mesh.indices.empty()) {
            return;
        }
        std::string error;
        if (!create_gpu_mesh(mesh, skinned_mesh, error)) {
            log::error("Skinned model upload failed: {}", error);
        }
    }

    void set_world_weapon_model(int slot, const RenderMesh& source) {
        if (device == VK_NULL_HANDLE || slot <= 0 || slot >= 3) {
            return;
        }
        vkDeviceWaitIdle(device);
        destroy_gpu_mesh(world_weapon_meshes[static_cast<std::size_t>(slot)]);
        const MeshData mesh = make_world_mesh_from_render_mesh(source);
        if (mesh.vertices.empty()) {
            return;
        }
        std::string error;
        if (!create_gpu_mesh(mesh, world_weapon_meshes[static_cast<std::size_t>(slot)], error)) {
            log::error("World weapon upload failed: {}", error);
        }
    }

    void set_skinned_players(std::span<const RenderSkinnedPlayer> players) {
        if (device == VK_NULL_HANDLE || skin_palette_mapped == nullptr) {
            return;
        }
        vkDeviceWaitIdle(device);
        skinned_players.assign(players.begin(), players.end());
        if (skinned_players.size() > kMaxSkinnedPlayers) {
            skinned_players.resize(kMaxSkinnedPlayers);
        }
        auto* bytes = static_cast<std::byte*>(skin_palette_mapped);
        for (std::size_t i = 0; i < skinned_players.size(); ++i) {
            const RenderSkinnedPlayer& player = skinned_players[i];
            SkinPalette palette;
            const std::size_t joint_count = std::min(player.joints.size(), kMaxSkinJoints);
            for (std::size_t joint = 0; joint < joint_count; ++joint) {
                for (std::size_t column = 0; column < 4; ++column) {
                    for (std::size_t row = 0; row < 4; ++row) {
                        palette.joints[joint][column][row] = player.joints[joint][column * 4 + row];
                    }
                }
            }
            palette.tint = {player.tint.x, player.tint.y, player.tint.z, 1.0f};
            std::memcpy(bytes + i * kSkinPaletteStride, &palette, sizeof(palette));
        }
    }

    void destroy_world_chunks() {
        for (WorldChunk& chunk : world_chunks) {
            destroy_gpu_mesh(chunk.mesh);
        }
        world_chunks.clear();
        use_world_chunks = false;
    }

    void set_world_mesh(const RenderMesh& source) {
        if (device == VK_NULL_HANDLE) {
            return;
        }
        vkDeviceWaitIdle(device);
        destroy_world_chunks();
        destroy_gpu_mesh(world_mesh);
        const MeshData mesh = make_world_mesh_from_render_mesh(source);
        if (mesh.vertices.empty()) {
            return;
        }
        std::string error;
        if (!create_gpu_mesh(mesh, world_mesh, error)) {
            log::error("World mesh upload failed: {}", error);
        }
    }

    void set_world_chunks(std::span<const RenderChunk> chunks) {
        if (device == VK_NULL_HANDLE) {
            return;
        }
        vkDeviceWaitIdle(device);
        destroy_world_chunks();
        destroy_gpu_mesh(world_mesh);
        use_world_chunks = true;
        world_bounds_valid = false;
        for (const RenderChunk& chunk : chunks) {
            if (!world_bounds_valid) {
                world_bounds_min = {chunk.bounds_min.x, chunk.bounds_min.y, chunk.bounds_min.z};
                world_bounds_max = {chunk.bounds_max.x, chunk.bounds_max.y, chunk.bounds_max.z};
                world_bounds_valid = true;
            } else {
                world_bounds_min =
                    glm::min(world_bounds_min,
                             glm::vec3{chunk.bounds_min.x, chunk.bounds_min.y, chunk.bounds_min.z});
                world_bounds_max =
                    glm::max(world_bounds_max,
                             glm::vec3{chunk.bounds_max.x, chunk.bounds_max.y, chunk.bounds_max.z});
            }
            const MeshData mesh = make_world_mesh_from_render_mesh(chunk.mesh);
            if (mesh.vertices.empty()) {
                continue;
            }
            WorldChunk gpu;
            gpu.bounds_min = {chunk.bounds_min.x, chunk.bounds_min.y, chunk.bounds_min.z};
            gpu.bounds_max = {chunk.bounds_max.x, chunk.bounds_max.y, chunk.bounds_max.z};
            std::string error;
            if (!create_gpu_mesh(mesh, gpu.mesh, error)) {
                log::error("World chunk upload failed: {}", error);
                continue;
            }
            world_chunks.push_back(std::move(gpu));
        }
    }

    bool create_shadow_pipeline(std::string& error) {
        const std::string shader_dir{OS_SHADER_DIR};
        const std::vector<char> vertex_code =
            read_binary_file(shader_dir + "/shadow.vert.spv", error);
        if (vertex_code.empty()) {
            return false;
        }
        const std::vector<char> fragment_code =
            read_binary_file(shader_dir + "/shadow.frag.spv", error);
        if (fragment_code.empty()) {
            return false;
        }

        VkShaderModuleCreateInfo module_info{};
        module_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        module_info.codeSize = vertex_code.size();
        module_info.pCode = reinterpret_cast<const uint32_t*>(vertex_code.data());
        VkShaderModule vertex_module = VK_NULL_HANDLE;
        if (!vk_ok(vkCreateShaderModule(device, &module_info, nullptr, &vertex_module),
                   "vkCreateShaderModule(shadow vertex)", error)) {
            return false;
        }
        module_info.codeSize = fragment_code.size();
        module_info.pCode = reinterpret_cast<const uint32_t*>(fragment_code.data());
        VkShaderModule fragment_module = VK_NULL_HANDLE;
        if (!vk_ok(vkCreateShaderModule(device, &module_info, nullptr, &fragment_module),
                   "vkCreateShaderModule(shadow fragment)", error)) {
            vkDestroyShaderModule(device, vertex_module, nullptr);
            return false;
        }

        std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vertex_module;
        stages[0].pName = "main";
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = fragment_module;
        stages[1].pName = "main";

        VkVertexInputBindingDescription binding{};
        binding.binding = 0;
        binding.stride = sizeof(MeshVertex);
        binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
        VkVertexInputAttributeDescription attribute{};
        attribute.location = 0;
        attribute.binding = 0;
        attribute.format = VK_FORMAT_R32G32B32_SFLOAT;
        attribute.offset = offsetof(MeshVertex, position);

        VkPipelineVertexInputStateCreateInfo vertex_input{};
        vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vertex_input.vertexBindingDescriptionCount = 1;
        vertex_input.pVertexBindingDescriptions = &binding;
        vertex_input.vertexAttributeDescriptionCount = 1;
        vertex_input.pVertexAttributeDescriptions = &attribute;

        VkPipelineInputAssemblyStateCreateInfo input_assembly{};
        input_assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        input_assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

        VkPipelineViewportStateCreateInfo viewport_state{};
        viewport_state.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        viewport_state.viewportCount = 1;
        viewport_state.scissorCount = 1;

        VkPipelineRasterizationStateCreateInfo rasterizer{};
        rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
        rasterizer.lineWidth = 1.0f;
        rasterizer.cullMode = VK_CULL_MODE_FRONT_BIT;
        rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rasterizer.depthBiasEnable = VK_TRUE;
        rasterizer.depthBiasConstantFactor = 2.5f;
        rasterizer.depthBiasSlopeFactor = 3.0f;

        VkPipelineMultisampleStateCreateInfo multisampling{};
        multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

        VkPipelineDepthStencilStateCreateInfo depth_stencil{};
        depth_stencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        depth_stencil.depthTestEnable = VK_TRUE;
        depth_stencil.depthWriteEnable = VK_TRUE;
        depth_stencil.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        depth_stencil.depthBoundsTestEnable = VK_FALSE;
        depth_stencil.stencilTestEnable = VK_FALSE;

        VkPipelineColorBlendStateCreateInfo color_blend{};
        color_blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;

        std::array<VkDynamicState, 2> dynamic_states{VK_DYNAMIC_STATE_VIEWPORT,
                                                     VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{};
        dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dynamic.dynamicStateCount = static_cast<uint32_t>(dynamic_states.size());
        dynamic.pDynamicStates = dynamic_states.data();

        VkGraphicsPipelineCreateInfo create_info{};
        create_info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        create_info.stageCount = static_cast<uint32_t>(stages.size());
        create_info.pStages = stages.data();
        create_info.pVertexInputState = &vertex_input;
        create_info.pInputAssemblyState = &input_assembly;
        create_info.pViewportState = &viewport_state;
        create_info.pRasterizationState = &rasterizer;
        create_info.pMultisampleState = &multisampling;
        create_info.pDepthStencilState = &depth_stencil;
        create_info.pColorBlendState = &color_blend;
        create_info.pDynamicState = &dynamic;
        create_info.layout = pipeline_layout;
        create_info.renderPass = shadow_render_pass;
        create_info.subpass = 0;

        const VkResult result = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &create_info,
                                                          nullptr, &shadow_pipeline);
        vkDestroyShaderModule(device, vertex_module, nullptr);
        vkDestroyShaderModule(device, fragment_module, nullptr);
        return vk_ok(result, "vkCreateGraphicsPipelines(shadow)", error);
    }

    bool create_depth_resources(std::string& error) {
        destroy_depth_resources();
        const VkSampleCountFlagBits samples = msaa_samples;

        VkImageCreateInfo image_info{};
        image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        image_info.imageType = VK_IMAGE_TYPE_2D;
        image_info.extent = {swapchain_extent.width, swapchain_extent.height, 1};
        image_info.mipLevels = 1;
        image_info.arrayLayers = 1;
        image_info.format = VK_FORMAT_D32_SFLOAT;
        image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
        image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        image_info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        image_info.samples = samples;
        image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

        if (!vk_ok(vkCreateImage(device, &image_info, nullptr, &depth_image),
                   "vkCreateImage(depth)", error)) {
            return false;
        }

        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device, depth_image, &requirements);
        VkMemoryAllocateInfo alloc_info{};
        alloc_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        alloc_info.allocationSize = requirements.size;
        alloc_info.memoryTypeIndex =
            find_memory_type(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

        if (!vk_ok(vkAllocateMemory(device, &alloc_info, nullptr, &depth_memory),
                   "vkAllocateMemory(depth)", error)) {
            destroy_depth_resources();
            return false;
        }
        if (!vk_ok(vkBindImageMemory(device, depth_image, depth_memory, 0),
                   "vkBindImageMemory(depth)", error)) {
            destroy_depth_resources();
            return false;
        }

        VkImageViewCreateInfo view_info{};
        view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view_info.image = depth_image;
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view_info.format = VK_FORMAT_D32_SFLOAT;
        view_info.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
        if (!vk_ok(vkCreateImageView(device, &view_info, nullptr, &depth_view),
                   "vkCreateImageView(depth)", error)) {
            destroy_depth_resources();
            return false;
        }

        if (samples == VK_SAMPLE_COUNT_1_BIT) {
            return true;
        }

        VkImageCreateInfo color_info{};
        color_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        color_info.imageType = VK_IMAGE_TYPE_2D;
        color_info.extent = {swapchain_extent.width, swapchain_extent.height, 1};
        color_info.mipLevels = 1;
        color_info.arrayLayers = 1;
        color_info.format = swapchain_format;
        color_info.tiling = VK_IMAGE_TILING_OPTIMAL;
        color_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        color_info.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        color_info.samples = samples;
        color_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (!vk_ok(vkCreateImage(device, &color_info, nullptr, &msaa_color_image),
                   "vkCreateImage(msaa color)", error)) {
            destroy_depth_resources();
            return false;
        }
        vkGetImageMemoryRequirements(device, msaa_color_image, &requirements);
        alloc_info.allocationSize = requirements.size;
        alloc_info.memoryTypeIndex =
            find_memory_type(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (!vk_ok(vkAllocateMemory(device, &alloc_info, nullptr, &msaa_color_memory),
                   "vkAllocateMemory(msaa color)", error) ||
            !vk_ok(vkBindImageMemory(device, msaa_color_image, msaa_color_memory, 0),
                   "vkBindImageMemory(msaa color)", error)) {
            destroy_depth_resources();
            return false;
        }
        VkImageViewCreateInfo color_view_info{};
        color_view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        color_view_info.image = msaa_color_image;
        color_view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        color_view_info.format = swapchain_format;
        color_view_info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (!vk_ok(vkCreateImageView(device, &color_view_info, nullptr, &msaa_color_view),
                   "vkCreateImageView(msaa color)", error)) {
            destroy_depth_resources();
            return false;
        }
        return true;
    }

    void destroy_depth_resources() {
        if (msaa_color_view != VK_NULL_HANDLE) {
            vkDestroyImageView(device, msaa_color_view, nullptr);
            msaa_color_view = VK_NULL_HANDLE;
        }
        if (msaa_color_image != VK_NULL_HANDLE) {
            vkDestroyImage(device, msaa_color_image, nullptr);
            msaa_color_image = VK_NULL_HANDLE;
        }
        if (msaa_color_memory != VK_NULL_HANDLE) {
            vkFreeMemory(device, msaa_color_memory, nullptr);
            msaa_color_memory = VK_NULL_HANDLE;
        }
        if (depth_view != VK_NULL_HANDLE) {
            vkDestroyImageView(device, depth_view, nullptr);
            depth_view = VK_NULL_HANDLE;
        }
        if (depth_image != VK_NULL_HANDLE) {
            vkDestroyImage(device, depth_image, nullptr);
            depth_image = VK_NULL_HANDLE;
        }
        if (depth_memory != VK_NULL_HANDLE) {
            vkFreeMemory(device, depth_memory, nullptr);
            depth_memory = VK_NULL_HANDLE;
        }
    }

    bool create_graphics_pipeline(std::string& error) {
        const std::string shader_dir{OS_SHADER_DIR};
        const std::vector<char> vertex_code =
            read_binary_file(shader_dir + "/mesh.vert.spv", error);
        if (vertex_code.empty()) {
            return false;
        }
        const std::vector<char> fragment_code =
            read_binary_file(shader_dir + "/mesh.frag.spv", error);
        if (fragment_code.empty()) {
            return false;
        }

        VkShaderModuleCreateInfo module_info{};
        module_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        module_info.codeSize = vertex_code.size();
        module_info.pCode = reinterpret_cast<const uint32_t*>(vertex_code.data());

        VkShaderModule vertex_module = VK_NULL_HANDLE;
        if (!vk_ok(vkCreateShaderModule(device, &module_info, nullptr, &vertex_module),
                   "vkCreateShaderModule(vertex)", error)) {
            return false;
        }

        module_info.codeSize = fragment_code.size();
        module_info.pCode = reinterpret_cast<const uint32_t*>(fragment_code.data());

        VkShaderModule fragment_module = VK_NULL_HANDLE;
        if (!vk_ok(vkCreateShaderModule(device, &module_info, nullptr, &fragment_module),
                   "vkCreateShaderModule(fragment)", error)) {
            vkDestroyShaderModule(device, vertex_module, nullptr);
            return false;
        }

        std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vertex_module;
        stages[0].pName = "main";
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = fragment_module;
        stages[1].pName = "main";

        VkVertexInputBindingDescription binding{};
        binding.binding = 0;
        binding.stride = sizeof(MeshVertex);
        binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

        std::array<VkVertexInputAttributeDescription, 5> attributes{};
        attributes[0].location = 0;
        attributes[0].binding = 0;
        attributes[0].format = VK_FORMAT_R32G32B32_SFLOAT;
        attributes[0].offset = offsetof(MeshVertex, position);
        attributes[1].location = 1;
        attributes[1].binding = 0;
        attributes[1].format = VK_FORMAT_R32G32B32_SFLOAT;
        attributes[1].offset = offsetof(MeshVertex, color);
        attributes[2].location = 2;
        attributes[2].binding = 0;
        attributes[2].format = VK_FORMAT_R32G32B32_SFLOAT;
        attributes[2].offset = offsetof(MeshVertex, normal);
        attributes[3].location = 3;
        attributes[3].binding = 0;
        attributes[3].format = VK_FORMAT_R32G32_SFLOAT;
        attributes[3].offset = offsetof(MeshVertex, uv);
        attributes[4].location = 4;
        attributes[4].binding = 0;
        attributes[4].format = VK_FORMAT_R32_SFLOAT;
        attributes[4].offset = offsetof(MeshVertex, material);

        VkPipelineVertexInputStateCreateInfo vertex_input{};
        vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vertex_input.vertexBindingDescriptionCount = 1;
        vertex_input.pVertexBindingDescriptions = &binding;
        vertex_input.vertexAttributeDescriptionCount = static_cast<uint32_t>(attributes.size());
        vertex_input.pVertexAttributeDescriptions = attributes.data();

        VkPipelineInputAssemblyStateCreateInfo input_assembly{};
        input_assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        input_assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        input_assembly.primitiveRestartEnable = VK_FALSE;

        VkPipelineViewportStateCreateInfo viewport_state{};
        viewport_state.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        viewport_state.viewportCount = 1;
        viewport_state.scissorCount = 1;

        VkPipelineRasterizationStateCreateInfo rasterization{};
        rasterization.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rasterization.polygonMode = VK_POLYGON_MODE_FILL;
        rasterization.cullMode = VK_CULL_MODE_NONE;
        rasterization.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rasterization.lineWidth = 1.0f;

        VkPipelineMultisampleStateCreateInfo multisampling{};
        multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        multisampling.rasterizationSamples = msaa_samples;

        VkPipelineColorBlendAttachmentState blend_attachment{};
        blend_attachment.blendEnable = VK_FALSE;
        blend_attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

        VkPipelineColorBlendStateCreateInfo color_blending{};
        color_blending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        color_blending.attachmentCount = 1;
        color_blending.pAttachments = &blend_attachment;

        const std::array<VkDynamicState, 2> dynamic_states{VK_DYNAMIC_STATE_VIEWPORT,
                                                           VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic_state{};
        dynamic_state.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dynamic_state.dynamicStateCount = static_cast<uint32_t>(dynamic_states.size());
        dynamic_state.pDynamicStates = dynamic_states.data();

        VkPipelineDepthStencilStateCreateInfo depth_stencil{};
        depth_stencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        depth_stencil.depthTestEnable = VK_TRUE;
        depth_stencil.depthWriteEnable = VK_TRUE;
        depth_stencil.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        depth_stencil.depthBoundsTestEnable = VK_FALSE;
        depth_stencil.stencilTestEnable = VK_FALSE;

        VkGraphicsPipelineCreateInfo create_info{};
        create_info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        create_info.stageCount = static_cast<uint32_t>(stages.size());
        create_info.pStages = stages.data();
        create_info.pVertexInputState = &vertex_input;
        create_info.pInputAssemblyState = &input_assembly;
        create_info.pViewportState = &viewport_state;
        create_info.pRasterizationState = &rasterization;
        create_info.pMultisampleState = &multisampling;
        create_info.pColorBlendState = &color_blending;
        create_info.pDepthStencilState = &depth_stencil;
        create_info.pDynamicState = &dynamic_state;
        create_info.layout = pipeline_layout;
        create_info.renderPass = render_pass;
        create_info.subpass = 0;

        const VkResult result = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &create_info,
                                                          nullptr, &graphics_pipeline);

        vkDestroyShaderModule(device, vertex_module, nullptr);
        vkDestroyShaderModule(device, fragment_module, nullptr);

        return vk_ok(result, "vkCreateGraphicsPipelines", error);
    }

    bool create_skinned_pipeline(std::string& error) {
        const std::string shader_dir{OS_SHADER_DIR};
        const std::vector<char> vertex_code =
            read_binary_file(shader_dir + "/skinned.vert.spv", error);
        if (vertex_code.empty()) {
            return false;
        }
        const std::vector<char> fragment_code =
            read_binary_file(shader_dir + "/mesh.frag.spv", error);
        if (fragment_code.empty()) {
            return false;
        }

        VkShaderModuleCreateInfo module_info{};
        module_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        module_info.codeSize = vertex_code.size();
        module_info.pCode = reinterpret_cast<const uint32_t*>(vertex_code.data());

        VkShaderModule vertex_module = VK_NULL_HANDLE;
        if (!vk_ok(vkCreateShaderModule(device, &module_info, nullptr, &vertex_module),
                   "vkCreateShaderModule(vertex)", error)) {
            return false;
        }

        module_info.codeSize = fragment_code.size();
        module_info.pCode = reinterpret_cast<const uint32_t*>(fragment_code.data());

        VkShaderModule fragment_module = VK_NULL_HANDLE;
        if (!vk_ok(vkCreateShaderModule(device, &module_info, nullptr, &fragment_module),
                   "vkCreateShaderModule(fragment)", error)) {
            vkDestroyShaderModule(device, vertex_module, nullptr);
            return false;
        }

        std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vertex_module;
        stages[0].pName = "main";
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = fragment_module;
        stages[1].pName = "main";

        VkVertexInputBindingDescription binding{};
        binding.binding = 0;
        binding.stride = sizeof(MeshVertex);
        binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

        std::array<VkVertexInputAttributeDescription, 7> attributes{};
        attributes[0].location = 0;
        attributes[0].binding = 0;
        attributes[0].format = VK_FORMAT_R32G32B32_SFLOAT;
        attributes[0].offset = offsetof(MeshVertex, position);
        attributes[1].location = 1;
        attributes[1].binding = 0;
        attributes[1].format = VK_FORMAT_R32G32B32_SFLOAT;
        attributes[1].offset = offsetof(MeshVertex, color);
        attributes[2].location = 2;
        attributes[2].binding = 0;
        attributes[2].format = VK_FORMAT_R32G32B32_SFLOAT;
        attributes[2].offset = offsetof(MeshVertex, normal);
        attributes[3].location = 3;
        attributes[3].binding = 0;
        attributes[3].format = VK_FORMAT_R32G32_SFLOAT;
        attributes[3].offset = offsetof(MeshVertex, uv);
        attributes[4].location = 4;
        attributes[4].binding = 0;
        attributes[4].format = VK_FORMAT_R32_SFLOAT;
        attributes[4].offset = offsetof(MeshVertex, material);
        attributes[5].location = 5;
        attributes[5].binding = 0;
        attributes[5].format = VK_FORMAT_R32G32B32A32_SFLOAT;
        attributes[5].offset = offsetof(MeshVertex, bone_weights);
        attributes[6].location = 6;
        attributes[6].binding = 0;
        attributes[6].format = VK_FORMAT_R32G32B32A32_SFLOAT;
        attributes[6].offset = offsetof(MeshVertex, bone_indices);

        VkPipelineVertexInputStateCreateInfo vertex_input{};
        vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vertex_input.vertexBindingDescriptionCount = 1;
        vertex_input.pVertexBindingDescriptions = &binding;
        vertex_input.vertexAttributeDescriptionCount = static_cast<uint32_t>(attributes.size());
        vertex_input.pVertexAttributeDescriptions = attributes.data();

        VkPipelineInputAssemblyStateCreateInfo input_assembly{};
        input_assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        input_assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        input_assembly.primitiveRestartEnable = VK_FALSE;

        VkPipelineViewportStateCreateInfo viewport_state{};
        viewport_state.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        viewport_state.viewportCount = 1;
        viewport_state.scissorCount = 1;

        VkPipelineRasterizationStateCreateInfo rasterization{};
        rasterization.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rasterization.polygonMode = VK_POLYGON_MODE_FILL;
        rasterization.cullMode = VK_CULL_MODE_NONE;
        rasterization.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rasterization.lineWidth = 1.0f;

        VkPipelineMultisampleStateCreateInfo multisampling{};
        multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        multisampling.rasterizationSamples = msaa_samples;

        VkPipelineColorBlendAttachmentState blend_attachment{};
        blend_attachment.blendEnable = VK_FALSE;
        blend_attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

        VkPipelineColorBlendStateCreateInfo color_blending{};
        color_blending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        color_blending.attachmentCount = 1;
        color_blending.pAttachments = &blend_attachment;

        const std::array<VkDynamicState, 2> dynamic_states{VK_DYNAMIC_STATE_VIEWPORT,
                                                           VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic_state{};
        dynamic_state.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dynamic_state.dynamicStateCount = static_cast<uint32_t>(dynamic_states.size());
        dynamic_state.pDynamicStates = dynamic_states.data();

        VkPipelineDepthStencilStateCreateInfo depth_stencil{};
        depth_stencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        depth_stencil.depthTestEnable = VK_TRUE;
        depth_stencil.depthWriteEnable = VK_TRUE;
        depth_stencil.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        depth_stencil.depthBoundsTestEnable = VK_FALSE;
        depth_stencil.stencilTestEnable = VK_FALSE;

        VkGraphicsPipelineCreateInfo create_info{};
        create_info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        create_info.stageCount = static_cast<uint32_t>(stages.size());
        create_info.pStages = stages.data();
        create_info.pVertexInputState = &vertex_input;
        create_info.pInputAssemblyState = &input_assembly;
        create_info.pViewportState = &viewport_state;
        create_info.pRasterizationState = &rasterization;
        create_info.pMultisampleState = &multisampling;
        create_info.pColorBlendState = &color_blending;
        create_info.pDepthStencilState = &depth_stencil;
        create_info.pDynamicState = &dynamic_state;
        create_info.layout = pipeline_layout;
        create_info.renderPass = render_pass;
        create_info.subpass = 0;

        const VkResult result = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &create_info,
                                                          nullptr, &skinned_pipeline);

        vkDestroyShaderModule(device, vertex_module, nullptr);
        vkDestroyShaderModule(device, fragment_module, nullptr);

        return vk_ok(result, "vkCreateGraphicsPipelines", error);
    }

    bool create_sky_pipeline(std::string& error) {
        const std::string shader_dir{OS_SHADER_DIR};
        const std::vector<char> vertex_code = read_binary_file(shader_dir + "/sky.vert.spv", error);
        if (vertex_code.empty()) {
            return false;
        }
        const std::vector<char> fragment_code =
            read_binary_file(shader_dir + "/sky.frag.spv", error);
        if (fragment_code.empty()) {
            return false;
        }

        VkShaderModuleCreateInfo module_info{};
        module_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        module_info.codeSize = vertex_code.size();
        module_info.pCode = reinterpret_cast<const uint32_t*>(vertex_code.data());
        VkShaderModule vertex_module = VK_NULL_HANDLE;
        if (!vk_ok(vkCreateShaderModule(device, &module_info, nullptr, &vertex_module),
                   "vkCreateShaderModule(sky vertex)", error)) {
            return false;
        }
        module_info.codeSize = fragment_code.size();
        module_info.pCode = reinterpret_cast<const uint32_t*>(fragment_code.data());
        VkShaderModule fragment_module = VK_NULL_HANDLE;
        if (!vk_ok(vkCreateShaderModule(device, &module_info, nullptr, &fragment_module),
                   "vkCreateShaderModule(sky fragment)", error)) {
            vkDestroyShaderModule(device, vertex_module, nullptr);
            return false;
        }

        std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vertex_module;
        stages[0].pName = "main";
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = fragment_module;
        stages[1].pName = "main";

        VkPipelineVertexInputStateCreateInfo vertex_input{};
        vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

        VkPipelineInputAssemblyStateCreateInfo input_assembly{};
        input_assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        input_assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

        VkPipelineViewportStateCreateInfo viewport_state{};
        viewport_state.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        viewport_state.viewportCount = 1;
        viewport_state.scissorCount = 1;

        VkPipelineRasterizationStateCreateInfo rasterizer{};
        rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
        rasterizer.cullMode = VK_CULL_MODE_NONE;
        rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rasterizer.lineWidth = 1.0f;

        VkPipelineMultisampleStateCreateInfo multisampling{};
        multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        multisampling.rasterizationSamples = msaa_samples;

        VkPipelineColorBlendAttachmentState blend_attachment{};
        blend_attachment.blendEnable = VK_FALSE;
        blend_attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo color_blending{};
        color_blending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        color_blending.attachmentCount = 1;
        color_blending.pAttachments = &blend_attachment;

        VkPipelineDepthStencilStateCreateInfo depth_stencil{};
        depth_stencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        depth_stencil.depthTestEnable = VK_FALSE;
        depth_stencil.depthWriteEnable = VK_FALSE;
        depth_stencil.stencilTestEnable = VK_FALSE;

        const std::array<VkDynamicState, 2> dynamic_states{VK_DYNAMIC_STATE_VIEWPORT,
                                                           VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic_state{};
        dynamic_state.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dynamic_state.dynamicStateCount = static_cast<uint32_t>(dynamic_states.size());
        dynamic_state.pDynamicStates = dynamic_states.data();

        VkGraphicsPipelineCreateInfo create_info{};
        create_info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        create_info.stageCount = static_cast<uint32_t>(stages.size());
        create_info.pStages = stages.data();
        create_info.pVertexInputState = &vertex_input;
        create_info.pInputAssemblyState = &input_assembly;
        create_info.pViewportState = &viewport_state;
        create_info.pRasterizationState = &rasterizer;
        create_info.pMultisampleState = &multisampling;
        create_info.pColorBlendState = &color_blending;
        create_info.pDepthStencilState = &depth_stencil;
        create_info.pDynamicState = &dynamic_state;
        create_info.layout = pipeline_layout;
        create_info.renderPass = render_pass;
        create_info.subpass = 0;

        const VkResult result = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &create_info,
                                                          nullptr, &sky_pipeline);
        vkDestroyShaderModule(device, vertex_module, nullptr);
        vkDestroyShaderModule(device, fragment_module, nullptr);
        return vk_ok(result, "vkCreateGraphicsPipelines(sky)", error);
    }

    bool create_render_pass(std::string& error) {
        const VkSampleCountFlagBits samples = msaa_samples;
        VkAttachmentDescription color_attachment{};
        color_attachment.format = swapchain_format;
        color_attachment.samples = samples;
        color_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        color_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        color_attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        color_attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        color_attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        color_attachment.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkAttachmentDescription depth_attachment{};
        depth_attachment.format = VK_FORMAT_D32_SFLOAT;
        depth_attachment.samples = samples;
        depth_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth_attachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depth_attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        depth_attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depth_attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        depth_attachment.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkAttachmentDescription resolve_attachment{};
        resolve_attachment.format = swapchain_format;
        resolve_attachment.samples = VK_SAMPLE_COUNT_1_BIT;
        resolve_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        resolve_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        resolve_attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        resolve_attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        resolve_attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        resolve_attachment.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkAttachmentReference color_reference{};
        color_reference.attachment = 0;
        color_reference.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkAttachmentReference depth_reference{};
        depth_reference.attachment = 1;
        depth_reference.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkAttachmentReference resolve_reference{};
        resolve_reference.attachment = 2;
        resolve_reference.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &color_reference;
        subpass.pResolveAttachments =
            samples == VK_SAMPLE_COUNT_1_BIT ? nullptr : &resolve_reference;
        subpass.pDepthStencilAttachment = &depth_reference;

        VkSubpassDependency dependency{};
        dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
        dependency.dstSubpass = 0;
        dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                  VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                  VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        dependency.srcAccessMask = 0;
        dependency.dstAccessMask =
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

        const std::array<VkAttachmentDescription, 3> attachments{color_attachment, depth_attachment,
                                                                 resolve_attachment};

        VkRenderPassCreateInfo create_info{};
        create_info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        create_info.attachmentCount =
            samples == VK_SAMPLE_COUNT_1_BIT ? 2u : static_cast<uint32_t>(attachments.size());
        create_info.pAttachments = attachments.data();
        create_info.subpassCount = 1;
        create_info.pSubpasses = &subpass;
        create_info.dependencyCount = 1;
        create_info.pDependencies = &dependency;

        return vk_ok(vkCreateRenderPass(device, &create_info, nullptr, &render_pass),
                     "vkCreateRenderPass", error);
    }

    bool create_overlay_render_pass(std::string& error) {
        VkAttachmentDescription color_attachment{};
        color_attachment.format = swapchain_format;
        color_attachment.samples = VK_SAMPLE_COUNT_1_BIT;
        color_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        color_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        color_attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        color_attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        color_attachment.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color_attachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

        VkAttachmentReference color_reference{};
        color_reference.attachment = 0;
        color_reference.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &color_reference;

        VkSubpassDependency dependency{};
        dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
        dependency.dstSubpass = 0;
        dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependency.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dependency.dstAccessMask =
            VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

        VkRenderPassCreateInfo create_info{};
        create_info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        create_info.attachmentCount = 1;
        create_info.pAttachments = &color_attachment;
        create_info.subpassCount = 1;
        create_info.pSubpasses = &subpass;
        create_info.dependencyCount = 1;
        create_info.pDependencies = &dependency;

        return vk_ok(vkCreateRenderPass(device, &create_info, nullptr, &overlay_render_pass),
                     "vkCreateRenderPass(overlay)", error);
    }

    bool init_imgui_backend(std::string& error) {
        if (!imgui_context_created) {
            error = "ImGui context not created";
            return false;
        }
        if (imgui_vulkan_initialized) {
            return true;
        }

        ImGui_ImplVulkan_InitInfo info{};
        info.ApiVersion = VK_API_VERSION_1_3;
        info.Instance = instance;
        info.PhysicalDevice = physical_device;
        info.Device = device;
        info.QueueFamily = graphics_family;
        info.Queue = graphics_queue;
        info.DescriptorPool = VK_NULL_HANDLE;
        info.DescriptorPoolSize = 64;
        info.MinImageCount = 2;
        info.ImageCount = static_cast<uint32_t>(std::max<std::size_t>(2, swapchain_images.size()));
        info.PipelineInfoMain.RenderPass = overlay_render_pass;
        info.PipelineInfoMain.Subpass = 0;
        info.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
        info.UseDynamicRendering = false;

        if (!ImGui_ImplVulkan_Init(&info)) {
            error = "ImGui_ImplVulkan_Init failed";
            return false;
        }
        imgui_vulkan_initialized = true;
        refresh_ui_texture_descriptors();
        return true;
    }

    bool init_imgui(std::string& error) {
        if (!imgui_context_created) {
            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.LogFilename = nullptr;
            ImGui::StyleColorsDark();
            add_default_ui_font(io);
            imgui_context_created = true;
        }

        if (!imgui_sdl_initialized) {
            auto* window = static_cast<SDL_Window*>(platform->native_window());
            if (window == nullptr || !ImGui_ImplSDL3_InitForVulkan(window)) {
                error = "ImGui_ImplSDL3_InitForVulkan failed";
                return false;
            }
            imgui_sdl_initialized = true;
        }

        return init_imgui_backend(error);
    }

    void shutdown_imgui() {
        if (imgui_vulkan_initialized) {
            ImGui_ImplVulkan_Shutdown();
            imgui_vulkan_initialized = false;
        }
        if (imgui_sdl_initialized) {
            ImGui_ImplSDL3_Shutdown();
            imgui_sdl_initialized = false;
        }
        if (imgui_context_created) {
            ImGui::DestroyContext();
            imgui_context_created = false;
        }
        imgui_frame_active = false;
    }

    bool begin_ui_frame() {
        if (!imgui_context_created || !imgui_vulkan_initialized) {
            return false;
        }
        if (imgui_frame_active) {
            ImGui::Render();
            imgui_frame_active = false;
        }
        ImGui_ImplVulkan_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        imgui_frame_active = true;
        return true;
    }

    bool create_swapchain(std::string& error) {
        if (!msaa_selected) {
            msaa_samples = choose_msaa_samples(msaa_request);
            msaa_selected = true;
        }
        int width = 0;
        int height = 0;
        platform->get_window_size(width, height);
        if (width <= 0 || height <= 0) {
            width = 1920;
            height = 1080;
        }

        const SwapchainSupport support = query_swapchain_support(physical_device, surface);
        if (!support.adequate()) {
            error = "swapchain support became inadequate";
            return false;
        }

        const VkSurfaceFormatKHR format = choose_surface_format(support.formats);
        const VkPresentModeKHR present_mode = choose_present_mode(support.present_modes, vsync);
        const VkExtent2D extent = choose_extent(support.capabilities, width, height);

        uint32_t image_count = support.capabilities.minImageCount + 1;
        if (support.capabilities.maxImageCount > 0 &&
            image_count > support.capabilities.maxImageCount) {
            image_count = support.capabilities.maxImageCount;
        }

        VkSwapchainCreateInfoKHR create_info{};
        create_info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
        create_info.surface = surface;
        create_info.minImageCount = image_count;
        create_info.imageFormat = format.format;
        create_info.imageColorSpace = format.colorSpace;
        create_info.imageExtent = extent;
        create_info.imageArrayLayers = 1;
        create_info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        create_info.preTransform = support.capabilities.currentTransform;
        create_info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        create_info.presentMode = present_mode;
        create_info.clipped = VK_TRUE;
        create_info.oldSwapchain = VK_NULL_HANDLE;

        std::array<uint32_t, 2> family_indices{graphics_family, present_family};
        if (graphics_family != present_family) {
            create_info.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
            create_info.queueFamilyIndexCount = 2;
            create_info.pQueueFamilyIndices = family_indices.data();
        } else {
            create_info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        }

        if (!vk_ok(vkCreateSwapchainKHR(device, &create_info, nullptr, &swapchain),
                   "vkCreateSwapchainKHR", error)) {
            return false;
        }

        swapchain_format = format.format;
        swapchain_extent = extent;

        uint32_t actual_image_count = 0;
        vkGetSwapchainImagesKHR(device, swapchain, &actual_image_count, nullptr);
        swapchain_images.resize(actual_image_count);
        vkGetSwapchainImagesKHR(device, swapchain, &actual_image_count, swapchain_images.data());

        image_views.resize(swapchain_images.size());
        for (std::size_t i = 0; i < swapchain_images.size(); ++i) {
            VkImageViewCreateInfo view_info{};
            view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            view_info.image = swapchain_images[i];
            view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
            view_info.format = swapchain_format;
            view_info.components = {VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
                                    VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY};
            view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            view_info.subresourceRange.baseMipLevel = 0;
            view_info.subresourceRange.levelCount = 1;
            view_info.subresourceRange.baseArrayLayer = 0;
            view_info.subresourceRange.layerCount = 1;

            if (!vk_ok(vkCreateImageView(device, &view_info, nullptr, &image_views[i]),
                       "vkCreateImageView", error)) {
                return false;
            }
        }

        if (!create_render_pass(error)) {
            return false;
        }
        if (!create_overlay_render_pass(error)) {
            return false;
        }
        if (!create_graphics_pipeline(error)) {
            return false;
        }
        if (!create_skinned_pipeline(error)) {
            return false;
        }
        if (!create_sky_pipeline(error)) {
            return false;
        }
        if (!create_depth_resources(error)) {
            return false;
        }

        framebuffers.resize(image_views.size());
        for (std::size_t i = 0; i < image_views.size(); ++i) {
            const std::array<VkImageView, 3> attachments{
                msaa_samples == VK_SAMPLE_COUNT_1_BIT ? image_views[i] : msaa_color_view,
                depth_view, image_views[i]};
            VkFramebufferCreateInfo framebuffer_info{};
            framebuffer_info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            framebuffer_info.renderPass = render_pass;
            framebuffer_info.attachmentCount = msaa_samples == VK_SAMPLE_COUNT_1_BIT
                                                   ? 2u
                                                   : static_cast<uint32_t>(attachments.size());
            framebuffer_info.pAttachments = attachments.data();
            framebuffer_info.width = swapchain_extent.width;
            framebuffer_info.height = swapchain_extent.height;
            framebuffer_info.layers = 1;

            if (!vk_ok(vkCreateFramebuffer(device, &framebuffer_info, nullptr, &framebuffers[i]),
                       "vkCreateFramebuffer", error)) {
                return false;
            }
        }

        overlay_framebuffers.resize(image_views.size(), VK_NULL_HANDLE);
        for (std::size_t i = 0; i < image_views.size(); ++i) {
            VkFramebufferCreateInfo framebuffer_info{};
            framebuffer_info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            framebuffer_info.renderPass = overlay_render_pass;
            framebuffer_info.attachmentCount = 1;
            framebuffer_info.pAttachments = &image_views[i];
            framebuffer_info.width = swapchain_extent.width;
            framebuffer_info.height = swapchain_extent.height;
            framebuffer_info.layers = 1;

            if (!vk_ok(vkCreateFramebuffer(device, &framebuffer_info, nullptr,
                                           &overlay_framebuffers[i]),
                       "vkCreateFramebuffer(overlay)", error)) {
                return false;
            }
        }

        images_in_flight.assign(swapchain_images.size(), VK_NULL_HANDLE);

        VkSemaphoreCreateInfo semaphore_info{};
        semaphore_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        render_finished.resize(swapchain_images.size(), VK_NULL_HANDLE);
        for (auto& semaphore : render_finished) {
            if (!vk_ok(vkCreateSemaphore(device, &semaphore_info, nullptr, &semaphore),
                       "vkCreateSemaphore(render_finished)", error)) {
                return false;
            }
        }

        log::info("Swapchain: {}x{}, {} images, format {}", swapchain_extent.width,
                  swapchain_extent.height, actual_image_count, static_cast<int>(swapchain_format));
        return true;
    }

    void cleanup_swapchain() {
        if (device == VK_NULL_HANDLE) {
            return;
        }
        if (imgui_vulkan_initialized) {
            clear_ui_texture_descriptors();
            ImGui_ImplVulkan_Shutdown();
            imgui_vulkan_initialized = false;
        }
        // Keep the Dear ImGui frame alive across swapchain recreation. NewFrame()
        // has already been called this frame; clearing this flag without calling
        // Render() makes the next NewFrame() assert. The frame is ended later in
        // draw() once the new backend has been initialized.

        for (const VkFramebuffer framebuffer : overlay_framebuffers) {
            if (framebuffer != VK_NULL_HANDLE) {
                vkDestroyFramebuffer(device, framebuffer, nullptr);
            }
        }
        overlay_framebuffers.clear();

        for (const VkFramebuffer framebuffer : framebuffers) {
            vkDestroyFramebuffer(device, framebuffer, nullptr);
        }
        framebuffers.clear();

        destroy_depth_resources();

        for (const VkImageView view : image_views) {
            vkDestroyImageView(device, view, nullptr);
        }
        image_views.clear();

        for (const VkSemaphore semaphore : render_finished) {
            if (semaphore != VK_NULL_HANDLE) {
                vkDestroySemaphore(device, semaphore, nullptr);
            }
        }
        render_finished.clear();

        if (sky_pipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(device, sky_pipeline, nullptr);
            sky_pipeline = VK_NULL_HANDLE;
        }
        if (graphics_pipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(device, graphics_pipeline, nullptr);
            graphics_pipeline = VK_NULL_HANDLE;
        }
        if (skinned_pipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(device, skinned_pipeline, nullptr);
            skinned_pipeline = VK_NULL_HANDLE;
        }
        if (render_pass != VK_NULL_HANDLE) {
            vkDestroyRenderPass(device, render_pass, nullptr);
            render_pass = VK_NULL_HANDLE;
        }
        if (overlay_render_pass != VK_NULL_HANDLE) {
            vkDestroyRenderPass(device, overlay_render_pass, nullptr);
            overlay_render_pass = VK_NULL_HANDLE;
        }
        if (swapchain != VK_NULL_HANDLE) {
            vkDestroySwapchainKHR(device, swapchain, nullptr);
            swapchain = VK_NULL_HANDLE;
        }
        swapchain_images.clear();
        images_in_flight.clear();
    }

    bool recreate_swapchain(std::string& error) {
        vkDeviceWaitIdle(device);
        cleanup_swapchain();
        if (!create_swapchain(error)) {
            return false;
        }
        return init_imgui_backend(error);
    }

    bool draw(float red, float green, float blue) {
        if (device == VK_NULL_HANDLE) {
            return false;
        }

        int width = 0;
        int height = 0;
        platform->get_window_size(width, height);
        if (width <= 0 || height <= 0) {
            return true; // minimised
        }

        if (swapchain == VK_NULL_HANDLE || static_cast<uint32_t>(width) != swapchain_extent.width ||
            static_cast<uint32_t>(height) != swapchain_extent.height) {
            std::string error;
            if (!recreate_swapchain(error)) {
                log::error("Swapchain recreate failed: {}", error);
                return false;
            }
        }
        if (swapchain == VK_NULL_HANDLE) {
            return true;
        }

        std::string error;
        if (!vk_ok(vkWaitForFences(device, 1, &in_flight_fences[current_frame], VK_TRUE,
                                   std::numeric_limits<uint64_t>::max()),
                   "vkWaitForFences", error)) {
            log::error("{}", error);
            return false;
        }

        uint32_t image_index = 0;
        const VkResult acquire =
            vkAcquireNextImageKHR(device, swapchain, std::numeric_limits<uint64_t>::max(),
                                  image_available[current_frame], VK_NULL_HANDLE, &image_index);

        if (acquire == VK_ERROR_OUT_OF_DATE_KHR) {
            if (!recreate_swapchain(error)) {
                log::error("Swapchain recreate failed: {}", error);
                return false;
            }
            return true;
        }
        if (acquire != VK_SUCCESS && acquire != VK_SUBOPTIMAL_KHR) {
            log::error("vkAcquireNextImageKHR failed (VkResult {})", static_cast<int>(acquire));
            return false;
        }

        if (images_in_flight[image_index] != VK_NULL_HANDLE) {
            vkWaitForFences(device, 1, &images_in_flight[image_index], VK_TRUE,
                            std::numeric_limits<uint64_t>::max());
        }
        vkResetFences(device, 1, &in_flight_fences[current_frame]);
        images_in_flight[image_index] = in_flight_fences[current_frame];

        VkCommandBuffer command_buffer = command_buffers[current_frame];
        vkResetCommandBuffer(command_buffer, 0);
        update_light_matrix();

        VkCommandBufferBeginInfo begin_info{};
        begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        if (!vk_ok(vkBeginCommandBuffer(command_buffer, &begin_info), "vkBeginCommandBuffer",
                   error)) {
            log::error("{}", error);
            return false;
        }

        if (shadow_pipeline != VK_NULL_HANDLE && world_bounds_valid && scene_visible) {
            VkClearValue shadow_clear{};
            shadow_clear.depthStencil.depth = 1.0f;
            shadow_clear.depthStencil.stencil = 0;
            VkRenderPassBeginInfo shadow_begin{};
            shadow_begin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
            shadow_begin.renderPass = shadow_render_pass;
            shadow_begin.framebuffer = shadow_framebuffer;
            shadow_begin.renderArea.extent = {shadow_size, shadow_size};
            shadow_begin.clearValueCount = 1;
            shadow_begin.pClearValues = &shadow_clear;
            vkCmdBeginRenderPass(command_buffer, &shadow_begin, VK_SUBPASS_CONTENTS_INLINE);

            VkViewport shadow_viewport{};
            shadow_viewport.width = static_cast<float>(shadow_size);
            shadow_viewport.height = static_cast<float>(shadow_size);
            shadow_viewport.minDepth = 0.0f;
            shadow_viewport.maxDepth = 1.0f;
            VkRect2D shadow_scissor{};
            shadow_scissor.extent = {shadow_size, shadow_size};
            vkCmdSetViewport(command_buffer, 0, 1, &shadow_viewport);
            vkCmdSetScissor(command_buffer, 0, 1, &shadow_scissor);
            vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_pipeline);

            const auto draw_shadow_mesh = [&](const GpuMesh& mesh) {
                if (mesh.index_count == 0) {
                    return;
                }
                const VkDeviceSize offset = 0;
                vkCmdBindVertexBuffers(command_buffer, 0, 1, &mesh.vertex_buffer, &offset);
                vkCmdBindIndexBuffer(command_buffer, mesh.index_buffer, 0, VK_INDEX_TYPE_UINT32);
                PushConstants constants{glm::mat4(1.0f), light_view_proj};
                vkCmdPushConstants(command_buffer, pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT, 0,
                                   sizeof(constants), &constants);
                vkCmdDrawIndexed(command_buffer, mesh.index_count, 1, 0, 0, 0);
            };
            if (use_world_chunks) {
                for (const WorldChunk& chunk : world_chunks) {
                    draw_shadow_mesh(chunk.mesh);
                }
            } else {
                draw_shadow_mesh(world_mesh);
            }
            vkCmdEndRenderPass(command_buffer);
        }

        std::array<VkClearValue, 2> clear_values{};
        clear_values[0].color.float32[0] = red;
        clear_values[0].color.float32[1] = green;
        clear_values[0].color.float32[2] = blue;
        clear_values[0].color.float32[3] = 1.0f;
        clear_values[1].depthStencil.depth = 1.0f;
        clear_values[1].depthStencil.stencil = 0;

        VkRenderPassBeginInfo render_begin{};
        render_begin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        render_begin.renderPass = render_pass;
        render_begin.framebuffer = framebuffers[image_index];
        render_begin.renderArea.offset = {0, 0};
        render_begin.renderArea.extent = swapchain_extent;
        render_begin.clearValueCount = static_cast<uint32_t>(clear_values.size());
        render_begin.pClearValues = clear_values.data();

        vkCmdBeginRenderPass(command_buffer, &render_begin, VK_SUBPASS_CONTENTS_INLINE);

        VkViewport viewport{};
        viewport.x = 0.0f;
        viewport.y = 0.0f;
        viewport.width = static_cast<float>(swapchain_extent.width);
        viewport.height = static_cast<float>(swapchain_extent.height);
        viewport.minDepth = 0.0f;
        viewport.maxDepth = 1.0f;

        VkRect2D scissor{};
        scissor.offset = {0, 0};
        scissor.extent = swapchain_extent;

        const uint32_t zero_dynamic_offset = 0;
        vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, graphics_pipeline);
        if (material_descriptor_set != VK_NULL_HANDLE) {
            vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    pipeline_layout, 0, 1, &material_descriptor_set, 1,
                                    &zero_dynamic_offset);
        }
        vkCmdSetViewport(command_buffer, 0, 1, &viewport);
        vkCmdSetScissor(command_buffer, 0, 1, &scissor);

        const float sky_aspect = static_cast<float>(swapchain_extent.width) /
                                 static_cast<float>(std::max(1u, swapchain_extent.height));
        const float sky_yaw = glm::radians(camera.yaw_degrees);
        const float sky_pitch = glm::radians(camera.pitch_degrees);
        const glm::vec3 sky_forward{std::cos(sky_pitch) * std::cos(sky_yaw),
                                    std::cos(sky_pitch) * std::sin(sky_yaw), std::sin(sky_pitch)};
        glm::vec3 sky_right = glm::cross(sky_forward, glm::vec3{0.0f, 0.0f, 1.0f});
        if (glm::length(sky_right) < 0.0001f) {
            sky_right = {0.0f, 1.0f, 0.0f};
        }
        sky_right = glm::normalize(sky_right);
        const glm::vec3 sky_up = glm::normalize(glm::cross(sky_right, sky_forward));
        glm::vec3 sky_dir{sun.direction.x, sun.direction.y, sun.direction.z};
        if (glm::length(sky_dir) < 0.0001f) {
            sky_dir = {0.0f, 0.0f, 1.0f};
        }
        sky_dir = glm::normalize(sky_dir);
        SkyPushConstants sky_push;
        sky_push.forward_tan = {sky_forward.x, sky_forward.y, sky_forward.z,
                                std::tan(glm::radians(camera.fov_degrees) * 0.5f)};
        sky_push.right_aspect = {sky_right.x, sky_right.y, sky_right.z, sky_aspect};
        sky_push.up = {sky_up.x, sky_up.y, sky_up.z, 0.0f};
        sky_push.sun_direction = {sky_dir.x, sky_dir.y, sky_dir.z, sun.intensity};
        sky_push.sun_color = {sun.color.x, sun.color.y, sun.color.z, 0.0f};
        sky_push.sky_ambient = {sun.ambient.x, sun.ambient.y, sun.ambient.z, 0.0f};
        if (sky_pipeline != VK_NULL_HANDLE) {
            vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, sky_pipeline);
            vkCmdPushConstants(command_buffer, pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT, 0,
                               sizeof(sky_push), &sky_push);
            vkCmdDraw(command_buffer, 3, 1, 0, 0);
        }

        // Restore the world pipeline and descriptor set after the sky pass.
        vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, graphics_pipeline);
        if (material_descriptor_set != VK_NULL_HANDLE) {
            vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    pipeline_layout, 0, 1, &material_descriptor_set, 1,
                                    &zero_dynamic_offset);
        }

        auto draw_mesh = [&](const GpuMesh& mesh, const glm::mat4& model,
                             const glm::mat4& view_proj) {
            if (mesh.index_count == 0) {
                return;
            }
            const VkDeviceSize offset = 0;
            vkCmdBindVertexBuffers(command_buffer, 0, 1, &mesh.vertex_buffer, &offset);
            vkCmdBindIndexBuffer(command_buffer, mesh.index_buffer, 0, VK_INDEX_TYPE_UINT32);
            PushConstants constants{model, view_proj};
            vkCmdPushConstants(command_buffer, pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT, 0,
                               sizeof(constants), &constants);
            vkCmdDrawIndexed(command_buffer, mesh.index_count, 1, 0, 0, 0);
        };

        const float aspect = static_cast<float>(swapchain_extent.width) /
                             static_cast<float>(std::max(1u, swapchain_extent.height));
        const glm::vec3 eye{camera.position.x, camera.position.y, camera.position.z};
        const float yaw = glm::radians(camera.yaw_degrees);
        const float pitch = glm::radians(camera.pitch_degrees);
        const glm::vec3 forward{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw),
                                std::sin(pitch)};
        const glm::mat4 view = glm::lookAt(eye, eye + forward, glm::vec3{0.0f, 0.0f, 1.0f});
        glm::mat4 projection =
            glm::perspective(glm::radians(camera.fov_degrees), aspect, 0.05f, 5000.0f);
        projection[1][1] *= -1.0f; // Vulkan NDC has Y down
        if (scene_visible) {
            const glm::mat4 view_proj = projection * view;
            if (use_world_chunks) {
                for (const WorldChunk& chunk : world_chunks) {
                    const glm::vec3 chunk_center = (chunk.bounds_min + chunk.bounds_max) * 0.5f;
                    const float chunk_radius =
                        glm::length((chunk.bounds_max - chunk.bounds_min) * 0.5f);
                    const bool near_camera =
                        glm::distance(eye, chunk_center) <= chunk_radius + 2048.0f;
                    if (near_camera ||
                        aabb_visible(view_proj, chunk.bounds_min, chunk.bounds_max)) {
                        draw_mesh(chunk.mesh, glm::mat4(1.0f), view_proj);
                    }
                }
            } else {
                draw_mesh(world_mesh, glm::mat4(1.0f), view_proj);
            }
            if (effect_mesh.index_count > 0) {
                draw_mesh(effect_mesh, glm::mat4(1.0f), view_proj);
            }
        }

        if (scene_visible && skinned_pipeline != VK_NULL_HANDLE && skinned_mesh.index_count > 0 &&
            !skinned_players.empty() && material_descriptor_set != VK_NULL_HANDLE) {
            VkPipeline skinned = skinned_pipeline;
            vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, skinned);
            const glm::mat4 skinned_view_proj = projection * view;
            for (std::size_t i = 0; i < skinned_players.size(); ++i) {
                const RenderSkinnedPlayer& player = skinned_players[i];
                if (player.joints.empty()) {
                    continue;
                }
                glm::mat4 model =
                    glm::translate(glm::mat4(1.0f), glm::vec3{player.position.x, player.position.y,
                                                              player.position.z});
                model = glm::rotate(model, glm::radians(player.yaw_degrees),
                                    glm::vec3{0.0f, 0.0f, 1.0f});
                model = glm::scale(model, glm::vec3{std::max(player.scale, 0.01f)});
                PushConstants constants{model, skinned_view_proj};
                vkCmdPushConstants(command_buffer, pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT, 0,
                                   sizeof(constants), &constants);
                const uint32_t dynamic_offset = static_cast<uint32_t>(i * kSkinPaletteStride);
                vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                        pipeline_layout, 0, 1, &material_descriptor_set, 1,
                                        &dynamic_offset);
                const VkDeviceSize vertex_offset = 0;
                vkCmdBindVertexBuffers(command_buffer, 0, 1, &skinned_mesh.vertex_buffer,
                                       &vertex_offset);
                vkCmdBindIndexBuffer(command_buffer, skinned_mesh.index_buffer, 0,
                                     VK_INDEX_TYPE_UINT32);
                vkCmdDrawIndexed(command_buffer, skinned_mesh.index_count, 1, 0, 0, 0);
            }
            vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, graphics_pipeline);
            vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    pipeline_layout, 0, 1, &material_descriptor_set, 1,
                                    &zero_dynamic_offset);
        }

        if (scene_visible) {
            for (const RenderSkinnedPlayer& player : skinned_players) {
                if (player.weapon_slot <= 0 || player.weapon_slot >= 3) {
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
                draw_mesh(weapon, weapon_matrix, projection * view);
            }
        }

        // First-person viewmodel: clear depth and render with its own FOV.
        if (viewmodel_visible) {
            VkClearAttachment depth_clear{};
            depth_clear.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
            depth_clear.clearValue.depthStencil.depth = 1.0f;
            depth_clear.clearValue.depthStencil.stencil = 0;
            VkClearRect clear_rect{};
            clear_rect.rect = render_begin.renderArea;
            clear_rect.baseArrayLayer = 0;
            clear_rect.layerCount = 1;
            vkCmdClearAttachments(command_buffer, 1, &depth_clear, 1, &clear_rect);

            glm::mat4 viewmodel_projection =
                glm::perspective(glm::radians(viewmodel.fov_degrees), aspect, 0.01f, 100.0f);
            viewmodel_projection[1][1] *= -1.0f;
            glm::mat4 viewmodel_model = glm::translate(
                glm::mat4(1.0f),
                glm::vec3{viewmodel.position.x, viewmodel.position.y, viewmodel.position.z});
            viewmodel_model =
                glm::rotate(viewmodel_model, glm::radians(viewmodel.rotation_degrees.z),
                            glm::vec3{0.0f, 0.0f, 1.0f});
            viewmodel_model =
                glm::rotate(viewmodel_model, glm::radians(viewmodel.rotation_degrees.y),
                            glm::vec3{0.0f, 1.0f, 0.0f});
            viewmodel_model =
                glm::rotate(viewmodel_model, glm::radians(viewmodel.rotation_degrees.x),
                            glm::vec3{1.0f, 0.0f, 0.0f});
            const float model_scale = std::max(viewmodel.scale, 0.001f);
            viewmodel_model = glm::scale(viewmodel_model,
                                         glm::vec3{viewmodel.mirrored ? -model_scale : model_scale,
                                                   model_scale, model_scale});
            draw_mesh(viewmodel_mesh, viewmodel_model, viewmodel_projection);
        }

        vkCmdEndRenderPass(command_buffer);

        const bool render_ui = imgui_frame_active;
        if (render_ui) {
            ImGui::Render();
            imgui_frame_active = false;
        }

        if (overlay_render_pass != VK_NULL_HANDLE && overlay_framebuffers.size() > image_index) {
            VkRenderPassBeginInfo ui_begin{};
            ui_begin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
            ui_begin.renderPass = overlay_render_pass;
            ui_begin.framebuffer = overlay_framebuffers[image_index];
            ui_begin.renderArea.offset = {0, 0};
            ui_begin.renderArea.extent = swapchain_extent;
            ui_begin.clearValueCount = 0;
            ui_begin.pClearValues = nullptr;

            vkCmdBeginRenderPass(command_buffer, &ui_begin, VK_SUBPASS_CONTENTS_INLINE);
            if (render_ui && imgui_vulkan_initialized) {
                ImDrawData* draw_data = ImGui::GetDrawData();
                if (draw_data != nullptr) {
                    ImGui_ImplVulkan_RenderDrawData(draw_data, command_buffer);
                }
            }
            vkCmdEndRenderPass(command_buffer);
        }

        vkEndCommandBuffer(command_buffer);

        VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo submit_info{};
        submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit_info.waitSemaphoreCount = 1;
        submit_info.pWaitSemaphores = &image_available[current_frame];
        submit_info.pWaitDstStageMask = &wait_stage;
        submit_info.commandBufferCount = 1;
        submit_info.pCommandBuffers = &command_buffer;
        submit_info.signalSemaphoreCount = 1;
        submit_info.pSignalSemaphores = &render_finished[image_index];

        if (!vk_ok(vkQueueSubmit(graphics_queue, 1, &submit_info, in_flight_fences[current_frame]),
                   "vkQueueSubmit", error)) {
            log::error("{}", error);
            return false;
        }

        VkPresentInfoKHR present_info{};
        present_info.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        present_info.waitSemaphoreCount = 1;
        present_info.pWaitSemaphores = &render_finished[image_index];
        present_info.swapchainCount = 1;
        present_info.pSwapchains = &swapchain;
        present_info.pImageIndices = &image_index;

        const VkResult present = vkQueuePresentKHR(present_queue, &present_info);

        const bool needs_recreate = present == VK_ERROR_OUT_OF_DATE_KHR ||
                                    present == VK_SUBOPTIMAL_KHR || acquire == VK_SUBOPTIMAL_KHR;
        current_frame = (current_frame + 1) % kFramesInFlight;

        if (needs_recreate) {
            std::string recreate_error;
            if (!recreate_swapchain(recreate_error)) {
                log::error("Swapchain recreate failed: {}", recreate_error);
                return false;
            }
        } else if (present != VK_SUCCESS) {
            log::error("vkQueuePresentKHR failed (VkResult {})", static_cast<int>(present));
            return false;
        }

        return true;
    }

    void cleanup() {
        if (device != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(device);
            destroy_ui_textures();
            shutdown_imgui();

            for (auto& semaphore : image_available) {
                if (semaphore != VK_NULL_HANDLE) {
                    vkDestroySemaphore(device, semaphore, nullptr);
                    semaphore = VK_NULL_HANDLE;
                }
            }
            for (auto& fence : in_flight_fences) {
                if (fence != VK_NULL_HANDLE) {
                    vkDestroyFence(device, fence, nullptr);
                    fence = VK_NULL_HANDLE;
                }
            }

            cleanup_swapchain();
            destroy_world_chunks();
            destroy_gpu_mesh(world_mesh);
            destroy_gpu_mesh(effect_mesh);
            destroy_gpu_mesh(viewmodel_mesh);
            destroy_gpu_mesh(skinned_mesh);
            for (GpuMesh& weapon : world_weapon_meshes) {
                destroy_gpu_mesh(weapon);
            }

            if (command_pool != VK_NULL_HANDLE) {
                vkDestroyCommandPool(device, command_pool, nullptr);
                command_pool = VK_NULL_HANDLE;
            }
            command_buffers.clear();

            destroy_shadow_resources();
            destroy_material_resources();
            if (material_descriptor_layout != VK_NULL_HANDLE) {
                vkDestroyDescriptorSetLayout(device, material_descriptor_layout, nullptr);
                material_descriptor_layout = VK_NULL_HANDLE;
            }

            if (pipeline_layout != VK_NULL_HANDLE) {
                vkDestroyPipelineLayout(device, pipeline_layout, nullptr);
                pipeline_layout = VK_NULL_HANDLE;
            }

            vkDestroyDevice(device, nullptr);
            device = VK_NULL_HANDLE;
        }

        if (debug_messenger != VK_NULL_HANDLE && instance != VK_NULL_HANDLE) {
            const auto destroy_messenger = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
            if (destroy_messenger != nullptr) {
                destroy_messenger(instance, debug_messenger, nullptr);
            }
            debug_messenger = VK_NULL_HANDLE;
        }
        validation_enabled = false;

        if (surface != VK_NULL_HANDLE && instance != VK_NULL_HANDLE && platform != nullptr) {
            platform->destroy_vulkan_surface(instance, surface_raw);
            surface = VK_NULL_HANDLE;
            surface_raw = 0;
        }
        if (instance != VK_NULL_HANDLE) {
            vkDestroyInstance(instance, nullptr);
            instance = VK_NULL_HANDLE;
        }

        physical_device = VK_NULL_HANDLE;
        graphics_queue = VK_NULL_HANDLE;
        present_queue = VK_NULL_HANDLE;
        device_name.clear();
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

    const bool ok = impl_->create_instance(error) && impl_->create_surface(error) &&
                    impl_->pick_physical_device(error) && impl_->create_device(error) &&
                    impl_->create_command_pool(error) && impl_->create_sync_objects(error) &&
                    impl_->create_material_descriptor_layout(error) &&
                    impl_->create_pipeline_layout(error) && impl_->create_material_texture(error) &&
                    impl_->create_shadow_resources(error) && impl_->create_shadow_pipeline(error) &&
                    impl_->create_test_meshes(error) && impl_->create_swapchain(error) &&
                    impl_->init_imgui(error);

    if (!ok) {
        log::error("Vulkan init failed: {}", error);
        impl_->cleanup();
        return false;
    }

    return true;
}

void Renderer::shutdown() {
    if (impl_) {
        impl_->cleanup();
        impl_.reset();
    }
}

void Renderer::set_viewmodel(const RenderViewmodel& viewmodel) {
    if (impl_) {
        impl_->viewmodel = viewmodel;
    }
}

void Renderer::set_camera(const RenderCamera& camera) {
    if (impl_) {
        impl_->camera = camera;
    }
}

void Renderer::set_sun(const RenderSun& sun) {
    if (impl_) {
        impl_->sun = sun;
    }
}

void Renderer::set_shadow_quality(int quality) {
    if (impl_) {
        impl_->set_shadow_quality(quality);
    }
}

void Renderer::set_msaa_samples(int samples) {
    if (impl_) {
        impl_->set_msaa_samples(samples);
    }
}
void Renderer::set_vsync(bool enabled) {
    if (impl_) {
        impl_->set_vsync(enabled);
    }
}

void Renderer::set_effect_mesh(const RenderMesh& mesh) {
    if (impl_) {
        impl_->set_effect_mesh(mesh);
    }
}

void Renderer::set_world_chunks(std::span<const RenderChunk> chunks) {
    if (impl_) {
        impl_->set_world_chunks(chunks);
    }
}

Renderer::UiTextureHandle Renderer::create_ui_texture(const std::string& path, std::string& error) {
    return impl_ ? impl_->create_ui_texture(path, error) : 0;
}

std::uint64_t Renderer::ui_texture_id(UiTextureHandle handle) const {
    return impl_ ? impl_->ui_texture_id(handle) : 0;
}

void Renderer::set_viewmodel_mesh(const RenderMesh& mesh) {
    if (impl_) {
        impl_->set_viewmodel_mesh(mesh);
    }
}

void Renderer::set_skinned_model(const RenderSkinnedModel& model) {
    if (impl_) {
        impl_->set_skinned_model(model);
    }
}

void Renderer::set_skinned_players(std::span<const RenderSkinnedPlayer> players) {
    if (impl_) {
        impl_->set_skinned_players(players);
    }
}

void Renderer::set_world_weapon_model(int slot, const RenderMesh& mesh) {
    if (impl_) {
        impl_->set_world_weapon_model(slot, mesh);
    }
}

void Renderer::set_world_mesh(const RenderMesh& mesh) {
    if (impl_) {
        impl_->set_world_mesh(mesh);
    }
}

void Renderer::set_world_boxes(std::span<const RenderBox> boxes) {
    if (impl_) {
        impl_->set_world_boxes(boxes);
    }
}

void Renderer::set_scene_visible(bool visible) {
    if (impl_) {
        impl_->scene_visible = visible;
    }
}

void Renderer::set_viewmodel_visible(bool visible) {
    if (impl_) {
        impl_->viewmodel_visible = visible;
    }
}

bool Renderer::draw(float r, float g, float b) {
    return impl_ ? impl_->draw(r, g, b) : false;
}

bool Renderer::begin_ui_frame() {
    return impl_ ? impl_->begin_ui_frame() : false;
}

bool Renderer::ui_available() const {
    return impl_ && impl_->imgui_context_created && impl_->imgui_vulkan_initialized;
}

bool Renderer::valid() const {
    return impl_ && impl_->device != VK_NULL_HANDLE && impl_->swapchain != VK_NULL_HANDLE;
}

const std::string& Renderer::device_name() const {
    static const std::string empty;
    return impl_ ? impl_->device_name : empty;
}

} // namespace ose
