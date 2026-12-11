#include "editor/wrench/model_inspector.h"

#include "editor/wrench/interop.h"
#include "engine/networking/control_server.h"
#include "engine/weapons/weapon_catalog.h"

#include "game/maps/viewmodel_animator.h"
#include "game/viewmodel/sleeves.h"
#include <format>

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <utility>

namespace ose::editor {
namespace {

RenderSkinnedModel to_render(const maps::SkinnedModel& model) {
    RenderSkinnedModel out;
    out.vertices.reserve(model.vertices.size());
    for (const maps::SkinVertex& v : model.vertices) {
        out.vertices.push_back({v.vertex.position, v.vertex.normal, v.vertex.color, v.vertex.u,
                                v.vertex.v, v.vertex.material, v.joints, v.weights});
    }
    out.indices = model.indices;
    return out;
}

bool material_map_exists(const std::string& layer, const char* suffix) {
    for (const char* ext : {".png", ".jpg", ".jpeg", ".tga"}) {
        if (std::filesystem::exists("assets/materials/" + layer + suffix + ext)) {
            return true;
        }
    }
    return false;
}

} // namespace

void ModelInspector::open(const std::string& path, Renderer& renderer, std::string& status) {
    ModelPreview loaded;
    std::string error;
    if (!load_model_preview(path, loaded, error)) {
        status = "Inspector: " + error;
        return;
    }
    preview_ = std::move(loaded);
    first_person_ = path.find("viewmodels") != std::string::npos;
    if (first_person_) {
        maps::SkinnedModel ct_model = preview_.model;
        viewmodel::apply_sleeve_variant(ct_model, viewmodel::Team::ct);
        renderer.set_viewmodel_skinned(to_render(ct_model));
    } else {
        renderer.set_viewmodel_skinned(to_render(preview_.model));
    }
    clip_ = preview_.model.clips.empty() ? -1 : 0;
    // Prefer the idle clip when present.
    for (std::size_t i = 0; i < preview_.model.clips.size(); ++i) {
        const std::string& name = preview_.model.clips[i].name;
        if (name == "idle" || (name.size() > 5 && name.ends_with("_idle"))) { // e.g. "galil_idle"
            clip_ = static_cast<int>(i);
        }
    }
    time_ = 0.0f;
    std::error_code ec;
    stamp_ = std::filesystem::last_write_time(path, ec);
    notice_.clear();
    checks_ = {};
    maps::validate_asset_file(path, checks_);
    weapon_id_ = first_person_ ? std::filesystem::path(path).stem().string() : "";
    const auto weapon = weapon_id_.empty() ? std::nullopt : find_weapon(weapon_id_);
    weapon_origin_ = weapon ? weapon_def(*weapon).viewmodel_origin : std::array<float, 3>{};
    if (std::string hold_error;
        !weapon_id_.empty() && !load_hold(hold_path(weapon_id_), hold_, hold_error)) {
        notice_ = hold_error;
    }
    open_ = true; // viewmodels (assets/models/viewmodels/*) open in the in-game first-person view
    status = "Inspecting " + path;
}

void ModelInspector::close(Renderer& renderer) {
    open_ = false;
    renderer.set_viewmodel_skinned({});
    renderer.set_viewmodel_visible(false);
}

void ModelInspector::poll_reload(Renderer& renderer, float dt) {
    poll_timer_ += dt;
    if (poll_timer_ < 0.5f) {
        return;
    }
    poll_timer_ = 0.0f;
    std::error_code ec;
    const auto stamp = std::filesystem::last_write_time(preview_.path, ec);
    if (ec || stamp == stamp_) {
        return;
    }
    // Keep the selected clip (by name) and time across the reload.
    const std::string clip_name =
        clip_ >= 0 ? preview_.model.clips[static_cast<std::size_t>(clip_)].name : "";
    const float time = time_;
    const bool first_person = first_person_;
    std::string status;
    open(preview_.path, renderer, status);
    if (!open_) {
        notice_ = status;
        return;
    }
    first_person_ = first_person;
    for (std::size_t i = 0; i < preview_.model.clips.size(); ++i) {
        if (preview_.model.clips[i].name == clip_name) {
            clip_ = static_cast<int>(i);
            time_ = time;
        }
    }
    notice_ = "Reloaded (file changed on disk)";
}

std::string ModelInspector::describe() const {
    if (!open_) {
        return R"({"open":false})";
    }
    const auto& m = preview_.model;
    std::string clips;
    for (const auto& c : m.clips) {
        clips += (clips.empty() ? "" : ",") + net::json_quote(c.name);
    }
    std::string sockets;
    if (clip_ >= -1 && preview_.skinned) {
        const auto world =
            maps::sample_bone_world_matrices(m, clip_, time_, maps::ClipPlayback::clamp);
        for (std::size_t i = 0; i < m.joints.size() && i < world.size(); ++i) {
            if (m.joints[i].name.starts_with("socket_")) {
                const auto& w = world[i];
                sockets += std::format(R"({}{}:[{:.4f},{:.4f},{:.4f}])", sockets.empty() ? "" : ",",
                                       net::json_quote(m.joints[i].name), w[12], w[13], w[14]);
            }
        }
    }
    const std::string clip = clip_ >= 0 ? m.clips[static_cast<std::size_t>(clip_)].name : "";
    return std::format(
        R"({{"open":true,"path":{},"skinned":{},"joints":{},"clips":[{}],"clip":{},"time":{:.3f},"playing":{},"first_person":{},"notice":{},"errors":{},"warnings":{},"sockets":{{{}}}}})",
        net::json_quote(preview_.path), preview_.skinned ? "true" : "false", m.joints.size(), clips,
        net::json_quote(clip), time_, playing_ ? "true" : "false", first_person_ ? "true" : "false",
        net::json_quote(notice_), checks_.error_count(), checks_.warning_count(), sockets);
}

bool ModelInspector::select_clip(const std::string& name) {
    for (std::size_t i = 0; i < preview_.model.clips.size(); ++i) {
        if (preview_.model.clips[i].name == name) {
            clip_ = static_cast<int>(i);
            time_ = 0.0f;
            playing_ = false;
            return true;
        }
    }
    return false;
}

// Validator results plus the texture files behind each material (base, normal, ORM).
void ModelInspector::draw_checks() {
    const std::size_t errors = checks_.error_count(), warnings = checks_.warning_count();
    const std::string title =
        errors + warnings == 0
            ? "Checks: all passed###checks"
            : std::format("Checks: {} errors, {} warnings###checks", errors, warnings);
    if (ImGui::CollapsingHeader(title.c_str(), errors > 0 ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
        for (const maps::AssetIssue& issue : checks_.issues) {
            const bool error = issue.severity == maps::AssetSeverity::error;
            ImGui::TextColored(error ? ImVec4{0.97f, 0.32f, 0.29f, 1}
                                     : ImVec4{0.82f, 0.6f, 0.13f, 1},
                               "%s", error ? "error" : "warning");
            ImGui::SameLine();
            ImGui::TextWrapped("%s", issue.message.c_str());
        }
        if (checks_.issues.empty()) {
            ImGui::TextDisabled("Clips, sockets, skinning and budgets are valid.");
        }
    }
    if (!preview_.materials.empty() && ImGui::CollapsingHeader("Textures")) {
        for (const std::string& layer : preview_.materials) {
            ImGui::TextUnformatted(layer.c_str());
            for (const char* suffix : {"", "_normal", "_orm"}) {
                const std::filesystem::path file = "assets/materials/" + layer + suffix + ".png";
                std::error_code ec;
                const auto bytes = std::filesystem::file_size(file, ec);
                ImGui::SameLine();
                if (ec) {
                    ImGui::TextDisabled("%s missing", *suffix ? suffix + 1 : "base");
                } else {
                    ImGui::Text("%s %.0f KB", *suffix ? suffix + 1 : "base",
                                static_cast<double>(bytes) / 1024.0);
                }
            }
        }
    }
}

void ModelInspector::draw_hands() {
    if (weapon_id_.empty() || !ImGui::CollapsingHeader("Hands (grip editor)")) {
        return;
    }
    ImGui::TextWrapped("Move the hands and shoulders (cm, view space: X right, Y forward, Z up), "
                       "then rebuild: Blender re-poses the arms, re-grips the fingers and exports; "
                       "this view reloads by itself.");
    const auto edit = [](const char* label, std::array<float, 3>& metres) {
        std::array<float, 3> cm{metres[0] * 100.0f, metres[1] * 100.0f, metres[2] * 100.0f};
        if (ImGui::DragFloat3(label, cm.data(), 0.1f, -30.0f, 30.0f, "%.1f")) {
            metres = {cm[0] / 100.0f, cm[1] / 100.0f, cm[2] / 100.0f};
        }
    };
    edit("Right hand", hold_.right.grip);
    edit("Right shoulder", hold_.right.shoulder);
    edit("Left hand", hold_.left.grip);
    edit("Left shoulder", hold_.left.shoulder);
    const bool busy = rebuild_ != 0;
    ImGui::BeginDisabled(busy);
    const bool save = ImGui::Button("Save");
    ImGui::SameLine();
    const bool rebuild = ImGui::Button("Save && Rebuild in Blender");
    ImGui::SameLine();
    if (ImGui::Button("Reset")) {
        hold_ = {};
    }
    ImGui::EndDisabled();
    if (save || rebuild) {
        std::string error;
        const std::string path = hold_path(weapon_id_);
        if (!save_hold(path, hold_, error)) {
            notice_ = error;
        } else if (rebuild && !start_viewmodel_rebuild(weapon_id_, rebuild_, error)) {
            notice_ = error;
        } else {
            notice_ = rebuild ? "Rebuilding " + weapon_id_ + " in Blender (about a minute)..."
                              : "Saved " + path;
        }
    }
    if (busy) {
        ImGui::TextDisabled("Blender is rebuilding...");
    }
}

void ModelInspector::draw(Renderer& renderer, float dt) {
    if (!open_) {
        return;
    }
    if (int code = 0; rebuild_ != 0 && !rebuild_running(rebuild_, code)) {
        notice_ = code == 0 ? "Rebuild finished: reloading"
                            : "Rebuild failed (Blender exit code " + std::to_string(code) + ")";
        poll_timer_ = 1.0f;
    }
    poll_reload(renderer, dt);
    const maps::SkinnedModel& model = preview_.model;
    const float duration =
        clip_ >= 0 ? model.clips[static_cast<std::size_t>(clip_)].duration : 0.0f;
    if (playing_ && duration > 0.0f) {
        time_ += dt * speed_;
        if (time_ > duration) {
            time_ = loop_ ? std::fmod(time_, duration) : duration;
        }
    }
    if (auto_spin_) {
        yaw_ = std::fmod(yaw_ + dt * 30.0f, 360.0f);
    }

    bool keep_open = true;
    ImGui::SetNextWindowSize({360.0f, 560.0f}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Model Inspector", &keep_open)) {
        ImGui::TextWrapped("%s", preview_.path.c_str());
        if (ImGui::Button("Open in Blender")) {
            std::string error;
            const std::string source = blender_source_for(preview_.path);
            notice_ =
                open_external(preview_.path, ExternalTool::blender, error)
                    ? (source.empty() ? "Blender: importing the exported model (no .blend source)"
                                      : "Blender: opening " + source)
                    : error;
        }
        ImGui::SameLine();
        if (ImGui::Button("Reload")) {
            stamp_ = {};
            poll_timer_ = 1.0f;
        }
        if (!notice_.empty()) {
            ImGui::TextDisabled("%s", notice_.c_str());
        }
        ImGui::Separator();
        const auto size = [&](std::size_t i) {
            return preview_.bounds_max[i] - preview_.bounds_min[i];
        };
        ImGui::Text("%s  |  %zu triangles  |  %zu vertices",
                    preview_.skinned ? "Skinned" : "Static", preview_.triangles,
                    model.vertices.size());
        ImGui::Text("Size: %.3f x %.3f x %.3f m", size(0), size(1), size(2));

        if (ImGui::CollapsingHeader("Materials", ImGuiTreeNodeFlags_DefaultOpen)) {
            for (const std::string& layer : preview_.materials) {
                const bool normal = material_map_exists(layer, "_normal");
                const bool orm = material_map_exists(layer, "_orm");
                ImGui::BulletText("%s", layer.c_str());
                ImGui::SameLine();
                ImGui::TextDisabled("normal %s  orm %s", normal ? "yes" : "-", orm ? "yes" : "-");
            }
        }
        if (preview_.skinned && ImGui::CollapsingHeader("Skeleton")) {
            ImGui::Text("%zu joints (limit 64)", model.joints.size());
            const std::function<void(int)> tree = [&](int parent) {
                for (std::size_t i = 0; i < model.joints.size(); ++i) {
                    if (model.joints[i].parent != parent) {
                        continue;
                    }
                    if (ImGui::TreeNodeEx(model.joints[i].name.c_str(),
                                          ImGuiTreeNodeFlags_DefaultOpen)) {
                        tree(static_cast<int>(i));
                        ImGui::TreePop();
                    }
                }
            };
            tree(-1);
        }
        if (preview_.skinned &&
            ImGui::CollapsingHeader("Animations", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (ImGui::Selectable("(bind pose)", clip_ < 0)) {
                clip_ = -1;
                time_ = 0.0f;
            }
            for (std::size_t i = 0; i < model.clips.size(); ++i) {
                char label[160];
                std::snprintf(label, sizeof(label), "%s  (%.2f s)", model.clips[i].name.c_str(),
                              model.clips[i].duration);
                if (ImGui::Selectable(label, clip_ == static_cast<int>(i))) {
                    clip_ = static_cast<int>(i);
                    time_ = 0.0f;
                }
            }
            if (clip_ >= 0) {
                if (ImGui::Button(playing_ ? "Pause" : "Play")) {
                    playing_ = !playing_;
                }
                ImGui::SameLine();
                ImGui::Checkbox("Loop", &loop_);
                ImGui::SliderFloat("Time", &time_, 0.0f, std::max(duration, 0.001f), "%.2f s");
                ImGui::SliderFloat("Speed", &speed_, 0.05f, 2.0f, "%.2fx");
            }
        }
        if (ImGui::CollapsingHeader("View", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Checkbox("First person (as in game)", &first_person_);
            if (first_person_) {
                ImGui::SliderFloat("viewmodel_fov", &fov_, 54.0f, 68.0f, "%.0f");
                ImGui::SliderFloat("viewmodel_offset_x", &offset_.x, -2.5f, 2.5f, "%.1f");
                ImGui::SliderFloat("viewmodel_offset_y", &offset_.y, -2.0f, 2.0f, "%.1f");
                ImGui::SliderFloat("viewmodel_offset_z", &offset_.z, -2.0f, 2.0f, "%.1f");
                if (ImGui::Button("Reset (game defaults)")) {
                    fov_ = viewmodel::kClassicViewmodelFov;
                    offset_ = {};
                }
            } else {
                ImGui::SliderFloat("Orbit", &yaw_, -180.0f, 180.0f, "%.0f deg");
                ImGui::SliderFloat("Pitch", &pitch_, -80.0f, 80.0f, "%.0f deg");
                ImGui::Checkbox("Auto spin", &auto_spin_);
            }
        }
        draw_checks();
        draw_hands();
        if (preview_.skinned && ImGui::CollapsingHeader("Sockets")) {
            // Marker bones (socket_muzzle, socket_eject, ...) at the current frame, model space.
            const auto world =
                maps::sample_bone_world_matrices(model, clip_, time_, maps::ClipPlayback::clamp);
            bool any = false;
            for (std::size_t i = 0; i < model.joints.size() && i < world.size(); ++i) {
                if (model.joints[i].name.starts_with("socket_")) {
                    any = true;
                    ImGui::BulletText("%s  (%.3f, %.3f, %.3f) m", model.joints[i].name.c_str(),
                                      world[i][12], world[i][13], world[i][14]);
                }
            }
            if (!any) {
                ImGui::TextDisabled("No socket_* bones in this model.");
            }
        }
    }
    ImGui::End();
    if (!keep_open) {
        close(renderer);
        return;
    }

    RenderViewmodel view;
    if (first_person_) {
        auto palette = maps::sample_skin_palette(model, clip_, time_, maps::ClipPlayback::clamp);
        maps::to_first_person_view(palette);
        renderer.set_viewmodel_joints(palette);
        view.fov_degrees = viewmodel::vertical_fov_from_4x3(fov_);
        view.position = viewmodel::authored_viewmodel_position(weapon_origin_, offset_);
    } else {
        renderer.set_viewmodel_joints(model_preview_palette(preview_, clip_, time_, yaw_, pitch_));
        view.fov_degrees = 50.0f;
    }
    renderer.set_viewmodel(view);
    renderer.set_viewmodel_visible(true);
}

} // namespace ose::editor
