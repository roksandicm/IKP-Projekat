#pragma once
#include "ikp/hash_map.h"
#include "ikp/network.h"
namespace ikp
{
    // "HashMapa poslednjih stanja potomaka": the latest cumulative turnout of every child
    // subtree, keyed by nodeId. Every public method takes the internal lock.
    class ChildStateTable
    {
        struct State
        {
            uint64_t sequence;
            uint64_t registered;
            uint64_t voted;
        };
        HashMap<uint32_t, State> states_;
        bool dirty_ = false;
        uint64_t last_cutoff_ = 0;
        CRITICAL_SECTION lock_;

    public:
        ChildStateTable();
        ~ChildStateTable();
        ChildStateTable(const ChildStateTable &) = delete;
        ChildStateTable &operator=(const ChildStateTable &) = delete;
        // Stores the state carried by an Update. sequence is the arrival order assigned by TOZ:
        // workers may finish out of order, so a state older than the stored one is ignored.
        // Returns false if it was ignored or memory allocation failed.
        bool store(uint32_t child_id, uint64_t sequence, const Message &update);
        // If anything changed since the last call, fills update with the sum of all
        // latest states and returns true. Otherwise returns false.
        bool collect(uint32_t self_id, Message &update);
    };
} // namespace ikp
