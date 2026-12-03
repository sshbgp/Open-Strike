#include "engine/console/console.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace ose {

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
        while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i])) != 0) {
            ++i;
        }
        if (i >= line.size()) {
            break;
        }
        std::string token;
        if (line[i] == '"') {
            ++i;
            while (i < line.size() && line[i] != '"') {
                token.push_back(line[i++]);
            }
            if (i < line.size()) {
                ++i;
            }
        } else {
            while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i])) == 0) {
                token.push_back(line[i++]);
            }
        }
        tokens.push_back(std::move(token));
    }
    return tokens;
}

void Console::register_cvar(std::string name, std::string default_value, std::string help,
                            CvarFlags flags, CvarChangeHandler on_change) {
    Cvar cvar;
    cvar.name = lower(name);
    cvar.value = std::move(default_value);
    cvar.default_value = cvar.value;
    cvar.help = std::move(help);
    cvar.flags = flags;
    cvar.on_change = std::move(on_change);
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
        print("Unknown cvar: " + std::string{name});
        return false;
    }
    if (has_flag(cvar->flags, CvarFlags::cheat) && !cheats_enabled() && !force) {
        print("Cheats must be enabled with sv_cheats 1 before changing " + cvar->name);
        return false;
    }
    cvar->value = std::string{value};
    if (cvar->on_change) {
        cvar->on_change(cvar->value);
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

void Console::print(std::string line) {
    output_.push_back(std::move(line));
    if (output_.size() > 1000) {
        output_.erase(output_.begin(), output_.begin() + 200);
    }
}

void Console::clear() {
    output_.clear();
}

std::vector<std::string> Console::complete(std::string_view prefix) const {
    const std::string key = lower(prefix);
    std::vector<std::string> result;
    for (const auto& [name, cvar] : cvars_) {
        (void)cvar;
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

bool Console::execute(std::string_view line) {
    const std::vector<std::string> tokens = tokenize(line);
    if (tokens.empty()) {
        return true;
    }
    const std::string name = lower(tokens.front());
    if (const auto command = commands_.find(name); command != commands_.end()) {
        command->second.handler(*this, tokens);
        return true;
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
    print("Unknown command: " + std::string{line});
    return false;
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
                                 c.print("No help for " + name);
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
                                 c.print(name + " = " + cvar.value);
                             }
                         });
    }
    if (!has_command("find")) {
        register_command("find", "Find commands or cvars by text",
                         [](Console& c, const std::vector<std::string>& args) {
                             if (args.size() < 2) {
                                 c.print("usage: find <text>");
                                 return;
                             }
                             const std::string text = Console::lower(args[1]);
                             for (const auto& [name, cvar] : c.cvars_) {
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
                                 c.print("usage: reset <cvar>");
                                 return;
                             }
                             Console::Cvar* cvar = c.find_cvar(args[1]);
                             if (cvar == nullptr) {
                                 c.print("Unknown cvar: " + args[1]);
                                 return;
                             }
                             (void)c.set_cvar(cvar->name, cvar->default_value, true);
                             c.print(cvar->name + " = " + cvar->value);
                         });
    }
    if (!has_command("toggle")) {
        register_command("toggle", "Toggle a boolean cvar",
                         [](Console& c, const std::vector<std::string>& args) {
                             if (args.size() < 2) {
                                 c.print("usage: toggle <cvar>");
                                 return;
                             }
                             const std::string value = c.get_bool(args[1]) ? "0" : "1";
                             if (c.set_cvar(args[1], value)) {
                                 c.print(args[1] + " = " + value);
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

bool Console::save_config(const std::string& path, std::string& error) const {
    std::ofstream out{path, std::ios::binary | std::ios::trunc};
    if (!out) {
        error = "cannot write config: " + path;
        return false;
    }
    out << "// Open-Strike configuration\n";
    for (const auto& [name, cvar] : cvars_) {
        if (has_flag(cvar.flags, CvarFlags::archive)) {
            out << name << " \"" << cvar.value << "\"\n";
        }
    }
    return true;
}
bool Console::exec_file(const std::string& path, std::string& error) {
    std::ifstream in{path};
    if (!in) {
        error = "cannot open config: " + path;
        return false;
    }
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '/' || line[0] == '#') {
            continue;
        }
        (void)execute(line);
    }
    return true;
}

} // namespace ose
