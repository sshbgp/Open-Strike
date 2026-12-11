#pragma once

#include "engine/weapons/weapon_def.h"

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

// reference-style HUD anchors on a 16:9-safe screen:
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
    const float w = std::min(width * 0.94f, height * 1.62f);
    const float h = height * 0.92f;
    return {(width - w) * 0.5f, (height - h) * 0.5f, w, h};
}

// the reference game's one-screen shop: equipment, pistols, mid-tier, rifles (snipers included),
// grenades.
enum class BuyColumn : int { equipment = 0, pistols, mid_tier, rifles, grenades, count };

[[nodiscard]] inline constexpr const char* buy_column_title(BuyColumn column) {
    switch (column) {
    case BuyColumn::equipment:
        return "EQUIPMENT";
    case BuyColumn::pistols:
        return "PISTOLS";
    case BuyColumn::mid_tier:
        return "MID-TIER";
    case BuyColumn::rifles:
        return "RIFLES";
    case BuyColumn::grenades:
        return "GRENADES";
    case BuyColumn::count:
        break;
    }
    return "";
}

// Guns only. Equipment and grenades are drawn by the menu, not from a weapon category.
[[nodiscard]] inline bool buy_column_sells(BuyColumn column, WeaponCategory category) {
    switch (column) {
    case BuyColumn::pistols:
        return category == WeaponCategory::pistol;
    case BuyColumn::mid_tier:
        return category == WeaponCategory::smg || category == WeaponCategory::shotgun ||
               category == WeaponCategory::heavy;
    case BuyColumn::rifles:
        return category == WeaponCategory::rifle || category == WeaponCategory::sniper;
    case BuyColumn::equipment:
    case BuyColumn::grenades:
    case BuyColumn::count:
        break;
    }
    return false;
}

[[nodiscard]] inline Rect buy_menu_column_rect(const Rect& panel, int index) {
    const float pad = panel.w * 0.018f;
    const float header = panel.h * 0.16f;
    const float footer = panel.h * 0.07f;
    const float inner_w = panel.w - pad * 2.0f;
    const float col_w = inner_w / 5.0f;
    return {panel.x + pad + col_w * static_cast<float>(index), panel.y + header,
            col_w - pad * 0.35f, panel.h - header - footer};
}

[[nodiscard]] inline float buy_menu_card_gap(float scale) {
    return 4.0f * scale;
}

// Shrinks the card so the busiest column (mid-tier, about 11 guns) stays on screen.
[[nodiscard]] inline float buy_menu_card_height(float column_h, int count, float scale) {
    const float roomy = 42.0f * scale;
    if (count <= 1) {
        return roomy;
    }
    const float gap = buy_menu_card_gap(scale);
    const float fitted =
        (column_h - gap * static_cast<float>(count - 1)) / static_cast<float>(count);
    return std::clamp(fitted, 26.0f * scale, roomy);
}

} // namespace ose::ui
