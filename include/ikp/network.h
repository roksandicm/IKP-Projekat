#pragma once
#include "ikp/protocol.h"
// Winsock 2 must precede windows.h to avoid legacy winsock.h declarations.
// clang-format off
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
// clang-format on
namespace ikp
{
    // RAII wrapper for WSAStartup/WSACleanup. Create one per process before any socket.
    class Winsock
    {
        bool ready_;

    public:
        Winsock();
        ~Winsock();
        // True if WSAStartup succeeded.
        bool ready() const
        {
            return ready_;
        }
        Winsock(const Winsock &) = delete;
        Winsock &operator=(const Winsock &) = delete;
    };
    // TCP helpers for numeric IPv4 addresses. All sockets are nonblocking and every
    // operation has a total deadline, so no call blocks forever.

    // Connects to host:port. Returns INVALID_SOCKET on refusal or timeout.
    SOCKET connect_tcp(const char *host, uint16_t port, DWORD timeout_ms = 3000);
    // Binds and listens on host:port (port 0 = any free port).
    SOCKET listen_tcp(const char *host, uint16_t port);
    // Waits for one incoming connection on listener. Returns INVALID_SOCKET on timeout.
    SOCKET accept_tcp(SOCKET listener, DWORD timeout_ms = 3000);
    // Encodes and sends one complete 64-byte frame.
    bool send_message(SOCKET socket, const Message &message, DWORD timeout_ms = 3000);
    // Receives one complete frame (handles TCP segmentation) and decodes it.
    // Returns false on timeout, closed connection, invalid frame, or when *cancel becomes nonzero.
    bool receive_message(SOCKET socket, Message &message, DWORD timeout_ms = 3000,
                         volatile LONG *cancel = nullptr);
    // Shuts down and closes the socket, then sets it to INVALID_SOCKET.
    void close_socket(SOCKET &socket);
} // namespace ikp
