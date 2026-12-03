#pragma once

#include "engine/input/input.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ose {

enum class DisplayMode {
    windowed,
    fullscreen,
    fullscreen_windowed,
};

struct DisplayResolution {
    int width = 0;
    int height = 0;
    int refresh_hz = 0;
};

struct PlatformConfig {
    std::string title = "Open-Strike";
    int width = 1920;
    int height = 1080;
    DisplayMode display_mode = DisplayMode::fullscreen_windowed;
    bool vsync = false;
#if defined(OS_RENDERER_VULKAN)
    bool vulkan = true;
#else
    bool vulkan = false;
#endif
};

// SDL3-backed platform layer. SDL types are hidden behind a pimpl so the rest of
// the engine does not depend on SDL headers. Vulkan handles cross this boundary as
// opaque pointers / integers so the header stays Vulkan-independent.
class Platform {
  public:
    Platform();
    ~Platform();

    Platform(const Platform&) = delete;
    Platform& operator=(const Platform&) = delete;

    [[nodiscard]] bool create(const PlatformConfig& config, std::string& error);
    void destroy();

    // Polls events and fills `frame`. Returns false when the application should
    // exit (window close). A true return with frame.quit set means Escape was hit.
    [[nodiscard]] bool poll(InputFrame& frame);

    // Vulkan bridge. `instance` is a VkInstance; `surface` is a VkSurfaceKHR stored
    // as a 64-bit integer. The renderer owns the Vulkan objects.
    [[nodiscard]] std::vector<std::string> vulkan_instance_extensions() const;
    [[nodiscard]] bool create_vulkan_surface(void* instance, uint64_t* surface) const;
    void destroy_vulkan_surface(void* instance, uint64_t surface) const;

    void get_window_size(int& width, int& height) const;
    [[nodiscard]] bool set_display_mode(DisplayMode mode, int width, int height, int refresh_hz,
                                        std::string& error);
    [[nodiscard]] DisplayMode display_mode() const;
    [[nodiscard]] std::vector<DisplayResolution> available_resolutions() const;
    void set_binding(InputAction action, int scancode);
    void unbind(int scancode);
    [[nodiscard]] int binding(InputAction action) const;
    [[nodiscard]] std::string scancode_name(int scancode) const;
    [[nodiscard]] std::string scancode_display_name(int scancode) const;
    [[nodiscard]] int scancode_from_name(std::string_view name) const;
    void clear_bindings();
    void reset_bindings();
    void set_relative_mouse(bool enabled);
    void set_text_input(bool enabled);
    void set_title(const std::string& title);

    // Optional raw SDL_Event forwarding (pointer is `const SDL_Event*`). Used by
    // the editor to feed Dear ImGui's SDL3 backend without leaking SDL into the
    // platform header.
    using EventCallback = void (*)(const void* event);
    void set_event_callback(EventCallback callback);

    // Human-readable name of the active OS keyboard layout (e.g. "fr-FR").
    // Bindings use physical scancodes, so gameplay does not depend on QWERTY.
    [[nodiscard]] const std::string& keyboard_layout_name() const;

    [[nodiscard]] bool valid() const;
    [[nodiscard]] void* native_window() const;
    // Native HWND on Windows (nullptr elsewhere). Used by the Direct3D 11 backend.
    [[nodiscard]] void* native_window_handle() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace ose
