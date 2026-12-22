// Whole tree in one process: real AggregatorNode and Station objects over local TCP.
//   source - 1 - 10 - 101, 102
//              - 201
#include "ikp/aggregator_node.h"
#include "ikp/station.h"
#include <stdio.h>
#include <stdlib.h>
using namespace ikp;
#define CHECK(expression)                                                                                    \
    do                                                                                                       \
    {                                                                                                        \
        if (!(expression))                                                                                   \
        {                                                                                                    \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expression);                                    \
            exit(1);                                                                                         \
        }                                                                                                    \
    } while (0)

// Long enough that a test finishing early proves the deadline was not used.
static const DWORD PerLevelMs = 3000;

static uint16_t free_port()
{
    SOCKET listener = listen_tcp("127.0.0.1", 0);
    CHECK(listener != INVALID_SOCKET);
    sockaddr_in address{};
    int length = sizeof(address);
    CHECK(getsockname(listener, reinterpret_cast<sockaddr *>(&address), &length) == 0);
    close_socket(listener);
    return ntohs(address.sin_port);
}
static void load_topology(Topology &topology)
{
    char directory[MAX_PATH], path[MAX_PATH], error[256];
    CHECK(GetTempPathA(MAX_PATH, directory) && GetTempFileNameA(directory, "ikp", 0, path));
    FILE *file = fopen(path, "w");
    CHECK(file);
    fprintf(file, "1 0 0 agr 127.0.0.1 %u\n10 1 10 agr 127.0.0.1 %u\n", free_port(), free_port());
    fprintf(file, "101 10 10 station 127.0.0.1 %u\n102 10 10 station 127.0.0.1 %u\n", free_port(), free_port());
    fprintf(file, "201 1 20 station 127.0.0.1 %u\n", free_port());
    fclose(file);
    const bool loaded = topology.load(path, error, sizeof(error));
    CHECK(DeleteFileA(path) && loaded);
}
static DWORD WINAPI start_node(void *context)
{
    return static_cast<AggregatorNode *>(context)->start() ? 1 : 0;
}

// Minimal Data Source that keeps the last Update it has seen.
class Source
{
    SOCKET socket_;
    uint64_t oldest_ = 0;

  public:
    Message update;
    explicit Source(const Topology &topology)
        : socket_(connect_tcp("127.0.0.1", topology.find(topology.root_id())->port))
    {
        CHECK(socket_ != INVALID_SOCKET);
    }
    ~Source()
    {
        close_socket(socket_);
    }
    void send(uint64_t id, Scope scope = Scope::Country, uint32_t target = 0, uint64_t cutoff = 0)
    {
        Message query;
        query.request_id = id;
        query.sender_id = UINT32_MAX;
        query.scope = scope;
        query.target_id = target;
        query.cutoff = cutoff;
        CHECK(send_message(socket_, query));
    }
    // Ignores answers to earlier sources, like data_source does.
    void skip_before(uint64_t id)
    {
        oldest_ = id;
    }
    // Next Result. Updates are remembered in update.
    Message receive_result()
    {
        Message m;
        for (;;)
        {
            CHECK(receive_message(socket_, m, 15000));
            if (m.type == MessageType::Update)
                update = m;
            else if (m.request_id >= oldest_)
                return m;
        }
    }
    Message receive(uint64_t id)
    {
        Message m = receive_result();
        CHECK(m.type == MessageType::Result && m.request_id == id && m.sender_id == 1);
        return m;
    }
    Message ask(uint64_t id, Scope scope = Scope::Country, uint32_t target = 0, uint64_t cutoff = 0)
    {
        send(id, scope, target, cutoff);
        return receive(id);
    }
};
static bool is(const Message &m, Status status, uint64_t registered, uint64_t voted)
{
    if (m.status == status && m.registered == registered && m.voted == voted)
        return true;
    fprintf(stderr, "got status=%u registered=%llu voted=%llu\n", static_cast<unsigned>(m.status),
            static_cast<unsigned long long>(m.registered), static_cast<unsigned long long>(m.voted));
    return false;
}

static void tree_test(bool verbose)
{
    Topology topology;
    load_topology(topology);
    Station s101(*topology.find(101), 1000), s102(*topology.find(102), 2000), s201(*topology.find(201), 3000);
    CHECK(s101.start() && s102.start() && s201.start());
    AggregatorNode root(topology, 1, PerLevelMs), middle(topology, 10, PerLevelMs);
    HANDLE starter = CreateThread(nullptr, 0, start_node, &middle, 0, nullptr);
    CHECK(starter && root.start(true));
    DWORD started = 0;
    CHECK(WaitForSingleObject(starter, 10000) == WAIT_OBJECT_0 && GetExitCodeThread(starter, &started) && started);
    CloseHandle(starter);
    for (int i = 0; i < 500 && !(s101.connected() && s102.connected() && s201.connected()); ++i)
        Sleep(10);
    CHECK(s101.publish(100) && s102.publish(200) && s201.publish(300));
    CHECK(!s101.publish(1001));

    uint64_t id = 1;
    {
        Source source(topology);
        CHECK(is(source.ask(id++), Status::Ok, 6000, 600));
        CHECK(is(source.ask(id++, Scope::Region, 10), Status::Ok, 3000, 300));
        CHECK(is(source.ask(id++, Scope::Region, 20), Status::Ok, 3000, 300));
        CHECK(is(source.ask(id++, Scope::Station, 102), Status::Ok, 2000, 200));
        CHECK(is(source.ask(id++, Scope::Station, 999), Status::NotFound, 0, 0));
        CHECK(is(source.ask(id++, Scope::Country, 0, 1), Status::Ok, 0, 0)); // before any data
        // Many queries in flight at once: every one needs its own complete answer.
        const uint64_t first = id;
        bool seen[200] = {};
        for (int i = 0; i < 200; ++i)
            source.send(id++);
        for (int i = 0; i < 200; ++i)
        {
            Message m = source.receive_result();
            CHECK(m.request_id >= first && m.request_id < id && !seen[m.request_id - first]);
            seen[m.request_id - first] = true;
            CHECK(is(m, Status::Ok, 6000, 600));
        }
        // Leaves without reading the answer: it must not disturb the next source.
        source.send(id++);
    }
    if (verbose)
        puts("PASS country, region, station, unknown target, cutoff, 200 concurrent queries");
    {
        Source source(topology);
        source.skip_before(id);
        CHECK(is(source.ask(id++), Status::Ok, 6000, 600));
        for (uint64_t v = 1; v <= 100; ++v)
            CHECK(s101.publish(100 + v) && s201.publish(300 + v));
        // Coalesced Updates climb one level per 100 ms tick; the last one has the final sum.
        for (int i = 0; i < 300 && source.update.voted != 800; ++i)
        {
            Sleep(10);
            source.ask(id++);
        }
        CHECK(source.update.registered == 6000 && source.update.voted == 800);
    }
    if (verbose)
        puts("PASS second source on the same tree, unsolicited updates");
    {
        Source source(topology);
        source.skip_before(id);
        s102.stop();
        const ULONGLONG start = GetTickCount64();
        CHECK(is(source.ask(id++), Status::Partial, 4000, 600));
        CHECK(is(source.ask(id++), Status::Partial, 4000, 600));
        CHECK(is(source.ask(id++, Scope::Station, 102), Status::Failed, 0, 0));
        CHECK(is(source.ask(id++, Scope::Region, 20), Status::Ok, 3000, 400));
        CHECK(GetTickCount64() - start < PerLevelMs);
        if (verbose)
            printf("PASS lost station answered in %llu ms, without waiting for the deadline\n",
                   static_cast<unsigned long long>(GetTickCount64() - start));
    }
    CHECK(!root.parent_closed());
    root.stop();
    for (int i = 0; i < 500 && !(middle.parent_closed() && !s201.running()); ++i)
        Sleep(10);
    CHECK(middle.parent_closed() && !s201.running()); // shutdown spreads down the tree
    middle.stop();
    for (int i = 0; i < 500 && s101.running(); ++i)
        Sleep(10);
    CHECK(!s101.running());
}
int main()
{
    Winsock winsock;
    CHECK(winsock.ready());
    tree_test(true);
    puts("PASS cascading shutdown");
    DWORD before = 0, after = 0;
    CHECK(GetProcessHandleCount(GetCurrentProcess(), &before));
    for (int i = 0; i < 3; ++i)
        tree_test(false);
    CHECK(GetProcessHandleCount(GetCurrentProcess(), &after));
    CHECK(after <= before);
    printf("PASS repeated lifecycle handle count before=%lu after=%lu\n", before, after);
    puts("All integration tests passed.");
    return 0;
}
