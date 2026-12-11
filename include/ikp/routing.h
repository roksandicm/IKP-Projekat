#pragma once
#include "ikp/transport.h"
namespace ikp
{
    // List of direct children that must receive one query.
    // Usage: build plan -> register active request -> dispatch. Register BEFORE dispatch,
    // because a child may answer immediately. The plan must live through dispatch.
    class RoutePlan
    {
        uint32_t *ids_ = nullptr;
        size_t count_ = 0;
        uint32_t self_id_ = 0;
        Message query_;
        bool valid_ = false;

    public:
        ~RoutePlan()
        {
            delete[] ids_;
        }
        RoutePlan() = default;
        RoutePlan(const RoutePlan &) = delete;
        RoutePlan &operator=(const RoutePlan &) = delete;
        // Selects the direct children of self_id that cover the query (Topology::covers).
        // Zero children is a valid plan: the target is unknown below this node (NotFound).
        // Returns false if self_id is not an aggregator or the query is invalid.
        bool build(const Topology &topology, uint32_t self_id, const Message &query);
        // Number of selected children (expected responses).
        size_t count() const
        {
            return count_;
        }
        // ID of the selected child at index, or 0 if out of range.
        uint32_t child_id(size_t index) const
        {
            return index < count_ ? ids_[index] : 0;
        }
        // Queues the query for every selected child. Returns how many were queued.
        // If the result is smaller than count(), the caller must finish as Failed/Partial.
        size_t dispatch(Transport &transport, const Message &query) const;
    };
} // namespace ikp
