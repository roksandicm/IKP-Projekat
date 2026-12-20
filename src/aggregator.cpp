#include "ikp/aggregator_node.h"
#include <stdio.h>
#include <stdlib.h>

using namespace ikp;

static volatile LONG g_stop = 0;
static BOOL WINAPI on_ctrl(DWORD)
{
    InterlockedExchange(&g_stop, 1);
    return TRUE;
}

int main(int argc, char **argv)
{
    if (argc < 3 || argc > 4)
    {
        fprintf(stderr, "Usage: aggregator TOPOLOGY_FILE NODE_ID [PER_LEVEL_TIMEOUT_MS]\n");
        return 2;
    }
    Winsock winsock;
    if (!winsock.ready())
        return 1;
    Topology topology;
    char error[128];
    if (!topology.load(argv[1], error, sizeof error))
    {
        fprintf(stderr, "Topology error: %s\n", error);
        return 1;
    }
    uint32_t id = static_cast<uint32_t>(strtoul(argv[2], nullptr, 10));
    const NodeConfig *config = topology.find(id);
    if (!config || config->kind != NodeKind::Aggregator)
    {
        fprintf(stderr, "Node %u is not an aggregator in the topology.\n", id);
        return 2;
    }
    DWORD per_level = argc == 4 ? static_cast<DWORD>(strtoul(argv[3], nullptr, 10)) : 1000;
    SetConsoleCtrlHandler(on_ctrl, TRUE);

    AggregatorNode node(topology, id, per_level);
    if (!node.start())
    {
        fprintf(stderr, "Node %u failed to start.\n", id);
        node.stop();
        return 1;
    }
    fprintf(stderr, "Node %u running.\n", id);
    while (!g_stop && !node.parent_closed())
        Sleep(200);
    node.stop();
    fprintf(stderr, "Node %u stopped.\n", id);
    return 0;
}