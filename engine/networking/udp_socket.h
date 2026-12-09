#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ose::net {

inline constexpr std::size_t kMaxProtocolPacketBytes = 1400;
inline constexpr std::size_t kMaxReceiveBatch = 64;
inline constexpr std::size_t kReceiveBufferBytes = kMaxProtocolPacketBytes + 1;

struct Endpoint {
    std::string address = "127.0.0.1";
    uint16_t port = 0;

    [[nodiscard]] bool operator==(const Endpoint&) const = default;
    [[nodiscard]] std::string to_string() const;
};

struct ReceivedDatagram {
    Endpoint from;
    std::vector<uint8_t> data;
};

// Small non-blocking IPv4 UDP socket. Windows uses Winsock2; Linux/macOS use
// POSIX sockets. Gameplay uses a custom protocol on top; this layer only moves
// datagrams.
class UdpSocket {
  public:
    UdpSocket();
    ~UdpSocket();

    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    [[nodiscard]] bool open(std::string& error);
    [[nodiscard]] bool bind_address(const std::string& address, uint16_t port, std::string& error);
    [[nodiscard]] bool set_non_blocking(std::string& error);
    void close();

    [[nodiscard]] bool is_open() const;
    [[nodiscard]] uint16_t local_port() const {
        return local_port_;
    }

    [[nodiscard]] bool send_to(const Endpoint& to, std::span<const uint8_t> data,
                               std::string& error) const;

    // Returns every datagram currently queued. Non-blocking; `error` is optional.
    [[nodiscard]] std::vector<ReceivedDatagram> receive_all(std::string* error);

  private:
#if defined(_WIN32)
    using NativeSocket = uintptr_t;
    static constexpr NativeSocket kInvalidSocket = ~static_cast<NativeSocket>(0);
#else
    using NativeSocket = int;
    static constexpr NativeSocket kInvalidSocket = -1;
#endif

    NativeSocket socket_ = kInvalidSocket;
    uint16_t local_port_ = 0;
};

} // namespace ose::net
