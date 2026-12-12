#include "game/maps/asset_validation.h"

#include "game/maps/gltf_loader.h"
#include "game/maps/map_geometry.h"
#include "game/maps/omap.h"
#include "game/maps/skinned_gltf.h"
#include "game/maps/viewmodel_animator.h"
#include "game/maps/wmap_loader.h"

#include <cgltf.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <fstream>
#include <set>
#include <string_view>

namespace ose::maps {
namespace {

using json = nlohmann::json;

[[nodiscard]] std::string lower_copy(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

[[nodiscard]] bool has_extension(const std::filesystem::path& path, std::string_view ext) {
    return lower_copy(path.extension().string()) == ext;
}

[[nodiscard]] bool check_finite_geometry(const GeometryMesh& mesh, std::string& error) {
    if (mesh.vertices.empty() || mesh.indices.empty()) {
        error = "mesh has no vertices or indices";
        return false;
    }
    for (const GeometryVertex& vertex : mesh.vertices) {
        if (!is_finite(vertex.position) || !is_finite(vertex.normal) || !std::isfinite(vertex.u) ||
            !std::isfinite(vertex.v)) {
            error = "mesh contains non-finite vertex data";
            return false;
        }
    }
    for (const std::uint32_t index : mesh.indices) {
        if (index >= mesh.vertices.size()) {
            error = "mesh index is out of range";
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool geometry_bounds(const GeometryMesh& mesh, Vec3& min, Vec3& max) {
    if (mesh.vertices.empty()) {
        return false;
    }
    min = mesh.vertices.front().position;
    max = min;
    for (const GeometryVertex& vertex : mesh.vertices) {
        min = {std::min(min.x, vertex.position.x), std::min(min.y, vertex.position.y),
               std::min(min.z, vertex.position.z)};
        max = {std::max(max.x, vertex.position.x), std::max(max.y, vertex.position.y),
               std::max(max.z, vertex.position.z)};
    }
    return true;
}

[[nodiscard]] bool geometry_bounds(const SkinnedModel& model, Vec3& min, Vec3& max) {
    if (model.vertices.empty()) {
        return false;
    }
    min = model.vertices.front().vertex.position;
    max = min;
    for (const SkinVertex& vertex : model.vertices) {
        min = {std::min(min.x, vertex.vertex.position.x), std::min(min.y, vertex.vertex.position.y),
               std::min(min.z, vertex.vertex.position.z)};
        max = {std::max(max.x, vertex.vertex.position.x), std::max(max.y, vertex.vertex.position.y),
               std::max(max.z, vertex.vertex.position.z)};
    }
    return true;
}

void validate_scale(const std::filesystem::path& path, const Vec3& min, const Vec3& max,
                    AssetValidationReport& report) {
    const Vec3 extent = max - min;
    const float longest = std::max({extent.x, extent.y, extent.z});
    if (!is_finite(extent) || longest <= 0.01f || longest > 10000.0f) {
        report.add(AssetSeverity::error, path.generic_string(), "suspicious model scale/extent");
        return;
    }
    const std::string name = lower_copy(path.stem().string());
    const bool character = name.starts_with("sk_") || path.parent_path().filename() == "characters";
    // Skinned GLBs load in metres (1-2.5 m); older sk_ assets were authored in game units.
    const bool metres_ok = extent.z >= 1.0f && extent.z <= 2.5f;
    const bool units_ok = extent.z >= 30.0f && extent.z <= 300.0f;
    if (character && !metres_ok && !units_ok) {
        report.add(AssetSeverity::warning, path.generic_string(),
                   "character height is outside 1-2.5 m (30-300 units)");
    }
}

void validate_images(const std::filesystem::path& path, const cgltf_data& data,
                     AssetValidationReport& report) {
    const std::filesystem::path parent = path.parent_path();
    for (cgltf_size i = 0; i < data.images_count; ++i) {
        const cgltf_image& image = data.images[i];
        if (image.buffer_view != nullptr || image.uri == nullptr) {
            continue;
        }
        const std::string uri{image.uri};
        if (uri.starts_with("data:")) {
            continue;
        }
        const std::filesystem::path resolved = parent / uri;
        if (!std::filesystem::exists(resolved)) {
            report.add(AssetSeverity::error, path.generic_string(),
                       "missing image: " + resolved.generic_string());
        }
    }
}

// Gameplay characters (assets/models/characters): the client attaches weapons to weapon_socket
// and drives these clips from the movement state; idle/run are required, the rest fall back.
void validate_character(const std::filesystem::path& path, const SkinnedModel& model,
                        AssetValidationReport& report) {
    if (find_joint(model, "weapon_socket") < 0) {
        report.add(AssetSeverity::error, path.generic_string(),
                   "character has no weapon_socket joint (parent it to the right hand)");
    }
    const auto has_clip = [&](std::string_view name) {
        return std::ranges::any_of(
            model.clips, [&](const AnimationClip& c) { return lower_copy(c.name) == name; });
    };
    for (const char* required : {"idle", "run"}) {
        if (!has_clip(required)) {
            report.add(AssetSeverity::error, path.generic_string(),
                       std::string{"missing required character clip: "} + required);
        }
    }
    for (const char* optional : {"walk", "crouch_idle", "crouch_walk", "jump", "fall", "land",
                                 "death", "fire", "reload"}) {
        if (!has_clip(optional)) {
            report.add(AssetSeverity::warning, path.generic_string(),
                       std::string{"missing character clip (falls back to idle): "} + optional);
        }
    }
}

// Per-role triangle budgets keep a full server of players at competitive frame rates.
void validate_budget(const std::filesystem::path& path, std::size_t index_count,
                     AssetValidationReport& report) {
    const auto folder = path.parent_path().filename().string();
    const std::size_t budget = folder == "characters"   ? 40000u
                               : folder == "viewmodels" ? 30000u
                               : folder == "weapons"    ? 15000u
                                                        : 100000u;
    if (index_count / 3 > budget) {
        report.add(AssetSeverity::warning, path.generic_string(),
                   std::to_string(index_count / 3) + " triangles exceeds the " + folder +
                       " budget of " + std::to_string(budget));
    }
}

void validate_model(const std::filesystem::path& path, AssetValidationReport& report) {
    cgltf_options options{};
    cgltf_data* data = nullptr;
    const cgltf_result parsed = cgltf_parse_file(&options, path.string().c_str(), &data);
    if (parsed != cgltf_result_success) {
        report.add(AssetSeverity::error, path.generic_string(), "cannot parse glTF/GLB");
        return;
    }
    const cgltf_result loaded = cgltf_load_buffers(&options, data, path.string().c_str());
    if (loaded != cgltf_result_success) {
        cgltf_free(data);
        report.add(AssetSeverity::error, path.generic_string(), "cannot load glTF buffers");
        return;
    }
    validate_images(path, *data, report);
    const bool skinned = data->skins_count > 0;
    const unsigned joint_count = skinned ? static_cast<unsigned>(data->skins[0].joints_count) : 0u;
    cgltf_free(data);

    if (skinned && joint_count > 64) {
        report.add(AssetSeverity::error, path.generic_string(),
                   "skeleton exceeds the 64-joint GPU skinning limit");
    }

    if (skinned) {
        SkinnedModel model;
        std::string error;
        if (!load_skinned_gltf(path.string(), model, error)) {
            report.add(AssetSeverity::error, path.generic_string(), error);
            return;
        }
        if (model.joints.empty()) {
            report.add(AssetSeverity::error, path.generic_string(), "skeleton has no joints");
        }
        for (const SkinJoint& joint : model.joints) {
            if (joint.parent < -1 || joint.parent >= static_cast<int>(model.joints.size())) {
                report.add(AssetSeverity::error, path.generic_string(),
                           "joint parent index is invalid");
                break;
            }
        }
        for (const SkinVertex& vertex : model.vertices) {
            float weight_sum = 0.0f;
            for (std::size_t i = 0; i < 4; ++i) {
                weight_sum += vertex.weights[i];
                if (vertex.weights[i] > 0.0f && vertex.joints[i] >= model.joints.size()) {
                    report.add(AssetSeverity::error, path.generic_string(),
                               "skin weight references an invalid joint");
                    return;
                }
            }
            if (weight_sum <= 0.0001f) {
                report.add(AssetSeverity::error, path.generic_string(),
                           "skinned vertex has no bone weights");
                break;
            }
        }
        Vec3 min{};
        Vec3 max{};
        if (geometry_bounds(model, min, max)) {
            validate_scale(path, min, max, report);
        }
        validate_budget(path, model.indices.size(), report);
        // Blender's exporter puts unweighted vertices on a static "neutral_bone"; they stay at the
        // bind pose while the mesh animates and stretch long triangles across the screen.
        if (const int neutral = find_joint(model, "neutral_bone"); neutral >= 0) {
            std::size_t stuck = 0;
            for (const SkinVertex& v : model.vertices) {
                for (std::size_t k = 0; k < 4; ++k) {
                    stuck +=
                        v.weights[k] > 0.0f && static_cast<int>(v.joints[k]) == neutral ? 1 : 0;
                }
            }
            if (stuck > 0) {
                report.add(AssetSeverity::error, path.generic_string(),
                           std::to_string(stuck) +
                               " vertices have no bone weights (exported on neutral_bone); "
                               "weight them before export");
            }
        }
        if (path.parent_path().filename() == "characters") {
            validate_character(path, model, report);
        }
        if (path.parent_path().filename() == "viewmodels") {
            // Animated viewmodel rig: idle is required, the other actions are optional.
            const auto clips = find_viewmodel_clips(model, path.stem().string());
            // Melee rigs have no magazine: no socket_magazine and no magazine bone.
            const bool melee = std::ranges::none_of(model.joints, [](const SkinJoint& j) {
                return j.name == "socket_magazine" || j.name.starts_with("magazine");
            });
            for (std::size_t i = 0; i < kCoreViewmodelActions; ++i) {
                // reload_empty falls back to reload; melee viewmodels never reload.
                const std::string_view name = kViewmodelClipNames[i];
                const bool optional = name == "reload_empty" || (melee && name == "reload");
                if (clips.index[i] < 0 && !optional) {
                    report.add(i == 0 ? AssetSeverity::error : AssetSeverity::warning,
                               path.generic_string(),
                               std::string{"animated viewmodel has no '"} + kViewmodelClipNames[i] +
                                   "' clip");
                }
            }
        }
        const std::string filename = lower_copy(path.stem().string());
        if (filename.starts_with("vm_")) {
            for (const char* required : {"idle", "walk", "fire", "reload"}) {
                bool found = false;
                for (const AnimationClip& clip : model.clips) {
                    if (lower_copy(clip.name) == required) {
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    report.add(AssetSeverity::error, path.generic_string(),
                               std::string{"missing required viewmodel clip: "} + required);
                }
            }
        }
    } else {
        if (path.parent_path().filename() == "characters") {
            report.add(AssetSeverity::error, path.generic_string(),
                       "character model has no skin (export the armature with the mesh)");
        }
        GeometryMesh mesh;
        std::string error;
        if (!load_gltf_mesh(path.string(), mesh, error)) {
            report.add(AssetSeverity::error, path.generic_string(), error);
            return;
        }
        if (!check_finite_geometry(mesh, error)) {
            report.add(AssetSeverity::error, path.generic_string(), error);
            return;
        }
        Vec3 min{};
        Vec3 max{};
        if (geometry_bounds(mesh, min, max)) {
            validate_scale(path, min, max, report);
        }
        validate_budget(path, mesh.indices.size(), report);
    }
}

void validate_map(const std::filesystem::path& path, AssetValidationReport& report, bool prefab) {
    RuntimeMap map;
    std::string error;
    if (!load_runtime_map(path.string(), map, error)) {
        report.add(AssetSeverity::error, path.generic_string(), error);
        return;
    }
    if (!prefab) {
        for (const std::string& issue : validate_runtime_map(map)) {
            report.add(AssetSeverity::error, path.generic_string(), issue);
        }
        bool has_a = false;
        bool has_b = false;
        for (const MapZone& site : map.bombsites) {
            const std::string property =
                lower_copy(site.property.empty() ? site.name : site.property);
            has_a = has_a || property.find('a') != std::string::npos;
            has_b = has_b || property.find('b') != std::string::npos;
        }
        if ((!has_a || !has_b) && !is_practice_map(map.name, !map.bot_spawns.empty())) {
            report.add(AssetSeverity::warning, path.generic_string(),
                       "map does not define both A and B bombsites");
        }
        if (map.buyzones.empty()) {
            report.add(AssetSeverity::warning, path.generic_string(), "map has no buy zones");
        }
    }
    for (const MapBrush& brush : map.brushes) {
        if (brush.material.find('/') != std::string::npos ||
            brush.material.find('\\') != std::string::npos) {
            const std::filesystem::path material = brush.material;
            if (!std::filesystem::exists(material)) {
                report.add(AssetSeverity::error, path.generic_string(),
                           "missing material/texture: " + brush.material);
            }
        }
    }
    std::set<std::string> checked_models;
    for (const MapProp& prop : map.props) {
        if (prop.model.empty()) {
            report.add(AssetSeverity::error, path.generic_string(), "prop has no model path");
            continue;
        }
        if (!checked_models.insert(prop.model).second) {
            continue;
        }
        if (!std::filesystem::exists(prop.model)) {
            report.add(AssetSeverity::error, path.generic_string(),
                       "missing prop model: " + prop.model);
            continue;
        }
        GeometryMesh mesh;
        std::string prop_error;
        if (!load_gltf_mesh(prop.model, mesh, prop_error)) {
            report.add(AssetSeverity::error, path.generic_string(),
                       "unloadable prop model: " + prop.model + " (" + prop_error + ")");
        }
    }
}

void validate_audio(const std::filesystem::path& path, AssetValidationReport& report) {
    std::ifstream in{path, std::ios::binary};
    std::array<char, 12> header{};
    if (!in.read(header.data(), static_cast<std::streamsize>(header.size())) ||
        std::string_view{header.data(), 4} != "RIFF" ||
        std::string_view{header.data() + 8, 4} != "WAVE") {
        report.add(AssetSeverity::error, path.generic_string(), "not a RIFF/WAVE file");
    }
}

void validate_weapon(const std::filesystem::path& path, AssetValidationReport& report) {
    try {
        std::ifstream in{path};
        json root;
        in >> root;
        if (root.value("format", "") != "openstrike-weapon") {
            report.add(AssetSeverity::error, path.generic_string(),
                       "not an openstrike-weapon document");
            return;
        }
        const std::string viewmodel = root.value("viewmodel", "");
        if (!viewmodel.empty() && !std::filesystem::exists(viewmodel)) {
            report.add(AssetSeverity::error, path.generic_string(),
                       "missing weapon viewmodel: " + viewmodel);
        }
        if (root.value("damage", 0) <= 0 || root.value("magazine", 0) <= 0) {
            report.add(AssetSeverity::error, path.generic_string(),
                       "weapon has invalid damage/magazine values");
        }
    } catch (const std::exception& ex) {
        report.add(AssetSeverity::error, path.generic_string(), ex.what());
    }
}

} // namespace

bool AssetValidationReport::ok() const {
    return error_count() == 0;
}

std::size_t AssetValidationReport::error_count() const {
    return static_cast<std::size_t>(std::count_if(issues.begin(), issues.end(), [](const auto& i) {
        return i.severity == AssetSeverity::error;
    }));
}

std::size_t AssetValidationReport::warning_count() const {
    return static_cast<std::size_t>(std::count_if(issues.begin(), issues.end(), [](const auto& i) {
        return i.severity == AssetSeverity::warning;
    }));
}

void AssetValidationReport::add(AssetSeverity severity, std::string asset, std::string message) {
    issues.push_back({severity, std::move(asset), std::move(message)});
}

void validate_asset_file(const std::filesystem::path& path, AssetValidationReport& report) {
    ++report.scanned;
    if (has_extension(path, ".glb") || has_extension(path, ".gltf")) {
        validate_model(path, report);
    } else if (has_extension(path, ".wmap") || has_extension(path, ".wprefab")) {
        validate_map(path, report, has_extension(path, ".wprefab"));
    } else if (has_extension(path, ".omap")) {
        CompiledMap compiled;
        std::string error;
        if (!load_compiled_map(path.string(), compiled, error)) {
            report.add(AssetSeverity::error, path.generic_string(), error);
        }
    } else if (has_extension(path, ".wav") || has_extension(path, ".ogg")) {
        validate_audio(path, report);
    } else if (has_extension(path, ".osweapon")) {
        validate_weapon(path, report);
    }
}

void validate_asset_tree(const std::filesystem::path& root, AssetValidationReport& report) {
    std::error_code ec;
    if (!std::filesystem::exists(root, ec)) {
        report.add(AssetSeverity::error, root.generic_string(), "asset root does not exist");
        return;
    }
    std::filesystem::recursive_directory_iterator it{root, ec};
    const std::filesystem::recursive_directory_iterator end;
    while (!ec && it != end) {
        if (it->is_regular_file(ec)) {
            validate_asset_file(it->path(), report);
        }
        it.increment(ec);
    }
    if (ec) {
        report.add(AssetSeverity::error, root.generic_string(), ec.message());
    }
}

} // namespace ose::maps
