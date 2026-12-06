#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ose::net {

// Local automation port for tools (tools/briscard/briscard_ctl.py, the MCP server). TCP on
// 127.0.0.1 only; one request per line, one reply per line. Polled from the main loop, so
// handlers run on the main thread and can touch any game/editor state.
class ControlServer {
  public:
    using Handler = std::function<std::string(const std::string& line)>;
    ~ControlServer();
    [[nodiscard]] bool listen(std::uint16_t port, std::string& error);
    void poll(const Handler& handler); // non-blocking
    [[nodiscard]] bool listening() const {
        return listener_ != ~std::uintptr_t{0};
    }

  private:
    struct Client {
        std::uintptr_t socket;
        std::string pending;
    };
    std::uintptr_t listener_ = ~std::uintptr_t{0};
    std::vector<Client> clients_;
};

// Client side: sends one line to 127.0.0.1:`port` and reads one reply line (short timeout).
// Used by Wrench to drive a running game.
[[nodiscard]] bool control_request(std::uint16_t port, const std::string& line, std::string& reply,
                                   std::string& error);

// JSON string literal for `text` (quotes and escapes included).
[[nodiscard]] std::string json_quote(const std::string& text);

} // namespace ose::net
