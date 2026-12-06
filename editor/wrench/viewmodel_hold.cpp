#include "editor/wrench/viewmodel_hold.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace ose::editor {
namespace {

using json = nlohmann::json;

void read(const json& side, const char* key, std::array<float, 3>& out) {
    if (const auto it = side.find(key); it != side.end() && it->is_array() && it->size() == 3) {
        for (std::size_t i = 0; i < 3; ++i) {
            out[i] = (*it)[i].get<float>();
        }
    }
}

} // namespace

std::string hold_path(const std::string& weapon_id, const std::string& sources) {
    return sources + "/viewmodel_holds/" + weapon_id + ".json";
}

bool load_hold(const std::string& path, ViewmodelHold& hold, std::string& error) {
    hold = {};
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return true;
    }
    try {
        std::ifstream in(path);
        const json root = json::parse(in);
        for (auto [key, side] : {std::pair{"r", &hold.right}, std::pair{"l", &hold.left}}) {
            if (const auto it = root.find(key); it != root.end() && it->is_object()) {
                read(*it, "grip", side->grip);
                read(*it, "shoulder", side->shoulder);
            }
        }
        return true;
    } catch (const std::exception& ex) {
        error = path + ": " + ex.what();
        return false;
    }
}

bool save_hold(const std::string& path, const ViewmodelHold& hold, std::string& error) {
    try {
        json root = json::object();
        std::error_code ec;
        if (std::filesystem::exists(path, ec)) {
            std::ifstream in(path);
            root = json::parse(in, nullptr, false);
            if (!root.is_object()) {
                root = json::object();
            }
        }
        for (auto [key, side] : {std::pair{"r", &hold.right}, std::pair{"l", &hold.left}}) {
            json& out = root[key];
            if (!out.is_object()) {
                out = json::object();
            }
            out["grip"] = side->grip;
            out["shoulder"] = side->shoulder;
        }
        std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
        std::ofstream file(path, std::ios::trunc);
        file << root.dump(2) << "\n";
        if (!file) {
            error = "cannot write " + path;
            return false;
        }
        return true;
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }
}

bool start_viewmodel_rebuild(const std::string& weapon_id, std::uintptr_t& process,
                             std::string& error) {
#ifdef _WIN32
    std::filesystem::path blender;
    std::error_code ec;
    for (const char* root : {"ProgramFiles", "ProgramW6432"}) {
        if (const char* base = std::getenv(root)) {
            for (const auto& entry : std::filesystem::directory_iterator(
                     std::filesystem::path(base) / "Blender Foundation", ec)) {
                const auto exe = entry.path() / "blender.exe";
                if (std::filesystem::exists(exe, ec) && (blender.empty() || exe > blender)) {
                    blender = exe;
                }
            }
        }
    }
    if (blender.empty()) {
        error = "Blender is not installed (Program Files\\Blender Foundation)";
        return false;
    }
    const std::string script =
        std::filesystem::absolute(weapon_id == "ak47" ? "tools/blender/build_ak47.py"
                                                      : "tools/blender/build_defaults.py")
            .string();
    std::wstring command = L"\"" + blender.wstring() + L"\" -b --python \"" +
                           std::filesystem::path(script).wstring() + L"\" -- viewmodel " +
                           std::filesystem::path(weapon_id).wstring();
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                        nullptr, &startup, &info)) {
        error = "could not start Blender";
        return false;
    }
    CloseHandle(info.hThread);
    process = reinterpret_cast<std::uintptr_t>(info.hProcess);
    return true;
#else
    (void)weapon_id;
    (void)process;
    error = "rebuild is only implemented on Windows";
    return false;
#endif
}

bool rebuild_running(std::uintptr_t& process, int& exit_code) {
#ifdef _WIN32
    if (process == 0) {
        return false;
    }
    const HANDLE handle = reinterpret_cast<HANDLE>(process);
    if (WaitForSingleObject(handle, 0) == WAIT_TIMEOUT) {
        return true;
    }
    DWORD code = 1;
    GetExitCodeProcess(handle, &code);
    exit_code = static_cast<int>(code);
    CloseHandle(handle);
    process = 0;
    return false;
#else
    (void)process;
    (void)exit_code;
    return false;
#endif
}

} // namespace ose::editor
