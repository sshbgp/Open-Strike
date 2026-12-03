#include "game/ui/hud_layout.h"

#include <gtest/gtest.h>

namespace {

using namespace ose::ui;

constexpr float kW = 1920.0f;
constexpr float kH = 1080.0f;

TEST(HudLayout, AnchorsMatchCS2Containers) {
    const Rect radar = radar_rect(kW, kH);
    EXPECT_LT(radar.x, kW * 0.05f);
    EXPECT_LT(radar.y, kH * 0.05f);

    const Rect top = top_center_rect(kW, kH);
    EXPECT_NEAR(top.x + top.w * 0.5f, kW * 0.5f, 1.0f);
    EXPECT_LT(top.y, kH * 0.05f);

    const Rect health = health_rect(kW, kH);
    EXPECT_LT(health.x, kW * 0.06f);
    EXPECT_GT(health.y, kH * 0.8f);

    const Rect ammo = ammo_rect(kW, kH);
    EXPECT_GT(ammo.x, kW * 0.7f);
    EXPECT_GT(ammo.y, kH * 0.8f);

    const Rect feed = kill_feed_rect(kW, kH);
    EXPECT_GT(feed.x, kW * 0.65f);
    EXPECT_LT(feed.y, kH * 0.05f);
}

TEST(HudLayout, ElementsStayOnScreen) {
    for (const Rect r :
         {radar_rect(kW, kH), top_center_rect(kW, kH), kill_feed_rect(kW, kH), health_rect(kW, kH),
          armor_rect(kW, kH), ammo_rect(kW, kH), buy_menu_rect(kW, kH)}) {
        EXPECT_GE(r.x, 0.0f);
        EXPECT_GE(r.y, 0.0f);
        EXPECT_LE(r.right(), kW + 0.01f);
        EXPECT_LE(r.bottom(), kH + 0.01f);
        EXPECT_GT(r.w, 0.0f);
        EXPECT_GT(r.h, 0.0f);
    }
}

TEST(HudLayout, BuyMenuColumnsAreOrderedAndInsidePanel) {
    const Rect panel = buy_menu_rect(kW, kH);
    Rect previous = buy_menu_column_rect(panel, 0);
    EXPECT_GE(previous.x, panel.x);
    EXPECT_LE(previous.right(), panel.right());

    for (int i = 1; i < 5; ++i) {
        const Rect col = buy_menu_column_rect(panel, i);
        EXPECT_GT(col.x, previous.x);
        EXPECT_LE(col.right(), panel.right() + 0.01f);
        previous = col;
    }
}

TEST(HudLayout, BottomHudDoesNotOverlap) {
    const Rect health = health_rect(kW, kH);
    const Rect armor = armor_rect(kW, kH);
    const Rect ammo = ammo_rect(kW, kH);
    EXPECT_LE(health.right(), armor.x);
    EXPECT_LE(armor.right(), ammo.x);
    EXPECT_LE(health.bottom(), kH);
    EXPECT_LE(ammo.bottom(), kH);
}

TEST(HudLayout, TopHudDoesNotOverlapKillFeed) {
    const Rect top = top_center_rect(kW, kH);
    const Rect feed = kill_feed_rect(kW, kH);
    EXPECT_LE(top.right(), feed.x);
}

} // namespace
