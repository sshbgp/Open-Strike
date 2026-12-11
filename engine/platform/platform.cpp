#include "engine/platform/platform.h"

#include "engine/core/clock.h"
#include "engine/core/log.h"

#include <SDL3/SDL.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace ose {
namespace {

void apply_default_bindings(std::array<int, SDL_SCANCODE_COUNT>& bindings) {
    bindings.fill(-1);
    const auto bind = [&](SDL_Scancode scancode, InputAction action) {
        bindings[static_cast<std::size_t>(scancode)] = static_cast<int>(action);
    };
    bind(SDL_SCANCODE_W, InputAction::forward);
    bind(SDL_SCANCODE_UP, InputAction::forward);
    bind(SDL_SCANCODE_S, InputAction::back);
    bind(SDL_SCANCODE_DOWN, InputAction::back);
    bind(SDL_SCANCODE_A, InputAction::left);
    bind(SDL_SCANCODE_LEFT, InputAction::left);
    bind(SDL_SCANCODE_D, InputAction::right);
    bind(SDL_SCANCODE_RIGHT, InputAction::right);
    bind(SDL_SCANCODE_SPACE, InputAction::jump);
    bind(SDL_SCANCODE_LCTRL, InputAction::crouch);
    bind(SDL_SCANCODE_RCTRL, InputAction::crouch);
    bind(SDL_SCANCODE_LSHIFT, InputAction::walk);
    bind(SDL_SCANCODE_RSHIFT, InputAction::walk);
    bind(SDL_SCANCODE_R, InputAction::reload);
    bind(SDL_SCANCODE_E, InputAction::use);
    bind(SDL_SCANCODE_B, InputAction::buy);
    bind(SDL_SCANCODE_T, InputAction::training);
    bind(SDL_SCANCODE_1, InputAction::slot_primary);
    bind(SDL_SCANCODE_2, InputAction::slot_secondary);
    bind(SDL_SCANCODE_3, InputAction::slot_melee);
    bind(SDL_SCANCODE_4, InputAction::slot_grenade);
    bind(SDL_SCANCODE_F, InputAction::inspect);
    bind(SDL_SCANCODE_G, InputAction::drop);
    bind(SDL_SCANCODE_Q, InputAction::quick_switch);
    bind(SDL_SCANCODE_TAB, InputAction::scoreboard);
    bind(SDL_SCANCODE_GRAVE, InputAction::console);
    bind(SDL_SCANCODE_RETURN, InputAction::chat);
}

[[nodiscard]] std::string detect_keyboard_layout() {
#if defined(_WIN32)
    const HKL layout = GetKeyboardLayout(0);
    const LANGID lang = LOWORD(reinterpret_cast<ULONG_PTR>(layout));

    wchar_t name[LOCALE_NAME_MAX_LENGTH]{};
    std::string result = "unknown";
    const int length =
        GetLocaleInfoW(MAKELCID(lang, SORT_DEFAULT), LOCALE_SNAME, name, LOCALE_NAME_MAX_LENGTH);
    if (length > 0) {
        char utf8[LOCALE_NAME_MAX_LENGTH * 4]{};
        const int bytes = WideCharToMultiByte(CP_UTF8, 0, name, -1, utf8,
                                              static_cast<int>(sizeof(utf8)), nullptr, nullptr);
        if (bytes > 0) {
            result = utf8;
        }
    }

    wchar_t klid[16]{};
    if (GetKeyboardLayoutNameW(klid) != 0) {
        char klid_utf8[32]{};
        const int bytes = WideCharToMultiByte(
            CP_UTF8, 0, klid, -1, klid_utf8, static_cast<int>(sizeof(klid_utf8)), nullptr, nullptr);
        if (bytes > 0) {
            result += " (";
            result += klid_utf8;
            result += ")";
        }
    }
    return result;
#else
    if (const char* lc_all = std::getenv("LC_ALL")) {
        return lc_all;
    }
    if (const char* lang = std::getenv("LANG")) {
        return lang;
    }
    return "unknown";
#endif
}

[[nodiscard]] std::string normalized_key_name(std::string_view name) {
    std::string result;
    for (unsigned char c : name) {
        if (c == ' ' || c == '_' || c == '-') {
            continue;
        }
        result.push_back(static_cast<char>(std::tolower(c)));
    }
    return result;
}

} // namespace

struct Platform::Impl {
    SDL_Window* window = nullptr;
    bool initialized = false;
    bool relative_mouse = false;
    bool text_input = false;
    bool quit = false;
    DisplayMode display_mode = DisplayMode::windowed;
    std::string keyboard_layout = "unknown";
    Platform::EventCallback event_callback = nullptr;

    std::array<int, SDL_SCANCODE_COUNT> bindings{};
    std::array<bool, static_cast<std::size_t>(InputAction::count)> down{};
    std::array<bool, static_cast<std::size_t>(InputAction::count)> pressed{};
    std::array<bool, static_cast<std::size_t>(InputAction::count)> released{};

    Impl() {
        apply_default_bindings(bindings);
    }

    [[nodiscard]] ButtonState button(int action) const {
        const auto a = static_cast<std::size_t>(action);
        return ButtonState{down[a], pressed[a], released[a]};
    }
};

Platform::Platform() = default;

Platform::~Platform() {
    destroy();
}

bool Platform::create(const PlatformConfig& config, std::string& error) {
    destroy();
    impl_ = std::make_unique<Impl>();

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        error = std::string{"SDL_Init failed: "} + SDL_GetError();
        destroy();
        return false;
    }
    impl_->initialized = true;

    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_SYSTEM_SCALE, "0");
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_SPEED_SCALE, "1.0");
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_WARP_MOTION, "0");
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_MODE_CENTER, "1");

    SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;

    impl_->window = SDL_CreateWindow(config.title.c_str(), config.width, config.height, flags);
    if (impl_->window == nullptr) {
        error = std::string{"SDL_CreateWindow failed: "} + SDL_GetError();
        destroy();
        return false;
    }

    if (!set_display_mode(config.display_mode, config.width, config.height, 0, error)) {
        destroy();
        return false;
    }

    impl_->keyboard_layout = detect_keyboard_layout();
    log::info("Platform ready: window {}x{} ({})", config.width, config.height,
              config.display_mode == DisplayMode::fullscreen_windowed
                  ? "borderless fullscreen"
                  : (config.display_mode == DisplayMode::fullscreen ? "fullscreen" : "windowed"));
    log::info("Keyboard layout: {} (movement uses physical key positions; AZERTY = ZQSD)",
              impl_->keyboard_layout);
    return true;
}

void Platform::destroy() {
    if (!impl_) {
        return;
    }
    if (impl_->window != nullptr) {
        SDL_DestroyWindow(impl_->window);
        impl_->window = nullptr;
    }
    if (impl_->initialized) {
        SDL_Quit();
        impl_->initialized = false;
    }
    impl_.reset();
}

bool Platform::poll(InputFrame& frame) {
    frame = InputFrame{};
    if (!impl_ || impl_->window == nullptr) {
        return false;
    }

    frame.timestamp = now_seconds();
    impl_->pressed.fill(false);
    impl_->released.fill(false);
    impl_->quit = false;

    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (impl_->event_callback != nullptr) {
            impl_->event_callback(&event);
        }
        switch (event.type) {
        case SDL_EVENT_QUIT:
            return false;

        case SDL_EVENT_WINDOW_FOCUS_LOST:
            impl_->down.fill(false);
            break;

        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            if (event.key.repeat) {
                break;
            }
            if (event.key.scancode == SDL_SCANCODE_ESCAPE && event.key.down) {
                impl_->quit = true;
                break;
            }
            const int action = impl_->bindings[static_cast<std::size_t>(event.key.scancode)];
            if (action < 0) {
                break;
            }
            const auto a = static_cast<std::size_t>(action);
            const bool is_down = event.key.down;
            if (is_down && !impl_->down[a]) {
                impl_->pressed[a] = true;
            }
            if (!is_down && impl_->down[a]) {
                impl_->released[a] = true;
            }
            impl_->down[a] = is_down;
            break;
        }

        case SDL_EVENT_MOUSE_MOTION:
            frame.mouse_dx += event.motion.xrel;
            frame.mouse_dy += event.motion.yrel;
            break;

        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            if (event.button.button != SDL_BUTTON_LEFT && event.button.button != SDL_BUTTON_RIGHT) {
                break;
            }
            const auto a = static_cast<std::size_t>(
                event.button.button == SDL_BUTTON_LEFT ? InputAction::fire : InputAction::zoom);
            const bool is_down = event.button.down;
            if (is_down && !impl_->down[a]) {
                impl_->pressed[a] = true;
            }
            if (!is_down && impl_->down[a]) {
                impl_->released[a] = true;
            }
            impl_->down[a] = is_down;
            break;
        }

        default:
            break;
        }
    }

    frame.forward = impl_->button(static_cast<int>(InputAction::forward));
    frame.back = impl_->button(static_cast<int>(InputAction::back));
    frame.left = impl_->button(static_cast<int>(InputAction::left));
    frame.right = impl_->button(static_cast<int>(InputAction::right));
    frame.jump = impl_->button(static_cast<int>(InputAction::jump));
    frame.crouch = impl_->button(static_cast<int>(InputAction::crouch));
    frame.walk = impl_->button(static_cast<int>(InputAction::walk));
    frame.fire = impl_->button(static_cast<int>(InputAction::fire));
    frame.reload = impl_->button(static_cast<int>(InputAction::reload));
    frame.use = impl_->button(static_cast<int>(InputAction::use));
    frame.buy = impl_->button(static_cast<int>(InputAction::buy));
    frame.training = impl_->button(static_cast<int>(InputAction::training));
    frame.slot_primary = impl_->button(static_cast<int>(InputAction::slot_primary));
    frame.slot_secondary = impl_->button(static_cast<int>(InputAction::slot_secondary));
    frame.slot_melee = impl_->button(static_cast<int>(InputAction::slot_melee));
    frame.slot_grenade = impl_->button(static_cast<int>(InputAction::slot_grenade));
    frame.inspect = impl_->button(static_cast<int>(InputAction::inspect));
    frame.zoom = impl_->button(static_cast<int>(InputAction::zoom));
    frame.drop = impl_->button(static_cast<int>(InputAction::drop));
    frame.quick_switch = impl_->button(static_cast<int>(InputAction::quick_switch));
    frame.scoreboard = impl_->button(static_cast<int>(InputAction::scoreboard));
    frame.console = impl_->button(static_cast<int>(InputAction::console));
    frame.chat = impl_->button(static_cast<int>(InputAction::chat));
    frame.quit = impl_->quit;
    return true;
}

const std::string& Platform::keyboard_layout_name() const {
    static const std::string unknown = "unknown";
    return impl_ ? impl_->keyboard_layout : unknown;
}

void Platform::get_window_size(int& width, int& height) const {
    width = 0;
    height = 0;
    if (impl_ && impl_->window != nullptr) {
        SDL_GetWindowSizeInPixels(impl_->window, &width, &height);
    }
}

bool Platform::set_display_mode(DisplayMode mode, int width, int height, int refresh_hz,
                                std::string& error) {
    if (!impl_ || impl_->window == nullptr) {
        error = "cannot change display mode without a window";
        return false;
    }

    if (mode == DisplayMode::windowed) {
        SDL_SetWindowFullscreenMode(impl_->window, nullptr);
        if (!SDL_SetWindowFullscreen(impl_->window, false)) {
            error = std::string{"SDL_SetWindowFullscreen(false) failed: "} + SDL_GetError();
            return false;
        }
        SDL_SetWindowBordered(impl_->window, true);
        if (!SDL_SetWindowSize(impl_->window, width, height)) {
            error = std::string{"SDL_SetWindowSize failed: "} + SDL_GetError();
            return false;
        }
        SDL_SetWindowPosition(impl_->window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    } else if (mode == DisplayMode::fullscreen_windowed) {
        SDL_SetWindowFullscreenMode(impl_->window, nullptr);
        if (!SDL_SetWindowFullscreen(impl_->window, true)) {
            error = std::string{"SDL_SetWindowFullscreen(borderless) failed: "} + SDL_GetError();
            return false;
        }
    } else {
        const SDL_DisplayID display = SDL_GetDisplayForWindow(impl_->window);
        SDL_DisplayMode closest{};
        const float refresh = static_cast<float>(std::max(refresh_hz, 0));
        if (SDL_GetClosestFullscreenDisplayMode(display, width, height, refresh, false, &closest)) {
            SDL_SetWindowFullscreenMode(impl_->window, &closest);
        } else {
            SDL_SetWindowFullscreenMode(impl_->window, nullptr);
        }
        if (!SDL_SetWindowFullscreen(impl_->window, true)) {
            error = std::string{"SDL_SetWindowFullscreen(true) failed: "} + SDL_GetError();
            return false;
        }
    }

    SDL_SyncWindow(impl_->window);
    impl_->display_mode = mode;
    log::info("Display mode: {} ({}x{})",
              mode == DisplayMode::fullscreen_windowed
                  ? "fullscreen windowed"
                  : (mode == DisplayMode::fullscreen ? "fullscreen" : "windowed"),
              width, height);
    return true;
}

DisplayMode Platform::display_mode() const {
    return impl_ ? impl_->display_mode : DisplayMode::windowed;
}
std::vector<DisplayResolution> Platform::available_resolutions() const {
    std::vector<DisplayResolution> resolutions;
    if (!impl_ || impl_->window == nullptr) {
        return resolutions;
    }
    const SDL_DisplayID display = SDL_GetDisplayForWindow(impl_->window);
    if (display == 0) {
        return resolutions;
    }

    int count = 0;
    SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(display, &count);
    if (modes != nullptr) {
        for (int i = 0; i < count; ++i) {
            const SDL_DisplayMode* mode = modes[i];
            if (mode != nullptr) {
                resolutions.push_back(
                    {mode->w, mode->h, static_cast<int>(mode->refresh_rate + 0.5f)});
            }
        }
        SDL_free(modes);
    }
    if (const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(display); desktop != nullptr) {
        resolutions.push_back(
            {desktop->w, desktop->h, static_cast<int>(desktop->refresh_rate + 0.5f)});
    }

    std::sort(resolutions.begin(), resolutions.end(),
              [](const DisplayResolution& a, const DisplayResolution& b) {
                  const int area_a = a.width * a.height;
                  const int area_b = b.width * b.height;
                  if (area_a != area_b) {
                      return area_a > area_b;
                  }
                  if (a.width != b.width) {
                      return a.width > b.width;
                  }
                  return a.refresh_hz > b.refresh_hz;
              });
    resolutions.erase(std::unique(resolutions.begin(), resolutions.end(),
                                  [](const DisplayResolution& a, const DisplayResolution& b) {
                                      return a.width == b.width && a.height == b.height &&
                                             a.refresh_hz == b.refresh_hz;
                                  }),
                      resolutions.end());
    return resolutions;
}

void Platform::set_binding(InputAction action, int scancode) {
    if (!impl_ || action == InputAction::count) {
        return;
    }
    const int action_value = static_cast<int>(action);
    for (int& bound : impl_->bindings) {
        if (bound == action_value) {
            bound = -1;
        }
    }
    if (scancode >= 0 && scancode < SDL_SCANCODE_COUNT) {
        impl_->bindings[static_cast<std::size_t>(scancode)] = action_value;
    }
}

int Platform::binding(InputAction action) const {
    if (!impl_ || action == InputAction::count) {
        return -1;
    }
    const int action_value = static_cast<int>(action);
    for (std::size_t i = 0; i < impl_->bindings.size(); ++i) {
        if (impl_->bindings[i] == action_value) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

std::string Platform::scancode_name(int scancode) const {
    if (scancode < 0 || scancode >= SDL_SCANCODE_COUNT) {
        return "Unbound";
    }
    const char* name = SDL_GetScancodeName(static_cast<SDL_Scancode>(scancode));
    return name != nullptr && name[0] != '\0' ? std::string{name} : "Unknown";
}

std::string Platform::scancode_display_name(int scancode) const {
    if (scancode < 0 || scancode >= SDL_SCANCODE_COUNT) {
        return "Unbound";
    }
    const SDL_Keycode key =
        SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(scancode), SDL_KMOD_NONE, false);
    const char* name = SDL_GetKeyName(key);
    if (name == nullptr || name[0] == '\0') {
        return scancode_name(scancode);
    }
    std::string result{name};
    if (result.size() == 1) {
        result[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(result[0])));
    }
    return result;
}

int Platform::scancode_from_name(std::string_view name, bool layout) const {
    if (name.empty()) {
        return -1;
    }
    const std::string text{name};
    // Layout names (CS-style `bind a ...`): the key that types this character on the current
    // layout, so `a` on AZERTY is the key printed A. Saved configs use physical names instead.
    if (layout) {
        const SDL_Keycode key = SDL_GetKeyFromName(text.c_str());
        if (key != SDLK_UNKNOWN) {
            const SDL_Scancode scancode = SDL_GetScancodeFromKey(key, nullptr);
            if (scancode != SDL_SCANCODE_UNKNOWN) {
                return static_cast<int>(scancode);
            }
        }
    }
    const SDL_Scancode direct = SDL_GetScancodeFromName(text.c_str());
    if (direct != SDL_SCANCODE_UNKNOWN) {
        return static_cast<int>(direct);
    }

    const std::string key = normalized_key_name(name);
    const auto alias = [&](std::string_view value, SDL_Scancode scancode) {
        return key == value ? static_cast<int>(scancode) : -1;
    };
    if (const int scancode =
            std::max({alias("grave", SDL_SCANCODE_GRAVE), alias("backtick", SDL_SCANCODE_GRAVE),
                      alias("tilde", SDL_SCANCODE_GRAVE)});
        scancode >= 0) {
        return scancode;
    }
    if (const int scancode =
            std::max({alias("escape", SDL_SCANCODE_ESCAPE), alias("esc", SDL_SCANCODE_ESCAPE)});
        scancode >= 0) {
        return scancode;
    }
    if (const int scancode = alias("space", SDL_SCANCODE_SPACE); scancode >= 0) {
        return scancode;
    }
    if (const int scancode = alias("tab", SDL_SCANCODE_TAB); scancode >= 0) {
        return scancode;
    }
    if (const int scancode =
            std::max({alias("leftshift", SDL_SCANCODE_LSHIFT), alias("lshift", SDL_SCANCODE_LSHIFT),
                      alias("shift", SDL_SCANCODE_LSHIFT)});
        scancode >= 0) {
        return scancode;
    }
    if (const int scancode = std::max(
            {alias("rightshift", SDL_SCANCODE_RSHIFT), alias("rshift", SDL_SCANCODE_RSHIFT)});
        scancode >= 0) {
        return scancode;
    }
    if (const int scancode =
            std::max({alias("leftctrl", SDL_SCANCODE_LCTRL), alias("lctrl", SDL_SCANCODE_LCTRL),
                      alias("leftcontrol", SDL_SCANCODE_LCTRL), alias("ctrl", SDL_SCANCODE_LCTRL),
                      alias("control", SDL_SCANCODE_LCTRL)});
        scancode >= 0) {
        return scancode;
    }
    if (const int scancode =
            std::max({alias("rightctrl", SDL_SCANCODE_RCTRL), alias("rctrl", SDL_SCANCODE_RCTRL)});
        scancode >= 0) {
        return scancode;
    }
    if (const int scancode =
            std::max({alias("leftalt", SDL_SCANCODE_LALT), alias("lalt", SDL_SCANCODE_LALT),
                      alias("alt", SDL_SCANCODE_LALT)});
        scancode >= 0) {
        return scancode;
    }
    if (const int scancode =
            std::max({alias("rightalt", SDL_SCANCODE_RALT), alias("ralt", SDL_SCANCODE_RALT)});
        scancode >= 0) {
        return scancode;
    }
    if (const int scancode =
            std::max({alias("enter", SDL_SCANCODE_RETURN), alias("return", SDL_SCANCODE_RETURN)});
        scancode >= 0) {
        return scancode;
    }
    if (const int scancode = alias("backspace", SDL_SCANCODE_BACKSPACE); scancode >= 0) {
        return scancode;
    }
    if (const int scancode = alias("delete", SDL_SCANCODE_DELETE); scancode >= 0) {
        return scancode;
    }
    return -1;
}

void Platform::unbind(int scancode) {
    if (!impl_ || scancode < 0 || scancode >= SDL_SCANCODE_COUNT) {
        return;
    }
    impl_->bindings[static_cast<std::size_t>(scancode)] = -1;
}

void Platform::clear_bindings() {
    if (impl_) {
        impl_->bindings.fill(-1);
    }
}

void Platform::bind_default_if_missing(InputAction action) {
    if (!impl_ || binding(action) >= 0) {
        return;
    }
    std::array<int, SDL_SCANCODE_COUNT> defaults{};
    defaults.fill(-1);
    apply_default_bindings(defaults);
    const int value = static_cast<int>(action);
    for (std::size_t key = 0; key < defaults.size(); ++key) {
        if (defaults[key] == value && impl_->bindings[key] < 0) {
            impl_->bindings[key] = value;
        }
    }
}

void Platform::reset_bindings() {
    if (impl_) {
        apply_default_bindings(impl_->bindings);
    }
}

bool Platform::inject_key(const std::string& name, bool down) {
    const SDL_Scancode scancode = SDL_GetScancodeFromName(name.c_str());
    if (scancode == SDL_SCANCODE_UNKNOWN) {
        return false;
    }
    SDL_Event event{};
    event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.scancode = scancode;
    event.key.key = SDL_GetKeyFromScancode(scancode, SDL_KMOD_NONE, false);
    event.key.down = down;
    event.key.windowID = impl_ ? SDL_GetWindowID(impl_->window) : 0;
    return SDL_PushEvent(&event);
}

void Platform::inject_text(const std::string& text) {
    SDL_Event event{};
    event.type = SDL_EVENT_TEXT_INPUT;
    event.text.text = text.c_str();
    event.text.windowID = impl_ ? SDL_GetWindowID(impl_->window) : 0;
    SDL_PushEvent(&event); // SDL copies the string for text events
}

void Platform::set_text_input(bool enabled) {
    if (!impl_ || impl_->window == nullptr || impl_->text_input == enabled) {
        return;
    }
    if (enabled) {
        SDL_StartTextInput(impl_->window);
    } else {
        SDL_StopTextInput(impl_->window);
    }
    impl_->text_input = enabled;
}

void Platform::set_relative_mouse(bool enabled) {
    if (!impl_ || impl_->window == nullptr) {
        return;
    }
    if (impl_->relative_mouse == enabled) {
        if (!enabled) {
            SDL_ShowCursor();
        }
        return;
    }
    if (!SDL_SetWindowRelativeMouseMode(impl_->window, enabled)) {
        log::warn("SDL_SetWindowRelativeMouseMode failed: {}", SDL_GetError());
        return;
    }
    if (enabled) {
        SDL_HideCursor();
    } else {
        SDL_ShowCursor();
    }
    impl_->relative_mouse = enabled;
}

void Platform::set_event_callback(EventCallback callback) {
    if (impl_) {
        impl_->event_callback = callback;
    }
}

void Platform::set_title(const std::string& title) {
    if (impl_ && impl_->window != nullptr) {
        SDL_SetWindowTitle(impl_->window, title.c_str());
    }
}

bool Platform::foreground() const {
    if (!impl_ || impl_->window == nullptr) {
        return false;
    }
    const SDL_WindowFlags flags = SDL_GetWindowFlags(impl_->window);
    return (flags & SDL_WINDOW_MINIMIZED) == 0 && (flags & SDL_WINDOW_INPUT_FOCUS) != 0;
}

bool Platform::valid() const {
    return impl_ && impl_->window != nullptr;
}

void* Platform::native_window() const {
    return impl_ ? static_cast<void*>(impl_->window) : nullptr;
}

void* Platform::native_window_handle() const {
#if defined(_WIN32)
    if (!impl_ || impl_->window == nullptr) {
        return nullptr;
    }
    SDL_PropertiesID properties = SDL_GetWindowProperties(impl_->window);
    return SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
#else
    return nullptr;
#endif
}

} // namespace ose
