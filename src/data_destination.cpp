#include "ikp/console.h"
#include "ikp/station.h"
#include <stdio.h>
using namespace ikp;

// Runs one polling station. Simulates the commission chairman publishing new turnout:
// UPDATES times, every UPDATE_INTERVAL_MS, one more person has voted.
int main(int argc, char **argv)
{
    uint64_t id = 0, registered = 0, interval = 0, updates = 0;
    if (argc < 4 || argc > 6 || !parse_number(argv[2], UINT32_MAX, id) ||
        !parse_number(argv[3], UINT64_MAX, registered) || !registered ||
        (argc > 4 && !parse_number(argv[4], 3600000, interval)) ||
        (argc > 5 && !parse_number(argv[5], 10000000, updates)))
    {
        fprintf(stderr, "Usage: data_destination TOPOLOGY NODE_ID REGISTERED [UPDATE_INTERVAL_MS] [UPDATES]\n");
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
    if (!config || config->kind != NodeKind::Station)
    {
        fprintf(stderr, "Node %s is not a station.\n", argv[2]);
        return 2;
    }
    install_stop_handler();
    Station station(*config, registered);
    if (!station.start())
    {
        fprintf(stderr, "Cannot listen on %s:%u.\n", config->host, config->port);
        return 1;
    }
    while (station.running() && !station.connected() && !stop_requested())
        Sleep(10);
    if (!station.connected())
    {
        fprintf(stderr, "No parent connected.\n");
        return 1;
    }
    fprintf(stderr, "Station %u connected to parent %u.\n", config->id, config->parent_id);
    for (uint64_t i = 1; i <= updates && !stop_requested(); ++i)
    {
        if (interval)
            Sleep(static_cast<DWORD>(interval));
        if (!station.publish(i < registered ? i : registered))
            break;
    }
    while (station.running() && !stop_requested())
        Sleep(100);
    station.stop();
    fprintf(stderr, "Station %u stopped.\n", config->id);
    return 0;
}
