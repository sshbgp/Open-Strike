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
};

// SDL3-backed platform layer. SDL types are hidden behind a pimpl so the rest of
// the engine does not depend on SDL headers.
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
    [[nodiscard]] int scancode_from_name(std::string_view name, bool layout = false) const;
    void clear_bindings();
    void reset_bindings();
    // Gives an action its default key when the saved config predates it and the key is free.
    void bind_default_if_missing(InputAction action);
    void set_relative_mouse(bool enabled);
    void set_text_input(bool enabled);
    // Automation: synthesize a key press/release by SDL name ("Return", "Tab") or typed text.
    bool inject_key(const std::string& name, bool down);
    void inject_text(const std::string& text);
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
    // False when the window is minimised or another app has focus (used to throttle).
    [[nodiscard]] bool foreground() const;
    [[nodiscard]] void* native_window() const;
    // Native HWND on Windows (nullptr elsewhere). Used by the Direct3D 11 backend.
    [[nodiscard]] void* native_window_handle() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace ose
