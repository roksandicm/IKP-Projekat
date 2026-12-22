#include "ikp/transport.h"
namespace ikp
{
    // Pause between connection attempts to a child that is not listening yet.
    static const DWORD ConnectRetryMs = 100;
    Transport::Transport(const Topology &topology, uint32_t node_id, InboundSink &inbound, size_t limit)
        : topology_(topology), node_id_(node_id), inbound_(inbound), outgoing_(limit)
    {
        InitializeCriticalSection(&parent_lock_);
    }
    Transport::~Transport()
    {
        stop();
        close_socket(listener_);
        close_socket(parent_);
        children_.for_each([](uint32_t, const ChildConnection &child)
                           {
        SOCKET socket = child.socket;
        close_socket(socket); });
        DeleteCriticalSection(&parent_lock_);
    }
    bool Transport::connect_children(DWORD timeout_ms)
    {
        if (used_ || InterlockedCompareExchange(&stopping_, 0, 0) || children_.size())
            return false;
        const NodeConfig *self = topology_.find(node_id_);
        if (!self || self->kind != NodeKind::Aggregator)
            return false;
        // One deadline for all children. A child that is not listening yet is retried,
        // so the tree may be started in any order within the timeout.
        const ULONGLONG deadline = GetTickCount64() + timeout_ms;
        bool ok = true;
        topology_.for_each([&](uint32_t, const NodeConfig &node)
                           {
        if (!ok || node.parent_id != node_id_)
            return;
        ChildConnection child;
        child.config = node;
        for (;;)
        {
            ULONGLONG now = GetTickCount64();
            if (now >= deadline)
                break;
            // Each attempt may use the whole remaining time. Windows retransmits a refused SYN,
            // so a short per-attempt timeout could abandon a connection the child has just
            // accepted as its only parent, leaving the child unusable.
            child.socket = connect_tcp(node.host, node.port, static_cast<DWORD>(deadline - now));
            if (child.socket != INVALID_SOCKET)
                break;
            Sleep(ConnectRetryMs);
        }
        if (child.socket == INVALID_SOCKET)
        {
            ok = false;
            return;
        }
        if (!children_.insert(node.id, child))
        {
            close_socket(child.socket);
            ok = false;
        } });
        if (!ok)
        {
            children_.for_each([](uint32_t, const ChildConnection &child)
                               {
            SOCKET socket = child.socket;
            close_socket(socket); });
            children_.clear();
        }
        return ok;
    }
    bool Transport::accept_and_start(DWORD timeout_ms)
    {
        const NodeConfig *self = topology_.find(node_id_);
        if (!self || used_ || InterlockedCompareExchange(&stopping_, 0, 0))
            return false;
        SOCKET listener = listen_tcp(self->host, self->port);
        if (listener == INVALID_SOCKET)
            return false;
        SOCKET parent = accept_tcp(listener, timeout_ms);
        close_socket(listener);
        if (parent == INVALID_SOCKET)
            return false;
        if (start(parent))
            return true;
        close_socket(parent);
        return false;
    }
    bool Transport::ready_to_start() const
    {
        const NodeConfig *self = topology_.find(node_id_);
        if (used_ || !self || self->kind != NodeKind::Aggregator)
            return false;
        size_t expected = 0;
        topology_.for_each([&](uint32_t, const NodeConfig &node)
                           {
        if (node.parent_id == node_id_)
            ++expected; });
        return children_.size() == expected;
    }
    bool Transport::launch()
    {
        used_ = true;
        ts_ = CreateThread(nullptr, 0, send_entry, this, 0, nullptr);
        if (ts_)
            tp_ = CreateThread(nullptr, 0, receive_entry, this, 0, nullptr);
        if (tp_)
            return true;
        outgoing_.close();
        if (ts_)
        {
            WaitForSingleObject(ts_, INFINITE);
            CloseHandle(ts_);
            ts_ = nullptr;
        }
        return false;
    }
    bool Transport::start(SOCKET parent)
    {
        if (InterlockedCompareExchange(&stopping_, 0, 0) || parent == INVALID_SOCKET || !ready_to_start())
            return false;
        u_long nonblocking = 1;
        if (ioctlsocket(parent, FIONBIO, &nonblocking))
            return false;
        parent_ = parent;
        if (launch())
            return true;
        parent_ = INVALID_SOCKET;
        return false;
    }
    bool Transport::listen_and_start()
    {
        if (InterlockedCompareExchange(&stopping_, 0, 0) || !ready_to_start() || node_id_ != topology_.root_id())
            return false;
        const NodeConfig *self = topology_.find(node_id_);
        listener_ = listen_tcp(self->host, self->port);
        if (listener_ == INVALID_SOCKET)
            return false;
        if (launch())
            return true;
        close_socket(listener_);
        return false;
    }
    DWORD WINAPI Transport::receive_entry(void *context)
    {
        static_cast<Transport *>(context)->receive_parent();
        return 0;
    }
    DWORD WINAPI Transport::send_entry(void *context)
    {
        static_cast<Transport *>(context)->send_loop();
        return 0;
    }
    void Transport::receive_parent()
    {
        while (parent_ != INVALID_SOCKET || accept_session())
        {
            read_session();
            // stop() must be able to drain results, so it keeps the session socket open.
            if (listener_ == INVALID_SOCKET || InterlockedCompareExchange(&stopping_, 0, 0))
                break;
            close_session();
        }
        // A local stop() is not a parent failure.
        if (!InterlockedCompareExchange(&stopping_, 0, 0))
            InterlockedExchange(&parent_closed_, 1);
    }
    bool Transport::accept_session()
    {
        while (listener_ != INVALID_SOCKET && !InterlockedCompareExchange(&stopping_, 0, 0))
        {
            SOCKET next = accept_tcp(listener_, 100);
            if (next == INVALID_SOCKET)
            {
                Sleep(1); // Avoids spinning if the listener itself reports an error.
                continue;
            }
            EnterCriticalSection(&parent_lock_);
            parent_ = next;
            LeaveCriticalSection(&parent_lock_);
            return true;
        }
        return false;
    }
    void Transport::close_session()
    {
        EnterCriticalSection(&parent_lock_);
        close_socket(parent_);
        LeaveCriticalSection(&parent_lock_);
    }
    void Transport::read_session()
    {
        const NodeConfig *self = topology_.find(node_id_);
        const uint32_t expected = self->parent_id ? self->parent_id : UINT32_MAX;
        while (!InterlockedCompareExchange(&stopping_, 0, 0))
        {
            // Idle connections remain open. Once a frame starts it has a finite deadline.
            fd_set readers;
            FD_ZERO(&readers);
            FD_SET(parent_, &readers);
            timeval timeout{0, 100000};
            int ready = select(0, &readers, nullptr, nullptr, &timeout);
            if (ready == 0)
                continue;
            Message message;
            if (ready == SOCKET_ERROR || !receive_message(parent_, message, 3000, &stopping_) ||
                message.type != MessageType::Query || message.sender_id != expected)
                return;
            if (!inbound_.push(ReceivedMessage{message, Origin::Parent, expected}))
                return;
        }
    }
    void Transport::send_loop()
    {
        OutboundMessage item;
        while (outgoing_.pop(item))
        {
            if (item.to_parent)
                send_to_parent(item.message);
            else if (!send_message(item.socket, item.message))
            {
                InterlockedIncrement(&failures_);
                // A partial frame makes the stream unusable. Keep the handle until destruction.
                shutdown(item.socket, SD_BOTH);
            }
        }
    }
    void Transport::send_to_parent(const Message &message)
    {
        // The lock keeps TP from closing (and Windows from reusing) the handle during a send.
        EnterCriticalSection(&parent_lock_);
        if (parent_ != INVALID_SOCKET && !send_message(parent_, message))
        {
            InterlockedIncrement(&failures_);
            shutdown(parent_, SD_BOTH);
        }
        LeaveCriticalSection(&parent_lock_);
    }
    bool Transport::enqueue_child(uint32_t child_id, const Message &message)
    {
        const ChildConnection *selected = child(child_id);
        if (!used_ || InterlockedCompareExchange(&stopping_, 0, 0) || !selected ||
            message.type != MessageType::Query || !valid_message(message))
            return false;
        Message forwarded = message;
        forwarded.sender_id = node_id_;
        return outgoing_.push(OutboundMessage{selected->socket, forwarded});
    }
    bool Transport::enqueue_parent(const Message &message)
    {
        if (!used_ || InterlockedCompareExchange(&stopping_, 0, 0) || message.type == MessageType::Query ||
            !valid_message(message))
            return false;
        Message forwarded = message;
        forwarded.sender_id = node_id_;
        return outgoing_.push(OutboundMessage{INVALID_SOCKET, forwarded, true});
    }
    void Transport::stop()
    {
        if (InterlockedExchange(&stopping_, 1))
            return;
        inbound_.close();
        outgoing_.close();
        // TP checks stopping_ at least every 100 ms, so it needs no other wake-up.
        if (tp_)
        {
            WaitForSingleObject(tp_, INFINITE);
            CloseHandle(tp_);
            tp_ = nullptr;
        }
        if (ts_)
        {
            WaitForSingleObject(ts_, INFINITE);
            CloseHandle(ts_);
            ts_ = nullptr;
        }
        if (parent_ != INVALID_SOCKET)
            shutdown(parent_, SD_BOTH);
        children_.for_each([](uint32_t, const ChildConnection &child)
                           { shutdown(child.socket, SD_BOTH); });
    }
} // namespace ikp
