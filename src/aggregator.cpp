#include "ikp/aggregator_node.h"
#include "ikp/console.h"
#include <stdio.h>
#include <string.h>
using namespace ikp;

// Runs one Propagator / aggregator node. The root serves Data Sources one after another
// until Ctrl+C, or only one source if "once" is given. Other nodes stop with their parent.
int main(int argc, char **argv)
{
    uint64_t id = 0, per_level = 1000;
    if (argc < 3 || argc > 5 || !parse_number(argv[2], UINT32_MAX, id) ||
        (argc > 3 && (!parse_number(argv[3], 60000, per_level) || !per_level)) ||
        (argc > 4 && strcmp(argv[4], "once")))
    {
        fprintf(stderr, "Usage: aggregator TOPOLOGY_FILE NODE_ID [PER_LEVEL_TIMEOUT_MS [once]]\n");
        return 2;
    }
    Winsock winsock;
    if (!winsock.ready())
        return 1;
    Topology topology;
    char error[128];
    if (!topology.load(argv[1], error, sizeof(error)))
    {
        fprintf(stderr, "Topology error: %s\n", error);
        return 1;
    }
    const NodeConfig *config = topology.find(static_cast<uint32_t>(id));
    if (!config || config->kind != NodeKind::Aggregator)
    {
        fprintf(stderr, "Node %s is not an aggregator in the topology.\n", argv[2]);
        return 2;
    }
    install_stop_handler();
    AggregatorNode node(topology, config->id, static_cast<DWORD>(per_level));
    if (!node.start(argc < 5))
    {
        fprintf(stderr, "Node %u failed to start.\n", config->id);
        node.stop();
        return 1;
    }
    fprintf(stderr, "Node %u running.\n", config->id);
    while (!stop_requested() && !node.parent_closed())
        Sleep(100);
    node.stop();
    fprintf(stderr, "Node %u stopped.\n", config->id);
    return 0;
}
