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

// CS2-inspired HUD anchors (normalized to a 16:9-safe layout):
// radar top-left, timer/scores top-center, kill feed top-right,
// money lower-left, health/armour/ammo bottom-center, weapons bottom-right.
[[nodiscard]] inline Rect radar_rect(float width, float height) {
    const float size = std::min(width, height) * 0.20f;
    return {width * 0.012f, height * 0.02f, size, size};
}

[[nodiscard]] inline Rect top_center_rect(float width, float height) {
    const float w = width * 0.36f;
    const float h = height * 0.075f;
    return {(width - w) * 0.5f, height * 0.015f, w, h};
}

[[nodiscard]] inline Rect kill_feed_rect(float width, float height) {
    const float w = width * 0.26f;
    const float h = height * 0.16f;
    return {width - w - width * 0.012f, height * 0.025f, w, h};
}

[[nodiscard]] inline Rect money_rect(float width, float height) {
    const float w = width * 0.14f;
    const float h = height * 0.075f;
    return {width * 0.012f, height - h - height * 0.12f, w, h};
}

[[nodiscard]] inline Rect health_ammo_rect(float width, float height) {
    const float w = width * 0.30f;
    const float h = height * 0.085f;
    return {(width - w) * 0.5f, height - h - height * 0.02f, w, h};
}

[[nodiscard]] inline Rect weapon_rect(float width, float height) {
    const float w = width * 0.19f;
    const float h = height * 0.105f;
    return {width - w - width * 0.012f, height - h - height * 0.02f, w, h};
}

[[nodiscard]] inline Rect buy_menu_rect(float width, float height) {
    const float w = width * 0.72f;
    const float h = height * 0.74f;
    return {(width - w) * 0.5f, (height - h) * 0.5f, w, h};
}

// Five CS2-style buy-menu columns: Equipment, Pistols, Mid-Tier, Rifles, Grenades.
[[nodiscard]] inline Rect buy_menu_column_rect(const Rect& panel, int index) {
    const float pad = panel.w * 0.025f;
    const float header = panel.h * 0.14f;
    const float footer = panel.h * 0.09f;
    const float inner_w = panel.w - pad * 2.0f;
    const float col_w = inner_w / 5.0f;
    return {panel.x + pad + col_w * static_cast<float>(index), panel.y + header, col_w - pad * 0.5f,
            panel.h - header - footer};
}

} // namespace ose::ui
