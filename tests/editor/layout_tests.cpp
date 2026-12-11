#include "editor/wrench/layout.h"

#include <gtest/gtest.h>

#include <iterator>

namespace {

using ose::editor::compute_wrench_layout;
using ose::editor::PaneRect;
using ose::editor::WrenchLayout;

void expect_inside(const PaneRect& r, int w, int h) {
    EXPECT_GE(r.x, 0);
    EXPECT_GE(r.y, 0);
    EXPECT_LE(r.right(), w);
    EXPECT_LE(r.bottom(), h);
    EXPECT_GT(r.w, 0);
    EXPECT_GT(r.h, 0);
}

void check_window(int w, int h) {
    const WrenchLayout l = compute_wrench_layout(w, h);
    const PaneRect all[] = {l.menu, l.toolbar, l.tools,      l.top,      l.front,
                            l.side, l.view3d,  l.properties, l.textures, l.status};
    for (const PaneRect& r : all) {
        expect_inside(r, w, h);
    }
    // No two panes overlap.
    for (std::size_t i = 0; i < std::size(all); ++i) {
        for (std::size_t j = i + 1; j < std::size(all); ++j) {
            EXPECT_FALSE(all[i].overlaps(all[j])) << "panes " << i << " and " << j << " overlap";
        }
    }
    // The four viewports tile the centre exactly: no gaps between them.
    EXPECT_EQ(l.top.right(), l.front.x);
    EXPECT_EQ(l.side.right(), l.view3d.x);
    EXPECT_EQ(l.top.bottom(), l.side.y);
    EXPECT_EQ(l.front.bottom(), l.view3d.y);
    EXPECT_EQ(l.top.x, l.side.x);
    EXPECT_EQ(l.front.x, l.view3d.x);
    EXPECT_EQ(l.top.y, l.front.y);
    EXPECT_EQ(l.side.y, l.view3d.y);
    // Viewports sit between the tools column and the right column.
    EXPECT_EQ(l.top.x, l.tools.right());
    EXPECT_EQ(l.view3d.right(), l.properties.x);
    // Right column stacks properties above textures, filling the body.
    EXPECT_EQ(l.properties.bottom(), l.textures.y);
    EXPECT_EQ(l.textures.bottom(), l.status.y);
    // Menu, toolbar and status span the full width.
    EXPECT_EQ(l.menu.w, w);
    EXPECT_EQ(l.toolbar.w, w);
    EXPECT_EQ(l.status.w, w);
}

} // namespace

TEST(WrenchLayout, TilesViewportsAt1280x720) {
    check_window(1280, 720);
}

TEST(WrenchLayout, TilesViewportsAt1920x1080) {
    check_window(1920, 1080);
}

TEST(WrenchLayout, ViewportsAreTopFrontSideThreeD) {
    const WrenchLayout l = compute_wrench_layout(1920, 1080);
    EXPECT_LT(l.top.x, l.front.x);    // Top is left of Front
    EXPECT_LT(l.top.y, l.side.y);     // Top is above Side
    EXPECT_EQ(l.view3d.x, l.front.x); // 3D is under Front
    EXPECT_EQ(l.view3d.y, l.side.y);  // and right of Side
}

TEST(WrenchLayout, TinyWindowDoesNotGoNegative) {
    const WrenchLayout l = compute_wrench_layout(0, 0);
    EXPECT_GE(l.top.w, 1);
    EXPECT_GE(l.top.h, 1);
}
