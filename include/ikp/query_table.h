#pragma once
#include "ikp/hash_map.h"
#include "ikp/network.h"
#include "ikp/routing.h"

namespace ikp
{
    struct ActiveQuery; // defined in query_table.cpp

    // Active queries of one node. Every public method takes the internal lock.
    // Methods never send anything: the caller sends the returned message AFTER the call.
    class QueryTable
    {
        HashMap<uint64_t, ActiveQuery *> map_;
        uint32_t self_id_;
        // Children whose connection is gone. They never come back in this session.
        HashMap<uint32_t, bool> lost_;
        CRITICAL_SECTION lock_;
        // Builds the Result for the parent. complete = every child answered.
        Message build(const ActiveQuery &query, bool complete) const;

    public:
        enum class Outcome
        {
            Ignored,   // unknown request, unexpected/duplicate sender, mismatching fields
            Pending,   // accepted, still waiting for other children
            Completed  // all children answered, final_message is ready
        };
        explicit QueryTable(uint32_t self_id);
        ~QueryTable();
        QueryTable(const QueryTable &) = delete;
        QueryTable &operator=(const QueryTable &) = delete;

        // Registers the query with the children from the plan. Call BEFORE dispatch.
        bool begin(const Message &query, const RoutePlan &plan, ULONGLONG deadline_tick);
        // Marks a child as disconnected. Call once, before fail_child.
        void mark_lost(uint32_t child_id);
        bool is_lost(uint32_t child_id);
        // Counts the lost child as Failed in every query still waiting for it. Queries completed
        // by that are removed and written to out. Call again while it returns max.
        size_t fail_child(uint32_t child_id, Message *out, size_t max);
        // Adds a child's Result. Completed fills final_message and removes the query.
        Outcome on_result(const Message &result, uint32_t child_id, Message &final_message);
        // Removes a query that could not be fully dispatched (Partial/Failed).
        bool fail(uint64_t request_id, Message &final_message);
        // Removes queries whose deadline passed. Returns how many were written to out.
        size_t collect_expired(ULONGLONG now_tick, Message *out, size_t max);
        // Number of active queries.
        size_t size();
    };
} // namespace ikp
