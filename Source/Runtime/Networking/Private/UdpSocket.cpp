#include "UdpSocket.h"
#include "PlatformDefines.h"
#include <algorithm>
#include <cstring>

#if PLATFORM_WINDOWS
#pragma push_macro("TEXT")
#undef TEXT
#include <winsock2.h>
#pragma pop_macro("TEXT")
#else
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>
#endif

namespace libe
{
    namespace
    {
        // IPv4 total length minus the minimum IP and UDP headers.
        constexpr size_t kMaxPayload = 65535 - 20 - 8;

#if PLATFORM_WINDOWS
        using SocketLength = int;
        constexpr SOCKET kInvalidSocket = INVALID_SOCKET;
#else
        using SocketLength = socklen_t;
        constexpr int kInvalidSocket = -1;
#endif

        std::error_code SocketError() noexcept
        {
#if PLATFORM_WINDOWS
            const int error = WSAGetLastError();
            if (error == WSAEWOULDBLOCK)
            {
                return std::make_error_code(std::errc::operation_would_block);
            }
            if (error == WSAEMSGSIZE)
            {
                return std::make_error_code(std::errc::message_size);
            }
            return std::error_code(error, std::system_category());
#else
            const int error = errno;
            if (error == EAGAIN || error == EWOULDBLOCK)
            {
                return std::make_error_code(std::errc::operation_would_block);
            }
            return std::error_code(error, std::generic_category());
#endif
        }

        sockaddr_in ToNative(Ipv4Endpoint endpoint) noexcept
        {
            sockaddr_in address = {};
#if PLATFORM_MACOS || PLATFORM_IOS
            address.sin_len = sizeof(address);
#endif
            address.sin_family = AF_INET;
            address.sin_port = htons(endpoint.Port);
            std::memcpy(&address.sin_addr, endpoint.Address.data(), endpoint.Address.size());
            return address;
        }

        Ipv4Endpoint FromNative(const sockaddr_in& address) noexcept
        {
            Ipv4Endpoint endpoint
            {
                .Port = ntohs(address.sin_port),
            };
            std::memcpy(endpoint.Address.data(), &address.sin_addr, endpoint.Address.size());
            return endpoint;
        }
    }

    struct UdpSocket::State
    {
#if PLATFORM_WINDOWS
        SOCKET Handle = kInvalidSocket;

        State()
        {
            WSADATA data;
            const int error = WSAStartup(MAKEWORD(2, 2), &data);
            if (error != 0)
            {
                throw std::system_error(error, std::system_category(), "WSAStartup");
            }
        }

        ~State()
        {
            if (Handle != kInvalidSocket)
            {
                closesocket(Handle);
            }
            WSACleanup();
        }
#else
        int Handle = kInvalidSocket;

        ~State()
        {
            if (Handle != kInvalidSocket)
            {
                close(Handle);
            }
        }
#endif
        Ipv4Endpoint Local;
    };

    UdpSocket::UdpSocket(Ipv4Endpoint local)
        : m_state(std::make_unique<State>())
    {
        auto& handle = m_state->Handle;
#if PLATFORM_WINDOWS
        handle = WSASocketW(AF_INET, SOCK_DGRAM, IPPROTO_UDP, nullptr, 0, WSA_FLAG_NO_HANDLE_INHERIT);
#elif PLATFORM_LINUX || PLATFORM_ANDROID
        handle = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_UDP);
#else
        handle = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
#endif
        if (handle == kInvalidSocket)
        {
            throw std::system_error(SocketError(), "socket");
        }

#if PLATFORM_WINDOWS
        u_long enabled = 1;
        if (ioctlsocket(handle, FIONBIO, &enabled) != 0)
        {
            throw std::system_error(SocketError(), "ioctlsocket");
        }
#elif !PLATFORM_LINUX && !PLATFORM_ANDROID
        const int flags = fcntl(handle, F_GETFL);
        if (flags == -1 || fcntl(handle, F_SETFL, flags | O_NONBLOCK) == -1 ||
            fcntl(handle, F_SETFD, FD_CLOEXEC) == -1)
        {
            throw std::system_error(SocketError(), "fcntl");
        }
#endif

        auto address = ToNative(local);
        if (bind(handle, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
        {
            throw std::system_error(SocketError(), "bind");
        }

        SocketLength length = sizeof(address);
        if (getsockname(handle, reinterpret_cast<sockaddr*>(&address), &length) != 0)
        {
            throw std::system_error(SocketError(), "getsockname");
        }
        m_state->Local = FromNative(address);
    }

    UdpSocket::~UdpSocket() noexcept = default;

    Ipv4Endpoint UdpSocket::GetLocalEndpoint() const noexcept
    {
        return m_state->Local;
    }

    std::error_code UdpSocket::SendTo(Ipv4Endpoint peer, std::span<const std::byte> bytes) noexcept
    {
        if (bytes.size() > kMaxPayload)
        {
            return std::make_error_code(std::errc::message_size);
        }

        const auto address = ToNative(peer);
        const auto* data = bytes.empty() ? "" : reinterpret_cast<const char*>(bytes.data());
        const auto sent = sendto(m_state->Handle, data, static_cast<int>(bytes.size()), 0,
            reinterpret_cast<const sockaddr*>(&address), sizeof(address));
        if (sent < 0)
        {
            return SocketError();
        }
        if (static_cast<size_t>(sent) != bytes.size())
        {
            return std::make_error_code(std::errc::io_error);
        }
        return {};
    }

    UdpReceiveResult UdpSocket::ReceiveFrom(std::span<std::byte> buffer) noexcept
    {
        sockaddr_in address = {};
#if PLATFORM_WINDOWS
        int length = sizeof(address);
        char empty;
        auto* data = buffer.empty() ? &empty : reinterpret_cast<char*>(buffer.data());
        const auto received = recvfrom(m_state->Handle, data, static_cast<int>(std::min(buffer.size(), kMaxPayload)),
            0, reinterpret_cast<sockaddr*>(&address), &length);
#else
        // recvfrom alone cannot distinguish an exact fit from a truncated datagram on POSIX.
        iovec segment = {buffer.data(), std::min(buffer.size(), kMaxPayload)};
        msghdr message = {};
        message.msg_name = &address;
        message.msg_namelen = sizeof(address);
        message.msg_iov = &segment;
        message.msg_iovlen = 1;
        const auto received = recvmsg(m_state->Handle, &message, 0);
#endif
        if (received < 0)
        {
            return UdpReceiveResult
            {
                .Error = SocketError(),
            };
        }
#if !PLATFORM_WINDOWS
        if ((message.msg_flags & MSG_TRUNC) != 0)
        {
            return UdpReceiveResult
            {
                .Error = std::make_error_code(std::errc::message_size),
            };
        }
#endif

        return UdpReceiveResult
        {
            .Error = {},
            .Sender = FromNative(address),
            .Size = static_cast<size_t>(received),
        };
    }
}
