#include "engine/networking/udp_socket.h"

#include <array>
#include <cstring>
#include <mutex>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace ose::net {
namespace {

#if defined(_WIN32)
[[nodiscard]] bool ensure_winsock(std::string& error) {
    static std::once_flag once;
    static int startup_result = 0;
    std::call_once(once, [] {
        WSADATA data{};
        startup_result = WSAStartup(MAKEWORD(2, 2), &data);
    });
    if (startup_result != 0) {
        error = "WSAStartup failed with code " + std::to_string(startup_result);
        return false;
    }
    return true;
}

[[nodiscard]] std::string last_socket_error(const char* what) {
    return std::string{what} + " failed (WSA error " + std::to_string(WSAGetLastError()) + ")";
}

[[nodiscard]] bool benign_receive_error() {
    const int code = WSAGetLastError();
    // WSAECONNRESET is common on Windows UDP when a peer closes; it is not fatal.
    return code == WSAEWOULDBLOCK || code == WSAECONNRESET || code == WSAEMSGSIZE;
}
#else
[[nodiscard]] bool ensure_winsock(std::string&) {
    return true;
}

[[nodiscard]] std::string last_socket_error(const char* what) {
    return std::string{what} + " failed (errno " + std::to_string(errno) + ")";
}

[[nodiscard]] bool benign_receive_error() {
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == ECONNRESET || errno == EMSGSIZE;
}
#endif

} // namespace

std::string Endpoint::to_string() const {
    return address + ":" + std::to_string(port);
}

UdpSocket::UdpSocket() = default;
UdpSocket::~UdpSocket() {
    close();
}

bool UdpSocket::open(std::string& error) {
    close();
    if (!ensure_winsock(error)) {
        return false;
    }

#if defined(_WIN32)
    const SOCKET handle = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (handle == INVALID_SOCKET) {
        error = last_socket_error("socket");
        return false;
    }
    socket_ = static_cast<NativeSocket>(handle);
#else
    const int handle = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (handle < 0) {
        error = last_socket_error("socket");
        return false;
    }
    socket_ = handle;
#endif
    local_port_ = 0;
    return true;
}

bool UdpSocket::bind_address(const std::string& address, uint16_t port, std::string& error) {
    if (!is_open()) {
        error = "bind called on a closed socket";
        return false;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (::inet_pton(AF_INET, address.c_str(), &addr.sin_addr) != 1) {
        error = "invalid IPv4 address: " + address;
        return false;
    }

    if (::bind(static_cast<NativeSocket>(socket_), reinterpret_cast<const sockaddr*>(&addr),
               sizeof(addr)) != 0) {
        error = last_socket_error("bind");
        return false;
    }

    sockaddr_in bound{};
#if defined(_WIN32)
    int length = static_cast<int>(sizeof(bound));
#else
    socklen_t length = sizeof(bound);
#endif
    if (::getsockname(static_cast<NativeSocket>(socket_), reinterpret_cast<sockaddr*>(&bound),
                      &length) == 0) {
        local_port_ = ntohs(bound.sin_port);
    }
    return true;
}

bool UdpSocket::set_non_blocking(std::string& error) {
    if (!is_open()) {
        error = "set_non_blocking called on a closed socket";
        return false;
    }

#if defined(_WIN32)
    u_long mode = 1;
    if (::ioctlsocket(static_cast<SOCKET>(socket_), FIONBIO, &mode) != 0) {
        error = last_socket_error("ioctlsocket(FIONBIO)");
        return false;
    }
#else
    const int flags = ::fcntl(static_cast<int>(socket_), F_GETFL, 0);
    if (flags < 0 || ::fcntl(static_cast<int>(socket_), F_SETFL, flags | O_NONBLOCK) < 0) {
        error = last_socket_error("fcntl(O_NONBLOCK)");
        return false;
    }
#endif
    return true;
}

void UdpSocket::close() {
    if (!is_open()) {
        return;
    }
#if defined(_WIN32)
    ::closesocket(static_cast<SOCKET>(socket_));
#else
    ::close(static_cast<int>(socket_));
#endif
    socket_ = kInvalidSocket;
    local_port_ = 0;
}

bool UdpSocket::is_open() const {
    return socket_ != kInvalidSocket;
}

bool UdpSocket::send_to(const Endpoint& to, std::span<const uint8_t> data,
                        std::string& error) const {
    if (!is_open()) {
        error = "send_to called on a closed socket";
        return false;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(to.port);
    if (::inet_pton(AF_INET, to.address.c_str(), &addr.sin_addr) != 1) {
        error = "invalid destination address: " + to.address;
        return false;
    }

    const int sent = ::sendto(
        static_cast<NativeSocket>(socket_), reinterpret_cast<const char*>(data.data()),
        static_cast<int>(data.size()), 0, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));

    if (sent < 0 || static_cast<std::size_t>(sent) != data.size()) {
        error = last_socket_error("sendto");
        return false;
    }
    return true;
}

std::vector<ReceivedDatagram> UdpSocket::receive_all(std::string* error) {
    std::vector<ReceivedDatagram> packets;
    if (!is_open()) {
        if (error != nullptr) {
            *error = "receive_all called on a closed socket";
        }
        return packets;
    }

    packets.reserve(kMaxReceiveBatch);
    std::array<uint8_t, kReceiveBufferBytes> buffer{};
    std::size_t datagrams_this_call = 0;
    for (;;) {
        if (datagrams_this_call >= kMaxReceiveBatch) {
            break;
        }
        sockaddr_in from{};
#if defined(_WIN32)
        int length = static_cast<int>(sizeof(from));
#else
        socklen_t length = sizeof(from);
#endif
        const int received =
            ::recvfrom(static_cast<NativeSocket>(socket_), reinterpret_cast<char*>(buffer.data()),
                       static_cast<int>(buffer.size()),
#if defined(_WIN32)
                       0,
#else
                       MSG_TRUNC,
#endif
                       reinterpret_cast<sockaddr*>(&from), &length);

        if (received >= 0) {
            ++datagrams_this_call;
            if (static_cast<std::size_t>(received) > kMaxProtocolPacketBytes) {
                continue;
            }
            char ip[INET_ADDRSTRLEN]{};
            if (::inet_ntop(AF_INET, &from.sin_addr, ip, sizeof(ip)) != nullptr) {
                ReceivedDatagram packet;
                packet.from.address = ip;
                packet.from.port = ntohs(from.sin_port);
                packet.data.assign(buffer.begin(),
                                   buffer.begin() + static_cast<std::size_t>(received));
                packets.push_back(std::move(packet));
            }
            continue;
        }

        if (benign_receive_error()) {
#if defined(_WIN32)
            if (WSAGetLastError() == WSAEMSGSIZE) {
                ++datagrams_this_call;
                continue;
            }
#endif
            break;
        }
        if (error != nullptr) {
            *error = last_socket_error("recvfrom");
        }
        break;
    }

    return packets;
}

} // namespace ose::net
