#include "ikp/console.h"
#include "ikp/network.h"
#include <stdio.h>
#include <string.h>
using namespace ikp;
// Turnout in percent is computed only here, from the aggregated voter counts.
static void print_turnout(const char *label, uint64_t id, const Message &m)
{
    double turnout =
        m.registered ? 100.0 * static_cast<double>(m.voted) / static_cast<double>(m.registered) : 0.0;
    printf("%s=%llu status=%u registered=%llu voted=%llu turnout=%.4f%%\n", label,
           static_cast<unsigned long long>(id), static_cast<unsigned>(m.status),
           static_cast<unsigned long long>(m.registered), static_cast<unsigned long long>(m.voted), turnout);
}
// Base for request IDs: Unix milliseconds in the upper bits. The root serves sources one
// after another, so IDs must not repeat and later sources must use larger IDs.
static uint64_t first_request_id()
{
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    uint64_t ticks = (static_cast<uint64_t>(now.dwHighDateTime) << 32) | now.dwLowDateTime;
    uint64_t unix_ms = ticks / 10000 - UINT64_C(11644473600000);
    return (unix_ms << 22) + 1;
}
int main(int argc, char **argv)
{
    if (argc < 7 || argc > 8)
    {
        fprintf(stderr,
                "Usage: data_source IPv4 PORT country|region|station TARGET CUTOFF COUNT [TIMEOUT_MS]\n"
                "Country target = 0. CUTOFF = Unix seconds, 0 = latest. COUNT = sequential queries.\n");
        return 2;
    }
    uint64_t port, target, cutoff, count, timeout = 10000;
    if (!parse_number(argv[2], 65535, port) || !port || !parse_number(argv[4], UINT32_MAX, target) ||
        !parse_number(argv[5], UINT64_MAX, cutoff) || !parse_number(argv[6], 10000000, count) || !count ||
        (argc == 8 && (!parse_number(argv[7], 3600000, timeout) || !timeout)))
        return 2;
    Message query;
    query.sender_id = UINT32_MAX;
    query.target_id = static_cast<uint32_t>(target);
    query.cutoff = cutoff;
    if (!strcmp(argv[3], "country"))
        query.scope = Scope::Country;
    else if (!strcmp(argv[3], "region"))
        query.scope = Scope::Region;
    else if (!strcmp(argv[3], "station"))
        query.scope = Scope::Station;
    else
        return 2;
    const uint64_t first_id = first_request_id();
    query.request_id = first_id;
    if (!valid_message(query))
        return 2;
    Winsock winsock;
    if (!winsock.ready())
        return 1;
    SOCKET socket = connect_tcp(argv[1], static_cast<uint16_t>(port));
    if (socket == INVALID_SOCKET)
    {
        fprintf(stderr, "Cannot connect to root.\n");
        return 1;
    }
    const ULONGLONG start = GetTickCount64();
    for (uint64_t i = 1; i <= count; ++i)
    {
        query.request_id = first_id + i - 1;
        if (!send_message(socket, query))
        {
            fprintf(stderr, "Send failed for request %llu.\n", static_cast<unsigned long long>(i));
            close_socket(socket);
            return 1;
        }
        Message result;
        bool received = false;
        ULONGLONG deadline = GetTickCount64() + timeout;
        while (GetTickCount64() < deadline)
        {
            ULONGLONG now = GetTickCount64();
            if (now >= deadline)
                break;
            DWORD remaining = static_cast<DWORD>(deadline - now);
            if (!remaining || !receive_message(socket, result, remaining))
                break;
            if (result.type == MessageType::Update)
            {
                // Unsolicited state pushed up the tree: display it, keep waiting for the result.
                print_turnout("update", result.sender_id, result);
                continue;
            }
            // Late answer to a previous source that disconnected before receiving it.
            if (result.type == MessageType::Result && result.request_id < first_id)
                continue;
            if (result.type != MessageType::Result || result.request_id != query.request_id ||
                result.scope != query.scope || result.target_id != query.target_id ||
                result.cutoff != query.cutoff)
                break;
            received = true;
            break;
        }
        if (!received)
        {
            fprintf(stderr, "Missing or invalid result for request %llu.\n",
                    static_cast<unsigned long long>(i));
            close_socket(socket);
            return 1;
        }
        print_turnout("request", i, result);
    }
    fprintf(stderr, "Completed %llu queries in %llu ms.\n", static_cast<unsigned long long>(count),
            static_cast<unsigned long long>(GetTickCount64() - start));
    close_socket(socket);
    return 0;
}
