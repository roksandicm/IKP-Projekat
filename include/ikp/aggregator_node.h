#pragma once
#include "ikp/inbound_buffer.h"
#include "ikp/query_table.h"
#include "ikp/routing.h"
#include "ikp/thread_pool.h"

namespace ikp
{
    // One aggregator process: Transport (TP/TS, Student 1) + TC + TOZ + 3 workers + watchdog.
    class AggregatorNode
    {
        struct WorkItem
        {
            AggregatorNode *node;
            ReceivedMessage message;
        };
        // Latest state of every child subtree; summed and forwarded upward as ONE coalesced Update.
        struct ChildState
        {
            uint32_t id;
            uint64_t registered;
            uint64_t voted;
        };
        // Declaration order matters: buffer_ must exist before transport_.
        const Topology &topology_;
        uint32_t id_;
        DWORD timeout_ms_;
        InboundBuffer buffer_;
        Transport transport_;
        QueryTable table_;
        ThreadPool pool_;
        HANDLE tc_ = nullptr, toz_ = nullptr, watchdog_ = nullptr;
        volatile LONG stopping_ = 0;
        volatile LONG stopped_ = 0;

        CRITICAL_SECTION update_lock_;
        ChildState *child_state_ = nullptr;
        size_t child_count_ = 0;
        bool update_dirty_ = false;
        uint64_t last_cutoff_ = 0;

        static DWORD WINAPI tc_entry(void *context);
        static DWORD WINAPI toz_entry(void *context);
        static DWORD WINAPI watchdog_entry(void *context);
        static void job_entry(void *context);
        void tc_loop();
        void toz_loop();
        void watchdog_loop();
        void handle(const ReceivedMessage &received);
        void handle_query(const Message &query);
        void handle_result(const Message &result, uint32_t child_id);
        void handle_update(const Message &update, uint32_t child_id);
        void flush_update();
        void reply(const Message &query, Status status);

    public:
        // The query deadline of a node is per_level_ms * (height of its subtree).
        AggregatorNode(const Topology &topology, uint32_t node_id, DWORD per_level_ms = 1000);
        ~AggregatorNode();
        AggregatorNode(const AggregatorNode &) = delete;
        AggregatorNode &operator=(const AggregatorNode &) = delete;
        bool start();
        bool parent_closed() { return transport_.parent_closed(); }
        void stop();
    };
} // namespace ikp