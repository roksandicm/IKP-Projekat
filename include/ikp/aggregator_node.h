#pragma once
#include "ikp/child_state_table.h"
#include "ikp/inbound_buffer.h"
#include "ikp/query_table.h"
#include "ikp/routing.h"
#include "ikp/thread_pool.h"

namespace ikp
{
    // One aggregator process: Transport (TP/TS, Student 1) + TC + TOZ + 3 workers + watchdog.
    class AggregatorNode
    {
        // One pool job. sequence is the order in which TOZ took the message from the buffer.
        struct WorkItem
        {
            AggregatorNode *node;
            ReceivedMessage message;
            uint64_t sequence;
        };
        // Declaration order matters: buffer_ must exist before transport_.
        const Topology &topology_;
        uint32_t id_;
        DWORD timeout_ms_;
        InboundBuffer buffer_;
        Transport transport_;
        QueryTable table_;
        ChildStateTable states_;
        ThreadPool pool_;
        HANDLE tc_ = nullptr, toz_ = nullptr, watchdog_ = nullptr;
        volatile LONG stopping_ = 0;
        volatile LONG stopped_ = 0;

        static DWORD WINAPI tc_entry(void *context);
        static DWORD WINAPI toz_entry(void *context);
        static DWORD WINAPI watchdog_entry(void *context);
        static void job_entry(void *context);
        // TC: receives Results/Updates from all children with one WSAPoll.
        void tc_loop();
        // TOZ: takes messages from the buffer and hands each one to a pool worker.
        void toz_loop();
        // Every 100 ms: sends one coalesced Update and finishes queries past their deadline.
        void watchdog_loop();
        // Worker entry: selects the handler by origin and message type.
        void handle(const WorkItem &item);
        // Routes a query to the children, or answers at once if that is not possible.
        void handle_query(const Message &query);
        // Adds a child's answer; the last one sends the aggregated Result to the parent.
        void handle_result(const Message &result, uint32_t child_id);
        // Finishes queries waiting for a disconnected child without waiting for the deadline.
        void child_lost(uint32_t child_id);
        // Sends the parent an empty Result with the given status.
        void reply(const Message &query, Status status);

    public:
        // The query deadline of a node is per_level_ms * (height of its subtree).
        AggregatorNode(const Topology &topology, uint32_t node_id, DWORD per_level_ms = 1000);
        ~AggregatorNode();
        AggregatorNode(const AggregatorNode &) = delete;
        AggregatorNode &operator=(const AggregatorNode &) = delete;
        // Connects the children, then the parent, and starts all threads. Call stop() on failure.
        // With keep_alive the root returns without waiting for a Data Source and serves sources
        // one after another. Other nodes ignore keep_alive and always serve one parent.
        bool start(bool keep_alive = false);
        // True when the parent session ended and this node should stop.
        bool parent_closed() { return transport_.parent_closed(); }
        // Graceful shutdown: stops the transport, then joins TC, TOZ, watchdog and the workers.
        void stop();
    };
} // namespace ikp
