#include "editor/wrench/interop.h"

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
// clang-format off
#include <windows.h>
#include <shellapi.h>
// clang-format on
#endif

namespace ose::editor {
namespace {

#ifdef _WIN32
[[nodiscard]] std::wstring widen(const std::string& value) {
    if (value.empty()) {
        return {};
    }
    const int size = MultiByteToWideChar(CP_UTF8, 0, value.c_str(), -1, nullptr, 0);
    if (size <= 0) {
        return {};
    }
    std::wstring result(static_cast<std::size_t>(size - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value.c_str(), -1, result.data(), size);
    return result;
}
#endif

#ifdef _WIN32
// Wrench's bundled Blender, else the newest installed under Program Files, else PATH.
[[nodiscard]] std::wstring find_blender() {
    std::error_code ec;
    if (const char* profile = std::getenv("USERPROFILE"); profile != nullptr) {
        const std::filesystem::path bundled =
            std::filesystem::path(profile) / "tools" / "blender-5.3.0" / "blender.exe";
        if (std::filesystem::exists(bundled, ec)) {
            return bundled.wstring();
        }
    }
    std::filesystem::path best;
    for (const char* root : {"ProgramFiles", "ProgramW6432"}) {
        const char* base = std::getenv(root);
        if (base == nullptr) {
            continue;
        }
        const std::filesystem::path foundation = std::filesystem::path(base) / "Blender Foundation";
        for (const auto& entry : std::filesystem::directory_iterator(foundation, ec)) {
            const auto exe = entry.path() / "blender.exe";
            if (std::filesystem::exists(exe, ec) &&
                (best.empty() || entry.path().filename() > best.parent_path().filename())) {
                best = exe;
            }
        }
    }
    return best.empty() ? L"blender.exe" : best.wstring();
}
#endif

} // namespace

std::string blender_source_for(const std::string& asset_path, const std::string& sources) {
    std::string stem = std::filesystem::path(asset_path).stem().string();
    if (std::filesystem::path(asset_path).extension() == ".blend") {
        return asset_path;
    }
    if (stem.ends_with("_dropped")) {
        stem.resize(stem.size() - 8);
    }
    std::error_code ec;
    for (auto it = std::filesystem::recursive_directory_iterator(sources, ec);
         !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        if (it->path().extension() == ".blend" && it->path().stem() == stem) {
            return it->path().generic_string();
        }
    }
    return {};
}

bool open_external(const std::string& path, ExternalTool tool, std::string& error) {
#ifdef _WIN32
    const std::wstring target = widen(path);
    if (target.empty()) {
        error = "empty external asset path";
        return false;
    }
    if (tool == ExternalTool::blender) {
        // Open the editable .blend when there is one; otherwise import the exported file.
        const std::string source = blender_source_for(path);
        std::wstring arguments;
        if (!source.empty()) {
            arguments = L"\"" + widen(std::filesystem::absolute(source).string()) + L"\"";
        } else {
            std::string absolute = std::filesystem::absolute(path).generic_string();
            arguments = L"--python-expr \"import bpy; bpy.ops.wm.read_homefile(use_empty=True); "
                        L"bpy.ops.import_scene.gltf(filepath=r'" +
                        widen(absolute) + L"')\"";
        }
        const std::wstring blender = find_blender();
        const HINSTANCE result = ShellExecuteW(nullptr, L"open", blender.c_str(), arguments.c_str(),
                                               nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<std::intptr_t>(result) <= 32) {
            error = "could not launch Blender";
            return false;
        }
        return true;
    }
    const HINSTANCE result =
        ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<std::intptr_t>(result) <= 32) {
        error = "could not launch the default application";
        return false;
    }
    return true;
#else
    (void)path;
    (void)tool;
    error = "external application launch is only implemented on Windows";
    return false;
#endif
}

bool reveal_in_file_manager(const std::string& path, std::string& error) {
#ifdef _WIN32
    const std::wstring target = widen(path);
    const std::wstring parameters = L"/select,\"" + target + L"\"";
    const HINSTANCE result = ShellExecuteW(nullptr, L"open", L"explorer.exe", parameters.c_str(),
                                           nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<std::intptr_t>(result) <= 32) {
        error = "could not open Explorer";
        return false;
    }
    return true;
#else
    (void)path;
    error = "file manager reveal is only implemented on Windows";
    return false;
#endif
}

bool import_asset(const std::string& source, const std::string& folder, std::string& imported_path,
                  std::string& error) {
    try {
        std::error_code ec;
        if (!std::filesystem::exists(source, ec)) {
            error = "source asset does not exist: " + source;
            return false;
        }
        std::filesystem::create_directories(folder, ec);
        if (ec) {
            error = "cannot create asset folder: " + ec.message();
            return false;
        }
        const std::filesystem::path source_path{source};
        const std::string stem = source_path.stem().string();
        const std::string extension = source_path.extension().string();
        std::filesystem::path destination = std::filesystem::path(folder) / source_path.filename();
        int suffix = 1;
        while (std::filesystem::exists(destination, ec)) {
            destination =
                std::filesystem::path(folder) / (stem + "_" + std::to_string(suffix++) + extension);
        }
        std::filesystem::copy_file(source_path, destination, ec);
        if (ec) {
            error = "cannot import asset: " + ec.message();
            return false;
        }
        imported_path = destination.generic_string();
        return true;
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }
}

} // namespace ose::editor
