#include "editor/wrench/recent.h"

#include <algorithm>
#include <fstream>

namespace ose::editor {

RecentFiles::RecentFiles(std::string path) : path_(std::move(path)) {}

void RecentFiles::load() {
    paths_.clear();
    std::ifstream in{path_};
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
            line.pop_back();
        }
        if (!line.empty() && std::find(paths_.begin(), paths_.end(), line) == paths_.end()) {
            paths_.push_back(line);
        }
        if (paths_.size() >= kMaxEntries) {
            break;
        }
    }
}

void RecentFiles::save() const {
    std::ofstream out{path_, std::ios::trunc};
    if (!out) {
        return;
    }
    for (const std::string& path : paths_) {
        out << path << '\n';
    }
}

void RecentFiles::add(const std::string& path) {
    if (path.empty()) {
        return;
    }
    paths_.erase(std::remove(paths_.begin(), paths_.end(), path), paths_.end());
    paths_.insert(paths_.begin(), path);
    if (paths_.size() > kMaxEntries) {
        paths_.resize(kMaxEntries);
    }
    save();
}

} // namespace ose::editor
