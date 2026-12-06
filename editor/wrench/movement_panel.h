#pragma once

#include <string>

namespace ose::editor {

// "Movement Lab" window: tune the movement cvars, launch a test game and push changes into it
// live through its control port (27900); shows the player's live speed while you play.
class MovementPanel {
  public:
    void draw(bool& open, float dt);

  private:
    float gravity_ = 800.0f;
    float accelerate_ = 5.5f;
    float friction_ = 5.2f;
    float air_accelerate_ = 12.0f;
    bool auto_bhop_ = false;
    bool enable_bhop_ = false;
    std::string map_ = "default";
    std::string status_;
    float poll_ = 0.0f;
    float speed_ = 0.0f, top_speed_ = 0.0f;
    bool connected_ = false;
    [[nodiscard]] std::string commands() const;
};

} // namespace ose::editor
