#include "UdpSocket.h"
#include <chrono>
#include <stdexcept>
#include <thread>

namespace
{
    using namespace libe;

    void Require(bool condition, const char* reason)
    {
        if (!condition)
        {
            throw std::runtime_error(reason);
        }
    }

    UdpReceiveResult Receive(UdpSocket& socket, std::span<std::byte> buffer)
    {
        using namespace std::chrono_literals;
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        do
        {
            const auto result = socket.ReceiveFrom(buffer);
            if (result.Error != std::errc::operation_would_block)
            {
                return result;
            }
            std::this_thread::sleep_for(1ms);
        } while (std::chrono::steady_clock::now() < deadline);

        throw std::runtime_error("UDP loopback receive timed out.");
    }
}

int RunUdpSocketTests()
{
    using namespace libe;

    UdpSocket client(Ipv4Endpoint::Loopback(0));
    std::array<std::byte, 3> buffer = {};
    constexpr std::array payload = {std::byte{0xff}, std::byte{0}, std::byte{1}};
    Ipv4Endpoint destination;
    {
        UdpSocket server(Ipv4Endpoint::Loopback(0));
        destination = server.GetLocalEndpoint();
        Require(destination.Port != 0, "Missing ephemeral UDP port.");
        Require(server.ReceiveFrom(buffer).Error == std::errc::operation_would_block, "Expected an empty queue.");

        bool rejected = false;
        try
        {
            UdpSocket duplicate(destination);
        }
        catch (const std::system_error&)
        {
            rejected = true;
        }
        Require(rejected, "An occupied UDP port was bound twice.");

        Require(!client.SendTo(destination, payload), "UDP send failed.");
        const auto truncated = Receive(server, std::span(buffer).first(2));
        Require(truncated.Error == std::errc::message_size && truncated.Size == 0, "Accepted partial payload.");
        Require(server.ReceiveFrom(buffer).Error == std::errc::operation_would_block, "Truncated packet still queued.");

        Require(!client.SendTo(destination, payload), "Second UDP send failed.");
        const auto request = Receive(server, buffer);
        Require(!request.Error && request.Size == payload.size() && buffer == payload, "Exact-fit payload lost.");
        Require(request.Sender == client.GetLocalEndpoint(), "Wrong sender address or port.");

        Require(!server.SendTo(request.Sender, {}), "Empty UDP send failed.");
        const auto response = Receive(client, buffer);
        Require(!response.Error && response.Size == 0 && response.Sender == destination, "Empty packet lost.");
    }

    UdpSocket rebound(destination);
    Require(rebound.GetLocalEndpoint() == destination, "Failed to release the UDP port.");
    return 0;
}

#if !defined(LIBE_TEST_SUITE)
int main()
{
    return RunUdpSocketTests();
}
#endif
