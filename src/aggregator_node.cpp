#include "ikp/aggregator_node.h"
#include <new>

namespace ikp
{
    namespace
    {
        uint32_t height(const Topology &topology, uint32_t id)
        {
            uint32_t h = 0;
            topology.for_each([&](uint32_t, const NodeConfig &child)
                              {
                if (child.parent_id == id)
                {
                    uint32_t d = 1 + height(topology, child.id);
                    if (d > h)
                        h = d;
                } });
            return h;
        }
        void join(HANDLE &handle)
        {
            if (handle)
            {
                WaitForSingleObject(handle, INFINITE);
                CloseHandle(handle);
                handle = nullptr;
            }
        }
    } // namespace

    AggregatorNode::AggregatorNode(const Topology &topology, uint32_t node_id, DWORD per_level_ms)
        : topology_(topology), id_(node_id), timeout_ms_(per_level_ms * height(topology, node_id)),
          transport_(topology, node_id, buffer_), table_(node_id), pool_(3)
    {
        InitializeCriticalSection(&update_lock_);
        size_t n = 0;
        topology_.for_each([&](uint32_t, const NodeConfig &child)
                           { if (child.parent_id == id_) ++n; });
        child_state_ = new ChildState[n ? n : 1];
        topology_.for_each([&](uint32_t, const NodeConfig &child)
                           {
            if (child.parent_id == id_ && child_count_ < n)
            {
                child_state_[child_count_].id = child.id;
                child_state_[child_count_].registered = 0;
                child_state_[child_count_].voted = 0;
                ++child_count_;
            } });
    }

    AggregatorNode::~AggregatorNode()
    {
        stop();
        delete[] child_state_;
        DeleteCriticalSection(&update_lock_);
    }

    bool AggregatorNode::start()
    {
        if (!transport_.connect_children())
            return false;
        if (!transport_.accept_and_start())
            return false;
        if (!pool_.start())
            return false;
        toz_ = CreateThread(nullptr, 0, toz_entry, this, 0, nullptr);
        tc_ = CreateThread(nullptr, 0, tc_entry, this, 0, nullptr);
        watchdog_ = CreateThread(nullptr, 0, watchdog_entry, this, 0, nullptr);
        return toz_ && tc_ && watchdog_;
    }

    void AggregatorNode::stop()
    {
        if (InterlockedExchange(&stopped_, 1))
            return;
        InterlockedExchange(&stopping_, 1);
        transport_.stop(); // closes the receive buffer, drains TS
        join(tc_);
        join(toz_);
        join(watchdog_);
        pool_.stop();
    }

    DWORD WINAPI AggregatorNode::tc_entry(void *c) { static_cast<AggregatorNode *>(c)->tc_loop(); return 0; }
    DWORD WINAPI AggregatorNode::toz_entry(void *c) { static_cast<AggregatorNode *>(c)->toz_loop(); return 0; }
    DWORD WINAPI AggregatorNode::watchdog_entry(void *c) { static_cast<AggregatorNode *>(c)->watchdog_loop(); return 0; }

    // TC: receives Results/Updates from all children with one WSAPoll.
    void AggregatorNode::tc_loop()
    {
        size_t capacity = 0;
        topology_.for_each([&](uint32_t, const NodeConfig &c)
                           { if (c.parent_id == id_) ++capacity; });
        if (!capacity)
            return;
        WSAPOLLFD *fds = new (std::nothrow) WSAPOLLFD[capacity];
        uint32_t *ids = new (std::nothrow) uint32_t[capacity];
        if (!fds || !ids)
        {
            delete[] fds;
            delete[] ids;
            return;
        }
        size_t n = 0;
        transport_.for_each_child([&](uint32_t child_id, const ChildConnection &c)
                                  {
            if (n < capacity)
            {
                fds[n].fd = c.socket;
                fds[n].events = POLLRDNORM;
                fds[n].revents = 0;
                ids[n++] = child_id;
            } });
        while (!stopping_)
        {
            if (n == 0)
            {
                Sleep(100); // all children gone; queries finish through timeouts
                continue;
            }
            int ready = WSAPoll(fds, static_cast<ULONG>(n), 100);
            if (ready == SOCKET_ERROR)
            {
                Sleep(10);
                continue;
            }
            if (ready == 0)
                continue;
            for (size_t i = 0; i < n;)
            {
                if (!fds[i].revents)
                {
                    ++i;
                    continue;
                }
                Message m;
                if (receive_message(fds[i].fd, m, 3000, &stopping_) && m.sender_id == ids[i] &&
                    (m.type == MessageType::Result || m.type == MessageType::Update))
                {
                    ReceivedMessage rm;
                    rm.message = m;
                    rm.origin = Origin::Child;
                    rm.peer_id = ids[i];
                    if (!buffer_.push(rm)) // buffer closed: shutting down
                    {
                        delete[] fds;
                        delete[] ids;
                        return;
                    }
                    ++i;
                }
                else
                {
                    // Dead/invalid child: drop it from the poll set (Transport owns the socket).
                    fds[i] = fds[n - 1];
                    ids[i] = ids[n - 1];
                    --n;
                }
            }
        }
        delete[] fds;
        delete[] ids;
    }

    // TOZ: takes messages from the buffer and hands each one to a pool worker.
    void AggregatorNode::toz_loop()
    {
        ReceivedMessage rm;
        while (buffer_.pop(rm))
        {
            WorkItem *w = new (std::nothrow) WorkItem;
            if (!w)
                continue;
            w->node = this;
            w->message = rm;
            if (!pool_.submit(&AggregatorNode::job_entry, w))
                delete w;
        }
    }

    void AggregatorNode::job_entry(void *context)
    {
        WorkItem *w = static_cast<WorkItem *>(context);
        w->node->handle(w->message);
        delete w;
    }

    void AggregatorNode::handle(const ReceivedMessage &rm)
    {
        const Message &m = rm.message;
        if (rm.origin == Origin::Parent && m.type == MessageType::Query)
            handle_query(m);
        else if (rm.origin == Origin::Child && m.type == MessageType::Result)
            handle_result(m, rm.peer_id);
        else if (rm.origin == Origin::Child && m.type == MessageType::Update)
            handle_update(m, rm.peer_id);
    }

    void AggregatorNode::reply(const Message &query, Status status)
    {
        Message r;
        r.type = MessageType::Result;
        r.request_id = query.request_id;
        r.sender_id = id_;
        r.scope = query.scope;
        r.target_id = query.target_id;
        r.cutoff = query.cutoff;
        r.status = status;
        transport_.enqueue_parent(r);
    }

    void AggregatorNode::handle_query(const Message &query)
    {
        RoutePlan plan;
        if (!plan.build(topology_, id_, query))
        {
            reply(query, Status::Failed);
            return;
        }
        if (plan.count() == 0)
        {
            reply(query, Status::NotFound);
            return;
        }
        // Register BEFORE dispatch: a child may answer immediately.
        if (!table_.begin(query, plan, GetTickCount64() + timeout_ms_))
        {
            reply(query, Status::Failed);
            return;
        }
        if (plan.dispatch(transport_, query) < plan.count())
        {
            Message done;
            if (table_.fail(query.request_id, done))
                transport_.enqueue_parent(done);
        }
    }

    void AggregatorNode::handle_result(const Message &result, uint32_t child_id)
    {
        Message done;
        if (table_.on_result(result, child_id, done) == QueryTable::Outcome::Completed)
            transport_.enqueue_parent(done);
    }

    // Stores the child's latest cumulative state. Cheap and non-blocking.
    void AggregatorNode::handle_update(const Message &update, uint32_t child_id)
    {
        EnterCriticalSection(&update_lock_);
        for (size_t i = 0; i < child_count_; ++i)
        {
            if (child_state_[i].id == child_id)
            {
                child_state_[i].registered = update.registered;
                child_state_[i].voted = update.voted;
                if (update.cutoff > last_cutoff_)
                    last_cutoff_ = update.cutoff;
                update_dirty_ = true;
                break;
            }
        }
        LeaveCriticalSection(&update_lock_);
    }

    // Sends at most one Update per watchdog tick: the sum of the latest states of all children.
    void AggregatorNode::flush_update()
    {
        Message u;
        bool send = false;
        EnterCriticalSection(&update_lock_);
        if (update_dirty_)
        {
            uint64_t registered = 0, voted = 0;
            for (size_t i = 0; i < child_count_; ++i)
            {
                if (UINT64_MAX - registered < child_state_[i].registered ||
                    UINT64_MAX - voted < child_state_[i].voted)
                    continue; // overflow: skip this child
                registered += child_state_[i].registered;
                voted += child_state_[i].voted;
            }
            u.type = MessageType::Update;
            u.request_id = 0;
            u.sender_id = id_;
            u.scope = Scope::Country;
            u.target_id = 0;
            u.cutoff = last_cutoff_;
            u.registered = registered;
            u.voted = voted;
            u.status = Status::Ok;
            update_dirty_ = false;
            send = true;
        }
        LeaveCriticalSection(&update_lock_);
        if (send)
            transport_.enqueue_parent(u);
    }

    // Finishes queries whose deadline passed (missing child answers) and flushes the coalesced Update.
    void AggregatorNode::watchdog_loop()
    {
        Message expired[64];
        while (!stopping_)
        {
            Sleep(100);
            flush_update();
            size_t n = table_.collect_expired(GetTickCount64(), expired, 64);
            for (size_t i = 0; i < n; ++i)
                transport_.enqueue_parent(expired[i]);
        }
    }
} // namespace ikp