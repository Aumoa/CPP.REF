# UDP datagrams

A client and a dedicated server can each own a `libe::UdpSocket`. Add
`"libe.Networking"` to the consuming module's `PrivateDependencies` or
`PublicDependencies` if its public headers expose socket types. This native
module depends on Core and uses Winsock on Windows and POSIX sockets on Unix.
Selecting a Server target alone opens no port.

## Loopback example

Keep the sockets alive across ticks. For a local test in one process, let the OS
choose both ports. A separate client needs the server's actual address and port.

```cpp
#include "UdpSocket.h"

using namespace libe;

UdpSocket server(Ipv4Endpoint::Loopback(0));
UdpSocket client(Ipv4Endpoint::Loopback(0));
const std::array request = {std::byte{1}, std::byte{2}};
if (const auto error = client.SendTo(server.GetLocalEndpoint(), request))
{
    throw std::system_error(error, "SendTo");
}
```

Poll from the owner's tick. Bound the number of attempts so even a queue full
of invalid packets leaves time for simulation. The example echoes local test
traffic. Use the same receive operation on the client to read the reply.

```cpp
std::error_code PollLoopback(UdpSocket& socket)
{
    std::array<std::byte, 1200> buffer;
    for (int attempt = 0; attempt < 32; ++attempt)
    {
        const auto packet = socket.ReceiveFrom(buffer);
        if (packet.Error == std::errc::operation_would_block)
        {
            break;
        }
        if (packet.Error == std::errc::message_size)
        {
            continue;
        }
        if (packet.Error)
        {
            return packet.Error;
        }

        const auto payload = std::span(buffer).first(packet.Size);
        if (const auto error = socket.SendTo(packet.Sender, payload))
        {
            return error;
        }
    }
    return {};
}
```

## Lifetime and errors

- Construction opens and binds a nonblocking IPv4 socket. Failure throws
  `std::system_error` and releases acquired resources. Destruction closes it.
  An owner can use `std::optional<UdpSocket>` and call `emplace` in `BeginPlay`
  and `reset` in `EndPlay`. Serialize access and destruction on the owning thread.
- `Ipv4Endpoint::Loopback(port)` binds to 127.0.0.1.
  `Ipv4Endpoint::Any(port)` binds all local IPv4 interfaces. Its wildcard
  address is unsuitable as a remote destination. For a specific interface
  use `Ipv4Endpoint{.Address = {192, 0, 2, 1}, .Port = 7777}` with your address.
- Each call borrows the supplied span for that call only. A successful
  receive returns one complete datagram, including a possible zero-byte
  payload. Disregard the buffer and sender on error. A truncated datagram
  is consumed with `std::errc::message_size`.
- Send success means the local socket accepted the datagram. Payloads above
  65,507 bytes return `std::errc::message_size`. The network can impose a lower
  limit. Either operation can return `std::errc::operation_would_block`.
  Other failures are reported as error codes. There is no internal retry queue.
- UDP offers no delivery or ordering guarantee. A source address does not
  establish player identity. Session admission, authentication, replication
  and Steam integration are outside this module.
