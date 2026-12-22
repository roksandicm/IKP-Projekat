#pragma once
#include "ikp/topology.h"
#include "ikp/turnout_history.h"
namespace ikp
{
    // Data Destination (polling station): a leaf of the tree with one parent connection.
    // Its thread accepts the parent and answers queries from the turnout history.
    // publish() records a new state and sends it to the parent as an unsolicited Update.
    class Station
    {
        const NodeConfig config_;
        const uint64_t registered_;
        TurnoutHistory history_;
        SOCKET listener_ = INVALID_SOCKET;
        SOCKET parent_ = INVALID_SOCKET;
        HANDLE thread_ = nullptr;
        DWORD accept_timeout_ms_ = 0;
        volatile LONG stopping_ = 0;
        volatile LONG connected_ = 0;
        volatile LONG running_ = 0;
        // Results and Updates share one socket, so their frames must not interleave.
        CRITICAL_SECTION send_lock_;

        static DWORD WINAPI entry(void *context);
        // Accepts the parent, then answers queries until the connection ends or stop().
        void run();
        bool accept_parent();
        // Builds the Result for one query from the history.
        Message answer(const Message &query);
        // Sends one frame. After a failure the connection is shut down, because a
        // partially sent frame makes the stream unusable.
        bool send(const Message &message);

    public:
        // The history starts with 0 voters at the current time.
        Station(const NodeConfig &config, uint64_t registered);
        // Calls stop() and closes all sockets.
        ~Station();
        Station(const Station &) = delete;
        Station &operator=(const Station &) = delete;
        // Listens on the configured endpoint and starts the thread. One use per instance.
        bool start(DWORD accept_timeout_ms = 30000);
        // Records that voted people have voted so far and sends an Update.
        // Returns false if voted is not valid or there is no parent connection.
        bool publish(uint64_t voted);
        // True once the parent has connected.
        bool connected();
        // False when the parent has disconnected, or did not connect in time.
        bool running();
        // Graceful shutdown: ends the connection and joins the thread.
        void stop();
    };
} // namespace ikp
