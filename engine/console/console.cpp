#include "engine/console/console.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <ranges>
#include <sstream>
#include <system_error>

namespace ose {
namespace {

[[nodiscard]] bool is_space(char c) {
    return std::isspace(static_cast<unsigned char>(c)) != 0;
}

[[nodiscard]] std::string trim(std::string_view text) {
    std::size_t first = 0;
    while (first < text.size() && is_space(text[first])) {
        ++first;
    }
    std::size_t last = text.size();
    while (last > first && is_space(text[last - 1])) {
        --last;
    }
    return std::string{text.substr(first, last - first)};
}

[[nodiscard]] std::optional<float> parse_float(std::string_view text) {
    try {
        std::size_t used = 0;
        const std::string value{text};
        const float parsed = std::stof(value, &used);
        if (used != value.size()) {
            return std::nullopt;
        }
        return parsed;
    } catch (...) {
        return std::nullopt;
    }
}

[[nodiscard]] std::string format_float(float value) {
    char buffer[64]{};
    const auto [end, error] =
        std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::general);
    if (error != std::errc{}) {
        return std::to_string(value);
    }
    return std::string{buffer, end};
}

[[nodiscard]] bool is_printable(std::string_view text) {
    return std::ranges::none_of(text, [](unsigned char c) { return c < 0x20u || c == 0x7fu; });
}

} // namespace

std::string Console::lower(std::string_view text) {
    std::string result{text};
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return result;
}

std::vector<std::string> Console::tokenize(std::string_view line) {
    std::vector<std::string> tokens;
    std::size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && is_space(line[i])) {
            ++i;
        }
        if (i >= line.size()) {
            break;
        }
        std::string token;
        const bool quoted = line[i] == '"';
        if (quoted) {
            ++i;
        }
        while (i < line.size()) {
            const char c = line[i];
            if (c == '\\' && i + 1 < line.size()) {
                const char escaped = line[i + 1];
                switch (escaped) {
                case 'n':
                    token.push_back('\n');
                    break;
                case 'r':
                    token.push_back('\r');
                    break;
                default:
                    if (escaped == '"' || escaped == '\\') {
                        token.push_back(escaped);
                    } else {
                        token.push_back('\\');
                        token.push_back(escaped);
                    }
                    break;
                }
                i += 2;
                continue;
            }
            if (quoted && c == '"') {
                ++i;
                break;
            }
            if (!quoted && is_space(c)) {
                break;
            }
            token.push_back(c);
            ++i;
        }
        tokens.push_back(std::move(token));
    }
    return tokens;
}

std::string Console::strip_comment(std::string_view line) {
    std::string result;
    bool quoted = false;
    bool escaped = false;
    bool seen_non_space = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (escaped) {
            result.push_back(c);
            escaped = false;
            continue;
        }
        if (quoted) {
            result.push_back(c);
            if (c == '\\') {
                escaped = true;
            } else if (c == '"') {
                quoted = false;
            }
            continue;
        }
        if (c == '"') {
            quoted = true;
            seen_non_space = true;
            result.push_back(c);
            continue;
        }
        if (c == '#' && !seen_non_space) {
            break;
        }
        if (c == '/' && i + 1 < line.size() && line[i + 1] == '/') {
            break;
        }
        if (!is_space(c)) {
            seen_non_space = true;
        }
        result.push_back(c);
    }
    return result;
}

std::vector<std::string> Console::split_commands(std::string_view line) {
    std::vector<std::string> commands;
    std::string current;
    bool quoted = false;
    bool escaped = false;
    for (char c : line) {
        if (escaped) {
            current.push_back(c);
            escaped = false;
            continue;
        }
        if (c == '\\') {
            current.push_back(c);
            if (quoted) {
                escaped = true;
            }
            continue;
        }
        if (c == '"') {
            quoted = !quoted;
            current.push_back(c);
            continue;
        }
        if (!quoted && (c == ';' || c == '\n')) {
            const std::string command = trim(current);
            if (!command.empty()) {
                commands.push_back(command);
            }
            current.clear();
            continue;
        }
        current.push_back(c);
    }
    const std::string command = trim(current);
    if (!command.empty()) {
        commands.push_back(command);
    }
    return commands;
}

std::string Console::escape_config_value(std::string_view value) {
    std::string result;
    result.reserve(value.size());
    for (char c : value) {
        switch (c) {
        case '\\':
            result += "\\\\";
            break;
        case '"':
            result += "\\\"";
            break;
        case '\n':
            result += "\\n";
            break;
        case '\r':
            result += "\\r";
            break;
        default:
            result.push_back(c);
            break;
        }
    }
    return result;
}

void Console::register_cvar(std::string name, std::string default_value, std::string help,
                            CvarFlags flags, CvarChangeHandler on_change, CvarRange range) {
    Cvar cvar;
    cvar.name = lower(name);
    cvar.value = std::move(default_value);
    cvar.default_value = cvar.value;
    cvar.help = std::move(help);
    cvar.flags = flags;
    cvar.range = range;
    cvar.on_change = std::move(on_change);
    cvars_[cvar.name] = std::move(cvar);
}

void Console::register_cvar_ex(std::string name, std::string default_value, std::string help,
                               CvarFlags flags, CvarChangeHandlerEx on_change, CvarRange range) {
    Cvar cvar;
    cvar.name = lower(name);
    cvar.value = std::move(default_value);
    cvar.default_value = cvar.value;
    cvar.help = std::move(help);
    cvar.flags = flags;
    cvar.range = range;
    cvar.on_change_ex = std::move(on_change);
    cvars_[cvar.name] = std::move(cvar);
}

void Console::register_command(std::string name, std::string help, CommandHandler handler) {
    Command command;
    command.name = lower(name);
    command.help = std::move(help);
    command.handler = std::move(handler);
    commands_[command.name] = std::move(command);
}

Console::Cvar* Console::find_cvar(std::string_view name) {
    const auto it = cvars_.find(lower(name));
    return it == cvars_.end() ? nullptr : &it->second;
}

const Console::Cvar* Console::find_cvar(std::string_view name) const {
    const auto it = cvars_.find(lower(name));
    return it == cvars_.end() ? nullptr : &it->second;
}

bool Console::set_cvar(std::string_view name, std::string_view value, bool force) {
    Cvar* cvar = find_cvar(name);
    if (cvar == nullptr) {
        print("Unknown cvar: " + std::string{name}, ConsoleColor::error);
        return false;
    }
    if (has_flag(cvar->flags, CvarFlags::cheat) && !cheats_enabled() && !force) {
        print("Cheats must be enabled with sv_cheats 1 before changing " + cvar->name,
              ConsoleColor::warning);
        return false;
    }
    if (has_flag(cvar->flags, CvarFlags::not_connected) && connected_) {
        print("Cvar " + cvar->name + " cannot be changed while connected to a server",
              ConsoleColor::warning);
        return false;
    }
    if (has_flag(cvar->flags, CvarFlags::printable) && !is_printable(value)) {
        print("Cvar " + cvar->name + " only accepts printable characters", ConsoleColor::error);
        return false;
    }

    std::string new_value{value};
    if (cvar->range.has_min || cvar->range.has_max) {
        const std::optional<float> parsed = parse_float(value);
        if (!parsed.has_value()) {
            print("Cvar " + cvar->name + " requires a numeric value", ConsoleColor::error);
            return false;
        }
        float clamped = *parsed;
        if (cvar->range.has_min) {
            clamped = std::max(clamped, cvar->range.min);
        }
        if (cvar->range.has_max) {
            clamped = std::min(clamped, cvar->range.max);
        }
        if (clamped != *parsed) {
            new_value = format_float(clamped);
        }
    }

    std::string old_value = cvar->value;
    cvar->value = std::move(new_value);
    if (cvar->on_change_ex) {
        cvar->on_change_ex(old_value, cvar->value);
    } else if (cvar->on_change) {
        cvar->on_change(cvar->value);
    }
    if (has_flag(cvar->flags, CvarFlags::notify)) {
        print(cvar->name + " = " + cvar->value);
    }
    return true;
}

std::string Console::get_cvar(std::string_view name) const {
    const Cvar* cvar = find_cvar(name);
    return cvar == nullptr ? std::string{} : cvar->value;
}

float Console::get_float(std::string_view name, float fallback) const {
    const Cvar* cvar = find_cvar(name);
    if (cvar == nullptr) {
        return fallback;
    }
    try {
        std::size_t used = 0;
        const float value = std::stof(cvar->value, &used);
        return used == 0 ? fallback : value;
    } catch (...) {
        return fallback;
    }
}

int Console::get_int(std::string_view name, int fallback) const {
    const Cvar* cvar = find_cvar(name);
    if (cvar == nullptr) {
        return fallback;
    }
    try {
        std::size_t used = 0;
        const int value = std::stoi(cvar->value, &used);
        return used == 0 ? fallback : value;
    } catch (...) {
        return fallback;
    }
}

bool Console::get_bool(std::string_view name, bool fallback) const {
    const Cvar* cvar = find_cvar(name);
    if (cvar == nullptr) {
        return fallback;
    }
    const std::string value = lower(cvar->value);
    if (value == "1" || value == "true" || value == "yes" || value == "on") {
        return true;
    }
    if (value == "0" || value == "false" || value == "no" || value == "off") {
        return false;
    }
    return get_int(name, fallback ? 1 : 0) != 0;
}

bool Console::has_cvar(std::string_view name) const {
    return find_cvar(name) != nullptr;
}

bool Console::has_command(std::string_view name) const {
    return commands_.find(lower(name)) != commands_.end();
}

bool Console::cheats_enabled() const {
    return get_int("sv_cheats", 1) != 0;
}

void Console::print(std::string line, ConsoleColor color) {
    output_.push_back(std::move(line));
    output_colors_.push_back(color);
    if (output_.size() > 1000) {
        output_.erase(output_.begin(), output_.begin() + 200);
        output_colors_.erase(output_colors_.begin(), output_colors_.begin() + 200);
    }
}

void Console::clear() {
    output_.clear();
    output_colors_.clear();
}

std::vector<std::string> Console::complete(std::string_view prefix) const {
    const std::string key = lower(prefix);
    std::vector<std::string> result;
    for (const auto& [name, cvar] : cvars_) {
        if (has_flag(cvar.flags, CvarFlags::hidden)) {
            continue;
        }
        if (name.rfind(key, 0) == 0) {
            result.push_back(name);
        }
    }
    for (const auto& [name, command] : commands_) {
        (void)command;
        if (name.rfind(key, 0) == 0) {
            result.push_back(name);
        }
    }
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}

bool Console::execute_one(std::string_view line) {
    const std::vector<std::string> tokens = tokenize(line);
    if (tokens.empty()) {
        return true;
    }
    const std::string name = lower(tokens.front());
    if (const auto command = commands_.find(name); command != commands_.end()) {
        command->second.handler(*this, tokens);
        return true;
    }
    if (const auto alias = aliases_.find(name); alias != aliases_.end()) {
        if (alias_depth_ > 16) {
            print("alias recursion limit reached: " + name, ConsoleColor::error);
            return false;
        }
        ++alias_depth_;
        std::string error;
        const bool ok = exec_text(alias->second, "alias", error);
        --alias_depth_;
        return ok;
    }
    if (Cvar* cvar = find_cvar(name); cvar != nullptr) {
        if (tokens.size() == 1) {
            print(cvar->name + " = " + cvar->value + "  // " + cvar->help);
            return true;
        }
        std::string value;
        for (std::size_t i = 1; i < tokens.size(); ++i) {
            if (!value.empty()) {
                value.push_back(' ');
            }
            value += tokens[i];
        }
        return set_cvar(name, value);
    }
    print("Unknown command: " + std::string{line}, ConsoleColor::error);
    return false;
}

std::string Console::suggestion_label(std::string_view name) const {
    const Cvar* cvar = find_cvar(name);
    if (cvar != nullptr) {
        std::string label = cvar->name + " = " + cvar->value;
        if (cvar->value != cvar->default_value) {
            label += "  (default " + cvar->default_value + ")";
        }
        return label;
    }
    return lower(name);
}

bool Console::execute(std::string_view line) {
    std::string error;
    return exec_text(line, "console", error);
}

void Console::register_default_commands() {
    register_cvar("sv_cheats", "1", "Enable cheat-protected commands (development default: 1)",
                  CvarFlags::archive);
    register_cvar("cl_showfps", "0", "Show the FPS counter (CS-style)", CvarFlags::archive);
    if (!has_command("help")) {
        register_command("help", "List commands or show help for one",
                         [](Console& c, const std::vector<std::string>& args) {
                             if (args.size() > 1) {
                                 const std::string name = Console::lower(args[1]);
                                 if (const auto it = c.commands_.find(name);
                                     it != c.commands_.end()) {
                                     c.print(it->second.name + " - " + it->second.help);
                                     return;
                                 }
                                 if (const auto it = c.cvars_.find(name); it != c.cvars_.end()) {
                                     c.print(it->second.name + " = " + it->second.value + " - " +
                                             it->second.help);
                                     return;
                                 }
                                 c.print("No help for " + name, ConsoleColor::warning);
                                 return;
                             }
                             c.print("Commands:");
                             for (const auto& [name, command] : c.commands_) {
                                 c.print("  " + name + " - " + command.help);
                             }
                             c.print("Use cvarlist for console variables.");
                         });
    }
    if (!has_command("cvarlist")) {
        register_command("cvarlist", "List console variables",
                         [](Console& c, const std::vector<std::string>&) {
                             for (const auto& [name, cvar] : c.cvars_) {
                                 if (!has_flag(cvar.flags, CvarFlags::hidden)) {
                                     c.print(name + " = " + cvar.value);
                                 }
                             }
                         });
    }
    if (!has_command("find")) {
        register_command("find", "Find commands or cvars by text",
                         [](Console& c, const std::vector<std::string>& args) {
                             if (args.size() < 2) {
                                 c.print("usage: find <text>", ConsoleColor::warning);
                                 return;
                             }
                             const std::string text = Console::lower(args[1]);
                             for (const auto& [name, cvar] : c.cvars_) {
                                 if (has_flag(cvar.flags, CvarFlags::hidden)) {
                                     continue;
                                 }
                                 if (name.find(text) != std::string::npos ||
                                     Console::lower(cvar.help).find(text) != std::string::npos) {
                                     c.print(name + " = " + cvar.value);
                                 }
                             }
                             for (const auto& [name, command] : c.commands_) {
                                 if (name.find(text) != std::string::npos ||
                                     Console::lower(command.help).find(text) != std::string::npos) {
                                     c.print(name + " - " + command.help);
                                 }
                             }
                         });
    }
    if (!has_command("exec")) {
        register_command("exec", "Execute commands from a file: exec <path>",
                         [](Console& c, const std::vector<std::string>& args) {
                             if (args.size() < 2) {
                                 c.print("usage: exec <path>", ConsoleColor::warning);
                                 return;
                             }
                             std::string error;
                             if (!c.exec_file(args[1], error)) {
                                 c.print(error, ConsoleColor::error);
                             }
                         });
    }
    if (!has_command("host_writeconfig")) {
        register_command("host_writeconfig", "Write archived cvars and binds to the user config",
                         [](Console& c, const std::vector<std::string>&) {
                             std::string error;
                             if (!c.save_config(error)) {
                                 c.print(error, ConsoleColor::error);
                                 return;
                             }
                             c.print("Wrote " + c.config_path(), ConsoleColor::success);
                         });
    }
    if (!has_command("writeconfig")) {
        register_command("writeconfig", "Alias for host_writeconfig",
                         [](Console& c, const std::vector<std::string>&) {
                             std::string error;
                             if (!c.save_config(error)) {
                                 c.print(error, ConsoleColor::error);
                                 return;
                             }
                             c.print("Wrote " + c.config_path(), ConsoleColor::success);
                         });
    }
    if (!has_command("echo")) {
        register_command("echo", "Print a line",
                         [](Console& c, const std::vector<std::string>& args) {
                             std::string line;
                             for (std::size_t i = 1; i < args.size(); ++i) {
                                 if (!line.empty()) {
                                     line.push_back(' ');
                                 }
                                 line += args[i];
                             }
                             c.print(line);
                         });
    }
    if (!has_command("clear")) {
        register_command("clear", "Clear console output",
                         [](Console& c, const std::vector<std::string>&) { c.clear(); });
    }
    if (!has_command("reset")) {
        register_command("reset", "Reset a cvar to its default",
                         [](Console& c, const std::vector<std::string>& args) {
                             if (args.size() < 2) {
                                 c.print("usage: reset <cvar>", ConsoleColor::warning);
                                 return;
                             }
                             Console::Cvar* cvar = c.find_cvar(args[1]);
                             if (cvar == nullptr) {
                                 c.print("Unknown cvar: " + args[1], ConsoleColor::error);
                                 return;
                             }
                             (void)c.set_cvar(cvar->name, cvar->default_value, true);
                             c.print(cvar->name + " = " + cvar->value, ConsoleColor::success);
                         });
    }
    if (!has_command("toggle")) {
        register_command("toggle",
                         "Toggle a cvar: toggle <cvar> (0/1) or toggle <cvar> <v1> <v2> ... (cycle)",
                         [](Console& c, const std::vector<std::string>& args) {
                             if (args.size() < 2) {
                                 c.print("usage: toggle <cvar> [values...]", ConsoleColor::warning);
                                 return;
                             }
                             std::string value;
                             if (args.size() == 2) {
                                 value = c.get_bool(args[1]) ? "0" : "1";
                             } else {
                                 const std::string current = c.get_cvar(args[1]);
                                 value = args[2];
                                 for (std::size_t i = 2; i < args.size(); ++i) {
                                     if (args[i] == current) {
                                         value = args[i + 1 < args.size() ? i + 1 : 2];
                                         break;
                                     }
                                 }
                             }
                             if (c.set_cvar(args[1], value)) {
                                 c.print(args[1] + " = " + value, ConsoleColor::success);
                             }
                         });
    }
    if (!has_command("incrementvar")) {
        register_command(
            "incrementvar", "incrementvar <cvar> <min> <max> <step>: step a cvar, wrapping",
            [](Console& c, const std::vector<std::string>& args) {
                if (args.size() < 5) {
                    c.print("usage: incrementvar <cvar> <min> <max> <step>",
                            ConsoleColor::warning);
                    return;
                }
                const float low = std::strtof(args[2].c_str(), nullptr);
                const float high = std::strtof(args[3].c_str(), nullptr);
                const float step = std::strtof(args[4].c_str(), nullptr);
                float value = c.get_float(args[1]) + step;
                if (value > high + 1e-4f) {
                    value = low;
                } else if (value < low - 1e-4f) {
                    value = high;
                }
                char buffer[32];
                std::snprintf(buffer, sizeof(buffer), "%g", static_cast<double>(value));
                if (c.set_cvar(args[1], buffer)) {
                    c.print(args[1] + " = " + buffer, ConsoleColor::success);
                }
            });
    }
    if (!has_command("alias")) {
        register_command("alias", "alias <name> \"<commands>\": define a command alias",
                         [](Console& c, const std::vector<std::string>& args) {
                             if (args.size() == 1) {
                                 for (const auto& [name, body] : c.aliases_) {
                                     c.print(name + " : " + body);
                                 }
                                 return;
                             }
                             const std::string name = Console::lower(args[1]);
                             if (args.size() == 2) {
                                 const auto it = c.aliases_.find(name);
                                 c.print(it != c.aliases_.end() ? name + " : " + it->second
                                                                : "No alias " + name);
                                 return;
                             }
                             std::string body;
                             for (std::size_t i = 2; i < args.size(); ++i) {
                                 if (!body.empty()) {
                                     body.push_back(' ');
                                 }
                                 body += args[i];
                             }
                             c.aliases_[name] = body;
                         });
    }
    if (!has_command("unalias")) {
        register_command("unalias", "Remove an alias",
                         [](Console& c, const std::vector<std::string>& args) {
                             if (args.size() > 1) {
                                 c.aliases_.erase(Console::lower(args[1]));
                             }
                         });
    }
    if (!has_command("differences")) {
        register_command("differences", "List cvars that differ from their defaults",
                         [](Console& c, const std::vector<std::string>&) {
                             for (const auto& [name, cvar] : c.cvars_) {
                                 if (cvar.value != cvar.default_value) {
                                     c.print(name + " = " + cvar.value + "  (default " +
                                             cvar.default_value + ")");
                                 }
                             }
                         });
    }
    if (!has_command("version")) {
        register_command("version", "Show engine version",
                         [](Console& c, const std::vector<std::string>&) {
                             c.print("Open-Strike / Open-Strike Engine 0.1.0 (development)");
                         });
    }
}

void Console::set_config_path(std::string path) {
    config_path_ = std::move(path);
}

void Console::set_connected(bool connected) {
    connected_ = connected;
}

const std::string& Console::config_path() const {
    return config_path_;
}

void Console::set_config_writer(ConfigWriter writer) {
    config_writer_ = std::move(writer);
}

bool Console::save_config(const std::string& path, std::string& error) const {
    const std::filesystem::path target{path};
    std::filesystem::path temporary = target;
    temporary += ".tmp";

    std::error_code directory_error;
    if (target.has_parent_path()) {
        std::filesystem::create_directories(target.parent_path(), directory_error);
    }
    if (directory_error) {
        error = "cannot create config directory: " + target.parent_path().string();
        return false;
    }

    std::ofstream out{temporary, std::ios::binary | std::ios::trunc};
    if (!out) {
        error = "cannot write config: " + path;
        return false;
    }
    out << "// Open-Strike configuration\n";
    out << "// Generated by host_writeconfig; edits are allowed.\n";
    for (const auto& [name, cvar] : cvars_) {
        if (has_flag(cvar.flags, CvarFlags::archive)) {
            out << name << " \"" << escape_config_value(cvar.value) << "\"\n";
        }
    }
    if (config_writer_) {
        std::string extra = config_writer_();
        if (!extra.empty()) {
            out << extra;
            if (extra.back() != '\n') {
                out << '\n';
            }
        }
    }
    out.flush();
    if (!out) {
        error = "cannot finish writing config: " + path;
        return false;
    }
    out.close();
    if (!out) {
        error = "cannot close config: " + path;
        return false;
    }

    std::error_code rename_error;
    std::filesystem::rename(temporary, target, rename_error);
    if (rename_error) {
        std::error_code remove_error;
        std::filesystem::remove(target, remove_error);
        rename_error.clear();
        std::filesystem::rename(temporary, target, rename_error);
    }
    if (rename_error) {
        std::error_code remove_error;
        std::filesystem::remove(temporary, remove_error);
        error = "cannot replace config: " + path;
        return false;
    }
    return true;
}

bool Console::save_config(std::string& error) const {
    return save_config(config_path_, error);
}

bool Console::exec_text(std::string_view text, std::string_view source, std::string& error) {
    error.clear();
    bool success = true;
    std::size_t start = 0;
    int line_number = 1;
    while (start <= text.size()) {
        const std::size_t end = text.find('\n', start);
        const std::size_t length =
            end == std::string_view::npos ? text.size() - start : end - start;
        const std::string line = strip_comment(text.substr(start, length));
        for (const std::string& command : split_commands(line)) {
            if (!execute_one(command)) {
                success = false;
                if (error.empty()) {
                    error = std::string{source} + ":" + std::to_string(line_number) +
                            ": command failed: " + command;
                }
            }
        }
        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1;
        ++line_number;
    }
    return success;
}

bool Console::exec_file(const std::string& path, std::string& error, bool optional) {
    std::ifstream in{path, std::ios::binary};
    if (!in) {
        if (optional) {
            error.clear();
            return true;
        }
        error = "cannot open config: " + path;
        return false;
    }
    if (exec_depth_ >= 16) {
        error = "exec recursion limit reached while loading " + path;
        return false;
    }
    const std::string text{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
    ++exec_depth_;
    const bool result = exec_text(text, path, error);
    --exec_depth_;
    return result;
}

} // namespace ose
