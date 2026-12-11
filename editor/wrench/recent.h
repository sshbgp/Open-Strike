#pragma once

#include <string>
#include <vector>

namespace ose::editor {

class RecentFiles {
  public:
    explicit RecentFiles(std::string path = "wrench_recent.txt");
    void load();
    void save() const;
    void add(const std::string& path);
    [[nodiscard]] const std::vector<std::string>& paths() const {
        return paths_;
    }

  private:
    std::string path_;
    std::vector<std::string> paths_;
    static constexpr std::size_t kMaxEntries = 12;
};

} // namespace ose::editor
