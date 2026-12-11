#include "engine/networking/udp_socket.h"

#include <gtest/gtest.h>

#include <chrono>
#include <iterator>
#include <thread>
#include <vector>

namespace {

using namespace ose::net;

[[nodiscard]] std::vector<ReceivedDatagram>
receive_for_test(UdpSocket& receiver, std::string& error, std::size_t minimum = 1) {
    std::vector<ReceivedDatagram> received;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (std::chrono::steady_clock::now() < deadline) {
        std::vector<ReceivedDatagram> packets = receiver.receive_all(&error);
        received.insert(received.end(), std::make_move_iterator(packets.begin()),
                        std::make_move_iterator(packets.end()));
        if (received.size() >= minimum) {
            return received;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::vector<ReceivedDatagram> packets = receiver.receive_all(&error);
    received.insert(received.end(), std::make_move_iterator(packets.begin()),
                    std::make_move_iterator(packets.end()));
    return received;
}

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

    std::vector<ReceivedDatagram> received = receive_for_test(receiver, error);

    ASSERT_FALSE(received.empty());
    EXPECT_EQ(received.front().data, payload);
    EXPECT_EQ(received.front().from.port, sender.local_port());
    EXPECT_EQ(received.front().from.address, "127.0.0.1");
}

TEST(UdpSocket, AcceptsPacketBelowProtocolMaximum) {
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
    std::vector<uint8_t> payload(kMaxProtocolPacketBytes - 1, 0x5A);
    ASSERT_TRUE(sender.send_to(target, payload, error)) << error;

    const std::vector<ReceivedDatagram> received = receive_for_test(receiver, error);
    ASSERT_EQ(received.size(), 1u);
    EXPECT_EQ(received.front().data, payload);
}

TEST(UdpSocket, AcceptsPacketExactlyAtProtocolMaximum) {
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
    std::vector<uint8_t> payload(kMaxProtocolPacketBytes, 0xA5);
    ASSERT_TRUE(sender.send_to(target, payload, error)) << error;

    const std::vector<ReceivedDatagram> received = receive_for_test(receiver, error);
    ASSERT_EQ(received.size(), 1u);
    EXPECT_EQ(received.front().data, payload);
}

TEST(UdpSocket, RejectsPacketAboveProtocolMaximum) {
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
    ASSERT_TRUE(sender.send_to(target, std::vector<uint8_t>(kMaxProtocolPacketBytes + 1, 0), error))
        << error;

    const std::vector<ReceivedDatagram> received = receive_for_test(receiver, error, 0);
    EXPECT_TRUE(received.empty());
}

TEST(UdpSocket, RejectsDatagramLargerThanReceiveBuffer) {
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
    ASSERT_TRUE(sender.send_to(target, std::vector<uint8_t>(4096, 0), error)) << error;

    const std::vector<ReceivedDatagram> received = receive_for_test(receiver, error, 0);
    EXPECT_TRUE(received.empty());
}

TEST(UdpSocket, MultipleDatagramsInOneReceiveCycle) {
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
    for (uint8_t i = 0; i < 3; ++i) {
        ASSERT_TRUE(sender.send_to(target, std::vector<uint8_t>{i}, error)) << error;
    }

    const std::vector<ReceivedDatagram> received = receive_for_test(receiver, error, 3);
    ASSERT_EQ(received.size(), 3u);
    EXPECT_EQ(received[0].data, (std::vector<uint8_t>{0}));
    EXPECT_EQ(received[1].data, (std::vector<uint8_t>{1}));
    EXPECT_EQ(received[2].data, (std::vector<uint8_t>{2}));
}

TEST(UdpSocket, ReceiveBatchIsBounded) {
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
    for (std::size_t i = 0; i < kMaxReceiveBatch; ++i) {
        ASSERT_TRUE(sender.send_to(target, std::vector<uint8_t>{1}, error)) << error;
    }

    const std::vector<ReceivedDatagram> received = receive_for_test(receiver, error);
    EXPECT_FALSE(received.empty());
    EXPECT_LE(received.size(), kMaxReceiveBatch);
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
