#pragma once
#include "ikp/network.h"
#include "ikp/outbound_queue.h"
#include "ikp/topology.h"
namespace ikp
{
    // Which side of the tree a received message came from.
    enum class Origin
    {
        Parent,
        Child
    };
    // Local record placed into the receive buffer: the message plus its origin.
    // peer_id is the configured ID of the neighbour (UINT32_MAX for Data Source).
    struct ReceivedMessage
    {
        Message message;
        Origin origin = Origin::Parent;
        uint32_t peer_id = 0;
    };
    // Receive buffer interface. Student 2 implements it with the synchronized circular buffer.
    class InboundSink
    {
    public:
        virtual ~InboundSink() = default;
        // Stores a message, blocking while full. Returns false after close().
        virtual bool push(const ReceivedMessage &message) = 0;
        // Must wake blocked push/pop operations. Called on final transport shutdown.
        virtual void close() = 0;
    };
    // Connection to one direct child: its configuration and the connected socket.
    struct ChildConnection
    {
        NodeConfig config;
        SOCKET socket = INVALID_SOCKET;
    };

    // Network part of one Propagator / aggregator node:
    //  - TP thread reads queries from the parent (or Data Source) into InboundSink,
    //  - TS thread sends every outgoing frame (to children and to the parent),
    //  - children_ holds one TCP connection per direct child (read by Student 2's TC).
    // Lifecycle: connect_children -> accept_and_start / listen_and_start / start -> ... -> stop.
    // Inner nodes serve one parent session. The root may serve Data Sources one after another.
    class Transport
    {
        const Topology &topology_;
        uint32_t node_id_;
        InboundSink &inbound_;
        HashMap<uint32_t, ChildConnection> children_;
        OutboundQueue outgoing_;
        // Written only by TP (after start). TS reads it under parent_lock_.
        SOCKET parent_ = INVALID_SOCKET;
        // Open only in listen_and_start mode; TP accepts the next Data Source on it.
        SOCKET listener_ = INVALID_SOCKET;
        CRITICAL_SECTION parent_lock_;
        HANDLE tp_ = nullptr;
        HANDLE ts_ = nullptr;
        volatile LONG stopping_ = 0;
        volatile LONG failures_ = 0;
        volatile LONG parent_closed_ = 0;
        bool used_ = false;
        static DWORD WINAPI receive_entry(void *context);
        static DWORD WINAPI send_entry(void *context);
        // TP body: serves the parent session, or consecutive sessions while listener_ is open.
        void receive_parent();
        // Validates frames of one session and pushes queries. Returns when the session ends.
        void read_session();
        // Waits for the next Data Source. Returns false when stopping.
        bool accept_session();
        // Closes the finished session. Waits until TS is not using the socket.
        void close_session();
        // Sends one frame to the current parent. Dropped silently if none is connected.
        void send_to_parent(const Message &message);
        // True if this instance was never started and all children are connected.
        bool ready_to_start() const;
        // Creates TS and TP. On failure no thread is left running.
        bool launch();
        // TS body: pops the outbound FIFO and sends each frame until the queue is drained.
        void send_loop();

    public:
        // topology must outlive the transport. queue_limit bounds the outbound FIFO.
        Transport(const Topology &topology, uint32_t node_id, InboundSink &inbound, size_t queue_limit = 4096);
        // Calls stop() and closes all sockets.
        ~Transport();
        Transport(const Transport &) = delete;
        Transport &operator=(const Transport &) = delete;
        // Connects to every direct child from the topology. A child that is not
        // listening yet is retried until timeout_ms expires (shared by all children).
        // Call before starting TC/TOZ. On failure no child connection is kept.
        bool connect_children(DWORD timeout_ms = 30000);
        // Listens on this node's configured endpoint, accepts one parent, then starts TP/TS.
        bool accept_and_start(DWORD timeout_ms = 30000);
        // Root only: listens and starts TP/TS at once, then serves Data Sources one after
        // another until stop(). A closed or invalid session does not set parent_closed().
        bool listen_and_start();
        // Starts TP/TS on an already accepted parent socket. Takes ownership only on success.
        // Parent identity comes from the topology; the root expects source ID UINT32_MAX.
        bool start(SOCKET parent);
        // Queues a Query for one child. senderId is replaced with this node's ID.
        // Returns false for an unknown child, a non-Query message, or after stop().
        bool enqueue_child(uint32_t child_id, const Message &message);
        // Queues a Result/Update for the parent. senderId is replaced with this node's ID.
        bool enqueue_parent(const Message &message);
        // Connection to a direct child, or nullptr. Valid until destruction.
        const ChildConnection *child(uint32_t id) const
        {
            return children_.find(id);
        }
        // Calls visitor(childId, connection) for every direct child.
        template <class Visitor>
        void for_each_child(Visitor visitor) const
        {
            children_.for_each(visitor);
        }
        uint32_t node_id() const
        {
            return node_id_;
        }
        // Number of frames TS failed to send. Each failure shuts down that connection.
        LONG failures()
        {
            return InterlockedCompareExchange(&failures_, 0, 0);
        }
        // True when the parent connection broke or sent an invalid frame.
        // A local stop() does not set it.
        bool parent_closed()
        {
            return InterlockedCompareExchange(&parent_closed_, 0, 0) != 0;
        }
        // Graceful shutdown: closes the receive buffer, drains TS, shuts sockets down
        // and joins TP/TS. Socket handles stay allocated until destruction so external
        // threads can finish safely. Order: stop producers, stop(), join TC/TOZ/pool,
        // then destroy the transport.
        void stop();
    };
} // namespace ikp
