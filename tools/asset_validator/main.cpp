#include "game/maps/asset_validation.h"

#include "engine/core/log.h"

#include <string>

int main(int argc, char** argv) {
    const std::string root = argc > 1 ? argv[1] : "assets";
    ose::maps::AssetValidationReport report;
    ose::maps::validate_asset_tree(root, report);

    for (const ose::maps::AssetIssue& issue : report.issues) {
        const char* severity = issue.severity == ose::maps::AssetSeverity::error ? "ERROR" : "WARN";
        ose::log::info("[{}] {}: {}", severity, issue.asset, issue.message);
    }
    ose::log::info("Asset validation: {} files, {} errors, {} warnings", report.scanned,
                   report.error_count(), report.warning_count());
    return report.ok() ? 0 : 1;
}
