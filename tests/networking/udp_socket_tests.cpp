#include "engine/networking/udp_socket.h"

#include <gtest/gtest.h>

#include <chrono>
#include <thread>
#include <vector>

namespace {

using namespace ose::net;

TEST(UdpSocket, LoopbackDatagramDelivery) {
    UdpSocket sender;
    UdpSocket receiver;
    std::string error;
    ASSERT_TRUE(sender.open(error)) << error;
    ASSERT_TRUE(sender.bind_address("127.0.0.1", 0, error)) << error;
    ASSERT_TRUE(sender.set_non_blocking(error)) << error;
    ASSERT_TRUE(receiver.open(error)) << error;
    ASSERT_TRUE(receiver.bind_address("127.0.0.1", 0, error)) << error;
    ASSERT_TRUE(receiver.set_non_blocking(error)) << error;

    const Endpoint target{"127.0.0.1", receiver.local_port()};
    const std::vector<uint8_t> payload{1, 2, 3, 4, 5};
    ASSERT_TRUE(sender.send_to(target, payload, error)) << error;

    std::vector<ReceivedDatagram> received;
    for (int attempt = 0; attempt < 200 && received.empty(); ++attempt) {
        received = receiver.receive_all(&error);
        if (received.empty()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    ASSERT_FALSE(received.empty());
    EXPECT_EQ(received.front().data, payload);
    EXPECT_EQ(received.front().from.port, sender.local_port());
    EXPECT_EQ(received.front().from.address, "127.0.0.1");
}

TEST(UdpSocket, NonBlockingReceiveIsEmpty) {
    UdpSocket socket;
    std::string error;
    ASSERT_TRUE(socket.open(error)) << error;
    ASSERT_TRUE(socket.bind_address("127.0.0.1", 0, error)) << error;
    ASSERT_TRUE(socket.set_non_blocking(error)) << error;

    std::string receive_error;
    const auto packets = socket.receive_all(&receive_error);
    EXPECT_TRUE(packets.empty());
    EXPECT_TRUE(receive_error.empty());
}

} // namespace
