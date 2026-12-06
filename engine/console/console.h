#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace ose {

enum class ConsoleColor : uint8_t {
    normal,
    info,
    success,
    warning,
    error,
    command,
};

enum class CvarFlags : unsigned {
    none = 0,
    cheat = 1u << 0,
    archive = 1u << 1,
    userinfo = 1u << 2,
    dev = 1u << 3,
    hidden = 1u << 4,
    notify = 1u << 5,
    printable = 1u << 6,
    not_connected = 1u << 7,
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
using CvarChangeHandlerEx = std::function<void(std::string_view, std::string_view)>;
using ConfigWriter = std::function<std::string()>;

struct CvarRange {
    bool has_min = false;
    float min = 0.0f;
    bool has_max = false;
    float max = 0.0f;
};

class Console {
    struct Cvar {
        std::string name;
        std::string value;
        std::string default_value;
        std::string help;
        CvarFlags flags = CvarFlags::none;
        CvarRange range;
        CvarChangeHandler on_change;
        CvarChangeHandlerEx on_change_ex;
    };
    struct Command {
        std::string name;
        std::string help;
        CommandHandler handler;
    };

  public:
    void register_cvar(std::string name, std::string default_value, std::string help,
                       CvarFlags flags = CvarFlags::none, CvarChangeHandler on_change = {},
                       CvarRange range = {});
    void register_cvar_ex(std::string name, std::string default_value, std::string help,
                          CvarFlags flags, CvarChangeHandlerEx on_change, CvarRange range = {});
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

    void print(std::string line, ConsoleColor color = ConsoleColor::normal);
    void clear();
    [[nodiscard]] const std::vector<std::string>& output() const {
        return output_;
    }
    [[nodiscard]] const std::vector<ConsoleColor>& output_colors() const {
        return output_colors_;
    }
    [[nodiscard]] std::vector<std::string> complete(std::string_view prefix) const;
    [[nodiscard]] std::string suggestion_label(std::string_view name) const;
    [[nodiscard]] const std::map<std::string, Cvar>& cvars() const {
        return cvars_;
    }
    [[nodiscard]] const std::map<std::string, Command>& commands() const {
        return commands_;
    }
    [[nodiscard]] const std::map<std::string, std::string>& aliases() const {
        return aliases_;
    }

    // Convenience command registration used by the client.
    void register_default_commands();

    void set_config_path(std::string path);
    void set_connected(bool connected);
    [[nodiscard]] const std::string& config_path() const;
    void set_config_writer(ConfigWriter writer);

    [[nodiscard]] bool save_config(const std::string& path, std::string& error) const;
    [[nodiscard]] bool save_config(std::string& error) const;
    [[nodiscard]] bool exec_file(const std::string& path, std::string& error,
                                 bool optional = false);
    [[nodiscard]] bool exec_text(std::string_view text, std::string_view source,
                                 std::string& error);

  private:
    [[nodiscard]] static std::string lower(std::string_view text);
    [[nodiscard]] static std::vector<std::string> tokenize(std::string_view line);
    [[nodiscard]] static std::string strip_comment(std::string_view line);
    [[nodiscard]] static std::vector<std::string> split_commands(std::string_view line);
    [[nodiscard]] static std::string escape_config_value(std::string_view value);
    [[nodiscard]] bool execute_one(std::string_view line);
    [[nodiscard]] Cvar* find_cvar(std::string_view name);
    [[nodiscard]] const Cvar* find_cvar(std::string_view name) const;

    std::map<std::string, Cvar> cvars_;
    std::map<std::string, Command> commands_;
    std::map<std::string, std::string> aliases_;
    int alias_depth_ = 0;
    std::vector<std::string> output_;
    std::vector<ConsoleColor> output_colors_;
    std::string config_path_ = "openstrike.cfg";
    bool connected_ = false;
    ConfigWriter config_writer_;
    int exec_depth_ = 0;
};

} // namespace ose
