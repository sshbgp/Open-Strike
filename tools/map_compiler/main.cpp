#include "engine/core/log.h"
#include "game/maps/trenchbroom_import.h"

#include <string>

int main(int argc, char** argv) {
    using namespace ose;

    if (argc < 3) {
        log::info("usage: openstrike_map_compiler <input.map> <output.wmap>");
        return 1;
    }

    maps::RuntimeMap map;
    std::string error;
    if (!maps::load_trenchbroom_map(argv[1], map, error)) {
        log::error("Map import failed: {}", error);
        return 1;
    }
    for (const std::string& issue : maps::validate_runtime_map(map)) {
        log::warn("Map validation: {}", issue);
    }
    if (!maps::save_runtime_map(argv[2], map, error)) {
        log::error("Map save failed: {}", error);
        return 1;
    }

    log::info("Compiled '{}' -> '{}': {} brushes, {} T spawns, {} CT spawns, "
              "{} bombsites, {} lights, {} props",
              argv[1], argv[2], map.brushes.size(), map.terrorist_spawns.size(),
              map.counter_terrorist_spawns.size(), map.bombsites.size(), map.lights.size(),
              map.props.size());
    return 0;
}
