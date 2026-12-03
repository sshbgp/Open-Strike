#include "game/maps/bsp.h"

#include "engine/core/log.h"

int main(int argc, char** argv) {
    if (argc != 3) {
        ose::log::info("usage: openstrike_bsp_compiler <input.wmap> <output.bsp>");
        return 2;
    }
    std::string error;
    if (!ose::maps::compile_bsp_file(argv[1], argv[2], error)) {
        ose::log::error("BSP compile failed: {}", error);
        return 1;
    }
    ose::log::info("Compiled {} -> {} ({})", argv[1], argv[2], ose::maps::bsp_format_name());
    return 0;
}
