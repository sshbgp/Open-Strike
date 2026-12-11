#pragma once

#include "editor/wrench/model_preview.h"
#include "editor/wrench/viewmodel_hold.h"
#include "engine/renderer/renderer.h"
#include "game/maps/asset_validation.h"
#include "game/viewmodel/viewmodel_controller.h"

#include <array>
#include <filesystem>
#include <string>

namespace ose::editor {

// "Model Inspector" window: stats, materials, skeleton and animation playback of a GLB, previewed
// in the 3D viewport through the renderer's viewmodel pass (same skinning as the game).
class ModelInspector {
  public:
    void open(const std::string& path, Renderer& renderer, std::string& status);
    // Draws the window and updates the preview; call once per frame.
    void draw(Renderer& renderer, float dt);
    [[nodiscard]] bool is_open() const {
        return open_;
    }
    // Automation (control port): JSON state, and clip/time control.
    [[nodiscard]] std::string describe() const;
    [[nodiscard]] bool select_clip(const std::string& name); // pauses at time 0
    void set_time(float seconds) {
        time_ = seconds;
        playing_ = false;
    }
    void set_playing(bool playing) {
        playing_ = playing;
    }

  private:
    void close(Renderer& renderer);
    // Reloads when the file changed on disk (e.g. re-exported from Blender), keeping the clip.
    void poll_reload(Renderer& renderer, float dt);

    ModelPreview preview_;
    bool open_ = false;
    std::filesystem::file_time_type stamp_{};
    float poll_timer_ = 0.0f;
    std::string notice_; // "Reloaded ..." / errors, shown in the window
    // Grip editor (viewmodels): hand/shoulder offsets saved for the Blender build.
    std::string weapon_id_;
    ViewmodelHold hold_;
    std::uintptr_t rebuild_ = 0;
    void draw_hands();
    void draw_checks();
    maps::AssetValidationReport checks_; // asset validator result for the open file
    int clip_ = -1;
    float time_ = 0.0f;
    float speed_ = 1.0f;
    bool playing_ = true;
    bool loop_ = true;
    float yaw_ = 35.0f;
    float pitch_ = 15.0f;
    bool auto_spin_ = false;
    // First person: the viewmodel exactly as the game shows it (same mapping, FOV and offsets).
    bool first_person_ = false;
    float fov_ = viewmodel::kClassicViewmodelFov;
    viewmodel::ViewmodelOffsets offset_;
    std::array<float, 3> weapon_origin_{};
};

} // namespace ose::editor
