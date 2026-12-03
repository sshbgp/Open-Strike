#pragma once

#include <algorithm>

namespace ose::ui {

struct Rect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;

    [[nodiscard]] float right() const {
        return x + w;
    }
    [[nodiscard]] float bottom() const {
        return y + h;
    }
};

// CS2-style HUD anchors on a 16:9-safe screen:
// radar top-left, scores/timer top-centre, kill feed top-right,
// health/armour bottom-left, ammo bottom-right.
[[nodiscard]] inline Rect radar_rect(float width, float height) {
    const float size = std::min(width, height) * 0.175f;
    return {width * 0.014f, height * 0.018f, size, size};
}

[[nodiscard]] inline Rect top_center_rect(float width, float height) {
    const float w = std::min(width * 0.32f, height * 0.58f);
    const float h = height * 0.105f;
    return {(width - w) * 0.5f, height * 0.012f, w, h};
}

[[nodiscard]] inline Rect kill_feed_rect(float width, float height) {
    const float w = std::min(width * 0.32f, height * 0.58f);
    const float h = height * 0.18f;
    return {width - w - width * 0.018f, height * 0.018f, w, h};
}

[[nodiscard]] inline Rect health_rect(float width, float height) {
    const float w = width * 0.085f;
    const float h = height * 0.090f;
    return {width * 0.042f, height - h - height * 0.045f, w, h};
}

[[nodiscard]] inline Rect armor_rect(float width, float height) {
    const float w = width * 0.075f;
    const float h = height * 0.090f;
    const Rect health = health_rect(width, height);
    return {health.right() + width * 0.010f, health.y, w, h};
}

[[nodiscard]] inline Rect ammo_rect(float width, float height) {
    const float w = width * 0.17f;
    const float h = height * 0.10f;
    return {width - w - width * 0.042f, height - h - height * 0.045f, w, h};
}

[[nodiscard]] inline Rect buy_menu_rect(float width, float height) {
    const float w = std::min(width * 0.76f, height * 1.18f);
    const float h = height * 0.78f;
    return {(width - w) * 0.5f, (height - h) * 0.5f, w, h};
}

// Five CS2 buy-menu groups. The prototype only has rifle/armour items, but the
// category geometry matches the original menu proportions.
[[nodiscard]] inline Rect buy_menu_column_rect(const Rect& panel, int index) {
    const float pad = panel.w * 0.022f;
    const float header = panel.h * 0.17f;
    const float footer = panel.h * 0.09f;
    const float inner_w = panel.w - pad * 2.0f;
    const float col_w = inner_w / 5.0f;
    return {panel.x + pad + col_w * static_cast<float>(index), panel.y + header, col_w - pad * 0.5f,
            panel.h - header - footer};
}

} // namespace ose::ui
