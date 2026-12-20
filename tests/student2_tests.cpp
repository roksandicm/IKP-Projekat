#include "ikp/circular_buffer.h"
#include "ikp/query_table.h"
#include "ikp/thread_pool.h"
#include <stdio.h>

using namespace ikp;

static int g_failed = 0;
#define CHECK(cond)                                                      \
    do                                                                   \
    {                                                                    \
        if (!(cond))                                                     \
        {                                                                \
            printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);       \
            ++g_failed;                                                  \
        }                                                                \
    } while (0)

// ---- CircularBuffer ----
struct ProducerArgs
{
    CircularBuffer<int> *buffer;
    int count;
};
static DWORD WINAPI producer(void *p)
{
    ProducerArgs *a = static_cast<ProducerArgs *>(p);
    for (int i = 1; i <= a->count; ++i)
        a->buffer->push(i);
    return 0;
}
static DWORD WINAPI blocked_pop(void *p)
{
    int v;
    return static_cast<CircularBuffer<int> *>(p)->pop(v) ? 1 : 0;
}
static void test_buffer()
{
    CircularBuffer<int> buffer(64);
    const int producers = 4, per = 10000;
    ProducerArgs args{&buffer, per};
    HANDLE h[producers];
    for (int i = 0; i < producers; ++i)
        h[i] = CreateThread(nullptr, 0, producer, &args, 0, nullptr);
    long long sum = 0;
    int v = 0;
    for (int i = 0; i < producers * per; ++i)
    {
        CHECK(buffer.pop(v));
        sum += v;
    }
    WaitForMultipleObjects(producers, h, TRUE, INFINITE);
    for (int i = 0; i < producers; ++i)
        CloseHandle(h[i]);
    CHECK(sum == static_cast<long long>(producers) * per * (per + 1) / 2);

    // close() must wake a blocked consumer.
    CircularBuffer<int> empty(4);
    HANDLE waiter = CreateThread(nullptr, 0, blocked_pop, &empty, 0, nullptr);
    Sleep(100);
    empty.close();
    WaitForSingleObject(waiter, 5000);
    DWORD code = 99;
    GetExitCodeThread(waiter, &code);
    CloseHandle(waiter);
    CHECK(code == 0);
    CHECK(!empty.push(1));
}

// ---- ThreadPool ----
static volatile LONG g_counter = 0;
static void bump(void *) { InterlockedIncrement(&g_counter); }
static void test_pool()
{
    ThreadPool pool(3, 64);
    CHECK(pool.start());
    for (int i = 0; i < 1000; ++i)
        CHECK(pool.submit(bump, nullptr));
    pool.stop(); // drains queued jobs
    CHECK(g_counter == 1000);
    CHECK(!pool.submit(bump, nullptr));
}

// ---- QueryTable ----
static Message make_query(uint64_t id)
{
    Message q;
    q.type = MessageType::Query;
    q.request_id = id;
    q.sender_id = UINT32_MAX;
    q.scope = Scope::Country;
    return q;
}
static Message make_result(const Message &q, uint32_t sender, uint64_t reg, uint64_t voted,
                           Status status = Status::Ok)
{
    Message r;
    r.type = MessageType::Result;
    r.request_id = q.request_id;
    r.sender_id = sender;
    r.scope = q.scope;
    r.target_id = q.target_id;
    r.cutoff = q.cutoff;
    r.registered = reg;
    r.voted = voted;
    r.status = status;
    return r;
}
static void test_table(const char *path)
{
    Topology topology;
    char error[128];
    if (!topology.load(path, error, sizeof error))
    {
        printf("Topology: %s\n", error);
        ++g_failed;
        return;
    }
    QueryTable table(1); // root, children 10 and 20
    Message done;
    RoutePlan plan;
    using O = QueryTable::Outcome;

    // normal aggregation, duplicate, unknown sender
    Message q = make_query(1);
    CHECK(plan.build(topology, 1, q));
    CHECK(plan.count() == 2);
    CHECK(table.begin(q, plan, GetTickCount64() + 10000));
    CHECK(!table.begin(q, plan, GetTickCount64() + 10000)); // duplicate request id
    CHECK(table.on_result(make_result(q, 10, 100, 60), 10, done) == O::Pending);
    CHECK(table.on_result(make_result(q, 10, 100, 60), 10, done) == O::Ignored);
    CHECK(table.on_result(make_result(q, 99, 5, 5), 99, done) == O::Ignored);
    CHECK(table.on_result(make_result(q, 20, 50, 25), 20, done) == O::Completed);
    CHECK(done.status == Status::Ok && done.registered == 150 && done.voted == 85);
    CHECK(done.request_id == 1 && done.sender_id == 1);

    // mismatching scope/target is ignored
    q = make_query(2);
    CHECK(plan.build(topology, 1, q));
    CHECK(table.begin(q, plan, GetTickCount64() + 10000));
    Message bad = make_result(q, 10, 1, 1);
    bad.scope = Scope::Region;
    bad.target_id = 5;
    CHECK(table.on_result(bad, 10, done) == O::Ignored);
    CHECK(table.fail(2, done) && done.status == Status::Failed);
    CHECK(!table.fail(2, done));

    // timeout with no answers -> Failed
    q = make_query(3);
    CHECK(plan.build(topology, 1, q));
    CHECK(table.begin(q, plan, GetTickCount64() - 1));
    Message expired[8];
    CHECK(table.collect_expired(GetTickCount64(), expired, 8) == 1);
    CHECK(expired[0].status == Status::Failed && expired[0].request_id == 3);

    // timeout with one answer -> Partial, keeps the partial sum
    q = make_query(4);
    CHECK(plan.build(topology, 1, q));
    CHECK(table.begin(q, plan, GetTickCount64() - 1));
    CHECK(table.on_result(make_result(q, 10, 100, 60), 10, done) == O::Pending);
    CHECK(table.collect_expired(GetTickCount64(), expired, 8) == 1);
    CHECK(expired[0].status == Status::Partial && expired[0].registered == 100);

    // overflow is not added, result is Partial
    q = make_query(5);
    CHECK(plan.build(topology, 1, q));
    CHECK(table.begin(q, plan, GetTickCount64() + 10000));
    CHECK(table.on_result(make_result(q, 10, UINT64_MAX, 0), 10, done) == O::Pending);
    CHECK(table.on_result(make_result(q, 20, 1, 0), 20, done) == O::Completed);
    CHECK(done.status == Status::Partial && done.registered == UINT64_MAX);

    // all NotFound -> NotFound
    q = make_query(6);
    CHECK(plan.build(topology, 1, q));
    CHECK(table.begin(q, plan, GetTickCount64() + 10000));
    CHECK(table.on_result(make_result(q, 10, 0, 0, Status::NotFound), 10, done) == O::Pending);
    CHECK(table.on_result(make_result(q, 20, 0, 0, Status::NotFound), 20, done) == O::Completed);
    CHECK(done.status == Status::NotFound);
    CHECK(table.size() == 0);
}

int main(int argc, char **argv)
{
    const char *topology = argc > 1 ? argv[1] : "config/example.topology";
    test_buffer();
    test_pool();
    test_table(topology);
    printf(g_failed ? "student2_tests: %d FAILED\n" : "student2_tests: all passed\n", g_failed);
    return g_failed ? 1 : 0;
}