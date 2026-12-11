#include "engine/networking/control_server.h"

#include <cstdio>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

namespace ose::net {

std::string json_quote(const std::string& text) {
    std::string out = "\"";
    for (const unsigned char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            } else {
                out += static_cast<char>(c);
            }
        }
    }
    return out + "\"";
}

#ifdef _WIN32
ControlServer::~ControlServer() {
    for (const Client& c : clients_) {
        closesocket(static_cast<SOCKET>(c.socket));
    }
    if (listening()) {
        closesocket(static_cast<SOCKET>(listener_));
    }
}

bool ControlServer::listen(std::uint16_t port, std::string& error) {
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
        error = "WSAStartup failed";
        return false;
    }
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        error = "socket failed";
        return false;
    }
    BOOL exclusive = TRUE;
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive),
               sizeof exclusive);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // never reachable from the network
    u_long nonblocking = 1;
    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0 || ::listen(s, 4) != 0 ||
        ioctlsocket(s, FIONBIO, &nonblocking) != 0) {
        error = "control port " + std::to_string(port) + " unavailable (WSA " +
                std::to_string(WSAGetLastError()) + ")";
        closesocket(s);
        return false;
    }
    listener_ = static_cast<std::uintptr_t>(s);
    return true;
}

void ControlServer::poll(const Handler& handler) {
    if (!listening()) {
        return;
    }
    for (SOCKET c;
         (c = accept(static_cast<SOCKET>(listener_), nullptr, nullptr)) != INVALID_SOCKET;) {
        u_long nonblocking = 1;
        ioctlsocket(c, FIONBIO, &nonblocking);
        clients_.push_back({static_cast<std::uintptr_t>(c), {}});
    }
    constexpr std::size_t kMaxLine = 64 * 1024;
    for (auto it = clients_.begin(); it != clients_.end();) {
        const SOCKET s = static_cast<SOCKET>(it->socket);
        char buf[4096];
        bool closed = false;
        for (;;) {
            const int n = recv(s, buf, sizeof buf, 0);
            if (n > 0) {
                it->pending.append(buf, static_cast<std::size_t>(n));
                continue;
            }
            closed = n == 0 || WSAGetLastError() != WSAEWOULDBLOCK;
            break;
        }
        for (std::size_t nl; !closed && (nl = it->pending.find('\n')) != std::string::npos;) {
            std::string line = it->pending.substr(0, nl);
            it->pending.erase(0, nl + 1);
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            std::string reply = handler(line) + "\n";
            u_long blocking = 0; // replies are small; send them whole
            ioctlsocket(s, FIONBIO, &blocking);
            closed = send(s, reply.data(), static_cast<int>(reply.size()), 0) !=
                     static_cast<int>(reply.size());
            u_long nonblocking = 1;
            ioctlsocket(s, FIONBIO, &nonblocking);
        }
        if (closed || it->pending.size() > kMaxLine) {
            closesocket(s);
            it = clients_.erase(it);
        } else {
            ++it;
        }
    }
}
bool control_request(std::uint16_t port, const std::string& line, std::string& reply,
                     std::string& error) {
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
        error = "WSAStartup failed";
        return false;
    }
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        error = "socket failed";
        return false;
    }
    DWORD timeout_ms = 500;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout_ms),
               sizeof timeout_ms);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) {
        error = "game not running with --control";
        closesocket(s);
        return false;
    }
    const std::string out = line + "\n";
    send(s, out.data(), static_cast<int>(out.size()), 0);
    reply.clear();
    char buf[4096];
    for (int n; reply.find('\n') == std::string::npos && (n = recv(s, buf, sizeof buf, 0)) > 0;) {
        reply.append(buf, static_cast<std::size_t>(n));
    }
    closesocket(s);
    if (reply.empty()) {
        error = "no reply";
        return false;
    }
    return true;
}
#else
bool control_request(std::uint16_t, const std::string&, std::string&, std::string& error) {
    error = "Windows-only";
    return false;
}
ControlServer::~ControlServer() = default;
bool ControlServer::listen(std::uint16_t, std::string& error) {
    error = "control server is Windows-only";
    return false;
}
void ControlServer::poll(const Handler&) {}
#endif

} // namespace ose::net
