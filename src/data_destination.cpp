#include "ikp/network.h"
#include "ikp/topology.h"
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

using namespace ikp;

struct Sample
{
    uint64_t time;
    uint64_t registered;
    uint64_t voted;
};

static CRITICAL_SECTION g_data, g_send;
static Sample *g_samples = nullptr;
static size_t g_count = 0;
static uint64_t g_registered = 0, g_updates = 0;
static DWORD g_interval = 0;
static uint32_t g_id = 0, g_parent_id = 0;
static SOCKET g_parent = INVALID_SOCKET;
static volatile LONG g_stop = 0;

static BOOL WINAPI on_ctrl(DWORD)
{
    InterlockedExchange(&g_stop, 1);
    return TRUE;
}
static uint64_t now_seconds() { return static_cast<uint64_t>(time(nullptr)); }

// Latest sample with time <= cutoff (cutoff 0 = latest sample overall).
static bool snapshot(uint64_t cutoff, Sample &out)
{
    bool found = false;
    EnterCriticalSection(&g_data);
    for (size_t i = g_count; i > 0; --i)
        if (cutoff == 0 || g_samples[i - 1].time <= cutoff)
        {
            out = g_samples[i - 1];
            found = true;
            break;
        }
    LeaveCriticalSection(&g_data);
    return found;
}

// Results and Updates share one socket, so frames must not interleave.
static bool send_locked(const Message &m)
{
    EnterCriticalSection(&g_send);
    bool ok = send_message(g_parent, m);
    LeaveCriticalSection(&g_send);
    return ok;
}

// Simulates the commission chairman publishing new turnout data.
static DWORD WINAPI update_thread(void *)
{
    for (uint64_t i = 0; i < g_updates && !g_stop; ++i)
    {
        if (g_interval)
            Sleep(g_interval);
        Sample s;
        EnterCriticalSection(&g_data);
        const Sample &last = g_samples[g_count - 1];
        s.time = now_seconds();
        s.registered = g_registered;
        s.voted = last.voted < g_registered ? last.voted + 1 : last.voted;
        g_samples[g_count++] = s;
        LeaveCriticalSection(&g_data);
        Message u;
        u.type = MessageType::Update;
        u.request_id = 0;
        u.sender_id = g_id;
        u.scope = Scope::Country;
        u.target_id = 0;
        u.cutoff = s.time;
        u.registered = s.registered;
        u.voted = s.voted;
        u.status = Status::Ok;
        if (!send_locked(u))
            break;
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 4 || argc > 6)
    {
        fprintf(stderr, "Usage: data_destination TOPOLOGY NODE_ID REGISTERED [UPDATE_INTERVAL_MS] [UPDATES]\n");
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
    g_id = static_cast<uint32_t>(strtoul(argv[2], nullptr, 10));
    const NodeConfig *config = topology.find(g_id);
    if (!config || config->kind != NodeKind::Station)
    {
        fprintf(stderr, "Node %u is not a station.\n", g_id);
        return 2;
    }
    g_parent_id = config->parent_id;
    g_registered = strtoull(argv[3], nullptr, 10);
    g_interval = argc > 4 ? static_cast<DWORD>(strtoul(argv[4], nullptr, 10)) : 0;
    g_updates = argc > 5 ? strtoull(argv[5], nullptr, 10) : 0;
    if (!g_registered || g_updates > 10000000)
        return 2;
    g_samples = new (std::nothrow) Sample[g_updates + 1];
    if (!g_samples)
        return 1;
    g_samples[0].time = now_seconds();
    g_samples[0].registered = g_registered;
    g_samples[0].voted = 0;
    g_count = 1;
    InitializeCriticalSection(&g_data);
    InitializeCriticalSection(&g_send);
    SetConsoleCtrlHandler(on_ctrl, TRUE);

    SOCKET listener = listen_tcp(config->host, config->port);
    if (listener == INVALID_SOCKET)
    {
        fprintf(stderr, "Cannot listen on %s:%u.\n", config->host, config->port);
        return 1;
    }
    const ULONGLONG give_up = GetTickCount64() + 30000;
    while (!g_stop && g_parent == INVALID_SOCKET && GetTickCount64() < give_up)
        g_parent = accept_tcp(listener, 1000);
    close_socket(listener);
    if (g_parent == INVALID_SOCKET)
    {
        fprintf(stderr, "No parent connected.\n");
        return 1;
    }
    fprintf(stderr, "Station %u connected to parent %u.\n", g_id, g_parent_id);

    HANDLE updater = CreateThread(nullptr, 0, update_thread, nullptr, 0, nullptr);

    while (!g_stop)
    {
        WSAPOLLFD p;
        p.fd = g_parent;
        p.events = POLLRDNORM;
        p.revents = 0;
        int ready = WSAPoll(&p, 1, 200);
        if (ready == 0)
            continue;
        if (ready < 0)
            break;
        Message q;
        if (!receive_message(g_parent, q, 3000, &g_stop))
            break; // parent closed or sent an invalid frame
        if (q.type != MessageType::Query || q.sender_id != g_parent_id)
            continue;
        Message r;
        r.type = MessageType::Result;
        r.request_id = q.request_id;
        r.sender_id = g_id;
        r.scope = q.scope;
        r.target_id = q.target_id;
        r.cutoff = q.cutoff;
        if (q.scope == Scope::Station && q.target_id != g_id)
            r.status = Status::NotFound;
        else
        {
            Sample s;
            if (snapshot(q.cutoff, s)) // no data before cutoff -> Ok with 0/0
            {
                r.registered = s.registered;
                r.voted = s.voted;
            }
            r.status = Status::Ok;
        }
        if (!send_locked(r))
            break;
    }

    InterlockedExchange(&g_stop, 1);
    if (updater)
    {
        WaitForSingleObject(updater, INFINITE);
        CloseHandle(updater);
    }
    close_socket(g_parent);
    delete[] g_samples;
    DeleteCriticalSection(&g_data);
    DeleteCriticalSection(&g_send);
    return 0;
}