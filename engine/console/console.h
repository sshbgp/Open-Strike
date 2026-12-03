#pragma once

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace ose {

enum class CvarFlags : unsigned {
    none = 0,
    cheat = 1u << 0,
    archive = 1u << 1,
    userinfo = 1u << 2,
    dev = 1u << 3,
};

[[nodiscard]] constexpr CvarFlags operator|(CvarFlags a, CvarFlags b) {
    return static_cast<CvarFlags>(static_cast<unsigned>(a) | static_cast<unsigned>(b));
}
[[nodiscard]] constexpr bool has_flag(CvarFlags value, CvarFlags flag) {
    return (static_cast<unsigned>(value) & static_cast<unsigned>(flag)) != 0;
}

class Console;
using CommandHandler = std::function<void(Console&, const std::vector<std::string>&)>;
using CvarChangeHandler = std::function<void(std::string_view)>;

class Console {
    struct Cvar {
        std::string name;
        std::string value;
        std::string default_value;
        std::string help;
        CvarFlags flags = CvarFlags::none;
        CvarChangeHandler on_change;
    };
    struct Command {
        std::string name;
        std::string help;
        CommandHandler handler;
    };

  public:
    void register_cvar(std::string name, std::string default_value, std::string help,
                       CvarFlags flags = CvarFlags::none, CvarChangeHandler on_change = {});
    void register_command(std::string name, std::string help, CommandHandler handler);

    [[nodiscard]] bool execute(std::string_view line);
    [[nodiscard]] bool set_cvar(std::string_view name, std::string_view value, bool force = false);
    [[nodiscard]] std::string get_cvar(std::string_view name) const;
    [[nodiscard]] float get_float(std::string_view name, float fallback = 0.0f) const;
    [[nodiscard]] int get_int(std::string_view name, int fallback = 0) const;
    [[nodiscard]] bool get_bool(std::string_view name, bool fallback = false) const;

    [[nodiscard]] bool has_cvar(std::string_view name) const;
    [[nodiscard]] bool has_command(std::string_view name) const;
    [[nodiscard]] bool cheats_enabled() const;

    void print(std::string line);
    void clear();
    [[nodiscard]] const std::vector<std::string>& output() const {
        return output_;
    }
    [[nodiscard]] std::vector<std::string> complete(std::string_view prefix) const;
    [[nodiscard]] const std::map<std::string, Cvar>& cvars() const {
        return cvars_;
    }
    [[nodiscard]] const std::map<std::string, Command>& commands() const {
        return commands_;
    }

    // Convenience command registration used by the client.
    void register_default_commands();

    [[nodiscard]] bool save_config(const std::string& path, std::string& error) const;
    [[nodiscard]] bool exec_file(const std::string& path, std::string& error);

  private:
    [[nodiscard]] static std::string lower(std::string_view text);
    [[nodiscard]] static std::vector<std::string> tokenize(std::string_view line);
    [[nodiscard]] Cvar* find_cvar(std::string_view name);
    [[nodiscard]] const Cvar* find_cvar(std::string_view name) const;

    std::map<std::string, Cvar> cvars_;
    std::map<std::string, Command> commands_;
    std::vector<std::string> output_;
};

} // namespace ose
