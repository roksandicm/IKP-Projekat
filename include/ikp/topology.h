#pragma once
#include "ikp/hash_map.h"
#include "ikp/protocol.h"
namespace ikp
{
    enum class NodeKind
    {
        Aggregator,
        Station
    };
    // One row of the topology file: node, its parent (0 for root), region and endpoint.
    struct NodeConfig
    {
        uint32_t id = 0;
        uint32_t parent_id = 0;
        uint32_t region_id = 0;
        NodeKind kind = NodeKind::Aggregator;
        char host[16] = {};
        uint16_t port = 0;
    };
    // Tree configuration shared by every node. Immutable after load, so threads
    // may read it concurrently without locking.
    class Topology
    {
        HashMap<uint32_t, NodeConfig> nodes_;
        uint32_t root_id_ = 0;
        // Checks: one aggregator root, existing aggregator parents, no cycles, unique endpoints.
        bool validate(char *error, size_t error_size);

    public:
        // Reads "nodeId parentId regionId agr|station IPv4 port" rows ('#' starts a comment).
        // On failure the topology is empty and error holds the reason. Load before starting threads.
        bool load(const char *path, char *error, size_t error_size);
        // Node with the given ID, or nullptr.
        const NodeConfig *find(uint32_t id) const
        {
            return nodes_.find(id);
        }
        uint32_t root_id() const
        {
            return root_id_;
        }
        size_t size() const
        {
            return nodes_.size();
        }
        // True if node is ancestor itself or lies in ancestor's subtree.
        bool descendant(uint32_t node, uint32_t ancestor) const;
        // True if the query must be forwarded to child: Country - always; Station - the
        // station is in child's subtree; Region - a node of that region is in child's
        // subtree or child lies inside such a region (subregions included).
        bool covers(uint32_t child, const Message &query) const;
        // Calls visitor(nodeId, config) for every node.
        template <class Visitor>
        void for_each(Visitor visitor) const
        {
            nodes_.for_each(visitor);
        }
    };
} // namespace ikp
