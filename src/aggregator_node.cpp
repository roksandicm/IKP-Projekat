#include "ikp/aggregator_node.h"
#include <new>

namespace ikp
{
    namespace
    {
        // Number of levels below the node; 0 for a node without children.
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
    }

    AggregatorNode::~AggregatorNode()
    {
        stop();
    }

    bool AggregatorNode::start(bool keep_alive)
    {
        if (!transport_.connect_children())
            return false;
        const bool serve_many = keep_alive && id_ == topology_.root_id();
        if (!(serve_many ? transport_.listen_and_start() : transport_.accept_and_start()))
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
                Sleep(100); // all children are gone; workers answer queries by themselves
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
                    // Dead/invalid child: drop it from the poll set. Transport owns the handle,
                    // so the connection is only shut down here.
                    shutdown(fds[i].fd, SD_BOTH);
                    child_lost(ids[i]);
                    fds[i] = fds[n - 1];
                    ids[i] = ids[n - 1];
                    --n;
                }
            }
        }
        delete[] fds;
        delete[] ids;
    }

    void AggregatorNode::toz_loop()
    {
        ReceivedMessage rm;
        uint64_t sequence = 0;
        while (buffer_.pop(rm))
        {
            WorkItem *w = new (std::nothrow) WorkItem;
            if (!w)
                continue;
            w->node = this;
            w->message = rm;
            w->sequence = ++sequence;
            if (!pool_.submit(&AggregatorNode::job_entry, w))
                delete w;
        }
    }

    void AggregatorNode::job_entry(void *context)
    {
        WorkItem *w = static_cast<WorkItem *>(context);
        w->node->handle(*w);
        delete w;
    }

    void AggregatorNode::handle(const WorkItem &item)
    {
        const ReceivedMessage &rm = item.message;
        const Message &m = rm.message;
        if (rm.origin == Origin::Parent && m.type == MessageType::Query)
            handle_query(m);
        else if (rm.origin == Origin::Child && m.type == MessageType::Result)
            handle_result(m, rm.peer_id);
        else if (rm.origin == Origin::Child && m.type == MessageType::Update)
            states_.store(rm.peer_id, item.sequence, m);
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
            return;
        }
        // Checked after begin(): a child lost earlier is answered here, one lost later by TC.
        for (size_t i = 0; i < plan.count(); ++i)
            if (table_.is_lost(plan.child_id(i)))
            {
                Message failed = query;
                failed.type = MessageType::Result;
                failed.sender_id = plan.child_id(i);
                failed.status = Status::Failed;
                handle_result(failed, plan.child_id(i));
            }
    }

    void AggregatorNode::handle_result(const Message &result, uint32_t child_id)
    {
        Message done;
        if (table_.on_result(result, child_id, done) == QueryTable::Outcome::Completed)
            transport_.enqueue_parent(done);
    }

    void AggregatorNode::child_lost(uint32_t child_id)
    {
        Message done[16];
        size_t n;
        table_.mark_lost(child_id);
        do
        {
            n = table_.fail_child(child_id, done, 16);
            for (size_t i = 0; i < n; ++i)
                transport_.enqueue_parent(done[i]);
        } while (n == 16);
    }

    void AggregatorNode::watchdog_loop()
    {
        Message expired[64];
        while (!stopping_)
        {
            Sleep(100);
            Message update;
            if (states_.collect(id_, update))
                transport_.enqueue_parent(update);
            size_t n = table_.collect_expired(GetTickCount64(), expired, 64);
            for (size_t i = 0; i < n; ++i)
                transport_.enqueue_parent(expired[i]);
        }
    }
} // namespace ikp
