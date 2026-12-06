#include "editor/wrench/playtest.h"
#include "editor/wrench/map_tools.h"
#include "editor/wrench/ui_widgets.h"


#include "editor/wrench/assets.h"
#include "editor/wrench/brush_geometry.h"
#include "engine/renderer/icons.h"
#include "editor/wrench/theme.h"
#include "editor/wrench/toolbar.h"

#include <imgui_internal.h>
#include "engine/renderer/material_layers.h"
#include "editor/wrench/compiler.h"
#include "editor/wrench/document.h"
#include "editor/wrench/hub.h"
#include "editor/wrench/interop.h"
#include "editor/wrench/recent.h"
#include "engine/core/log.h"
#include "engine/input/input.h"
#include "engine/movement/movement.h"
#include "engine/platform/platform.h"
#include "engine/renderer/renderer.h"
#include "engine/weapons/weapon_catalog.h"
#include "game/maps/bsp.h"
#include "game/maps/map_geometry.h"
#include "game/maps/wmap_loader.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <format>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>


namespace ose::editor {

[[nodiscard]] std::wstring widen(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    const int size =
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) {
        return {};
    }
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(),
                        size);
    return result;
}

[[nodiscard]] bool start_process(const std::string& executable,
                                 const std::vector<std::string>& arguments, bool new_console,
                                 std::string& error) {
    const std::wstring executable_wide = widen(executable);
    if (executable_wide.empty()) {
        error = "invalid executable path";
        return false;
    }
    std::wstring command_line = L"\"" + executable_wide + L"\"";
    for (const std::string& argument : arguments) {
        if (argument.find('"') != std::string::npos) {
            error = "invalid quote in process argument";
            return false;
        }
        command_line += L" \"" + widen(argument) + L"\"";
    }
    std::vector<wchar_t> buffer(command_line.begin(), command_line.end());
    buffer.push_back(L'\0');

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const DWORD flags = new_console ? CREATE_NEW_CONSOLE : 0;
    if (CreateProcessW(executable_wide.c_str(), buffer.data(), nullptr, nullptr, FALSE, flags,
                       nullptr, nullptr, &startup, &process) == 0) {
        error = "CreateProcessW failed: " + std::to_string(GetLastError());
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}

[[nodiscard]] bool launch_playtest(const std::string& map_path, std::string& error) {
    const std::array<const char*, 3> client_candidates{
        "build/windows-gcc-debug/game/client/openstrike.exe",
        "build/windows-gcc-release/game/client/openstrike.exe", "game/client/openstrike.exe"};
    const std::array<const char*, 2> server_candidates{
        "build/windows-gcc-debug/server/dedicated/openstrike_server.exe",
        "build/windows-gcc-release/server/dedicated/openstrike_server.exe"};

    std::string client_path;
    for (const char* candidate : client_candidates) {
        if (std::filesystem::exists(candidate)) {
            client_path = std::filesystem::absolute(candidate).string();
            break;
        }
    }
    if (client_path.empty()) {
        error = "client executable not found (build it first)";
        return false;
    }

    std::string server_path;
    for (const char* candidate : server_candidates) {
        if (std::filesystem::exists(candidate)) {
            server_path = std::filesystem::absolute(candidate).string();
            break;
        }
    }

    const std::string map = std::filesystem::absolute(map_path).string();
    if (!server_path.empty()) {
        if (!start_process(server_path, {"--port", "27015", "--map", map}, true, error)) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(700));
        if (!start_process(client_path, {"--connect", "127.0.0.1:27015", "--map", map}, false,
                           error)) {
            return false;
        }
        return true;
    }

    if (!start_process(client_path, {"--map", map}, false, error)) {
        return false;
    }
    return true;
}

} // namespace ose::editor
