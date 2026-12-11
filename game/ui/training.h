#pragma once

// aim_botz-style training panel (practice mode, shown next to the buy menu). Every control
// reads and writes the aim_* cvars, so the console, configs and the panel stay in sync.

namespace ose {
class Console;
}

namespace ose::ui {

void draw_training_panel(Console& console);

} // namespace ose::ui
