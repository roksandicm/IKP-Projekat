#include "ikp/query_table.h"
#include <new>

namespace ikp
{
    struct ActiveQuery
    {
        Message query;
        ULONGLONG deadline = 0;
        size_t expected = 0;
        uint32_t *child_ids = nullptr;
        bool *answered = nullptr;
        size_t answered_count = 0;
        size_t ok_count = 0;   // children that answered Ok
        size_t data_count = 0; // children that contributed numbers (Ok or Partial)
        size_t bad_count = 0;  // Partial, Failed or overflow
        uint64_t registered = 0;
        uint64_t voted = 0;
        ActiveQuery() = default;
        ActiveQuery(const ActiveQuery &) = delete;
        ActiveQuery &operator=(const ActiveQuery &) = delete;
        ~ActiveQuery()
        {
            delete[] child_ids;
            delete[] answered;
        }
        // Index of a child that still owes an answer, or expected if there is none.
        size_t waiting_index(uint32_t child_id) const
        {
            for (size_t i = 0; i < expected; ++i)
                if (child_ids[i] == child_id)
                    return answered[i] ? expected : i;
            return expected;
        }
        // Records the answer of one child. Returns true when all children have answered.
        bool add_answer(size_t index, Status status, uint64_t child_registered, uint64_t child_voted)
        {
            answered[index] = true;
            ++answered_count;
            if (status == Status::Failed)
                ++bad_count;
            else if (status != Status::NotFound) // NotFound contributes nothing
            {
                if (UINT64_MAX - registered < child_registered || UINT64_MAX - voted < child_voted)
                    ++bad_count; // overflow: do not add
                else
                {
                    registered += child_registered;
                    voted += child_voted;
                    ++data_count;
                    if (status == Status::Ok)
                        ++ok_count;
                    else
                        ++bad_count;
                }
            }
            return answered_count == expected;
        }
    };

    QueryTable::QueryTable(uint32_t self_id) : self_id_(self_id)
    {
        InitializeCriticalSection(&lock_);
    }

    QueryTable::~QueryTable()
    {
        map_.for_each([](uint64_t, ActiveQuery *q)
                      { delete q; });
        map_.clear();
        DeleteCriticalSection(&lock_);
    }

    // complete = every child answered. Otherwise the query ended by timeout/failure.
    Message QueryTable::build(const ActiveQuery &q, bool complete) const
    {
        Message m;
        m.type = MessageType::Result;
        m.request_id = q.query.request_id;
        m.sender_id = self_id_;
        m.scope = q.query.scope;
        m.target_id = q.query.target_id;
        m.cutoff = q.query.cutoff;
        m.registered = q.registered;
        m.voted = q.voted;
        if (complete && q.bad_count == 0)
            m.status = q.ok_count ? Status::Ok : Status::NotFound;
        else
            m.status = q.data_count ? Status::Partial : Status::Failed;
        return m;
    }

    bool QueryTable::begin(const Message &query, const RoutePlan &plan, ULONGLONG deadline_tick)
    {
        size_t n = plan.count();
        if (!n)
            return false;
        ActiveQuery *q = new (std::nothrow) ActiveQuery;
        if (!q)
            return false;
        q->child_ids = new (std::nothrow) uint32_t[n];
        q->answered = new (std::nothrow) bool[n]();
        if (!q->child_ids || !q->answered)
        {
            delete q;
            return false;
        }
        for (size_t i = 0; i < n; ++i)
            q->child_ids[i] = plan.child_id(i);
        q->query = query;
        q->expected = n;
        q->deadline = deadline_tick;
        EnterCriticalSection(&lock_);
        bool ok = map_.insert(query.request_id, q);
        LeaveCriticalSection(&lock_);
        if (!ok)
            delete q;
        return ok;
    }

    QueryTable::Outcome QueryTable::on_result(const Message &r, uint32_t child_id, Message &final_message)
    {
        if (r.type != MessageType::Result || !valid_message(r))
            return Outcome::Ignored;
        Outcome outcome = Outcome::Ignored;
        EnterCriticalSection(&lock_);
        ActiveQuery **slot = map_.find(r.request_id);
        if (slot)
        {
            ActiveQuery *q = *slot;
            const size_t index = q->waiting_index(child_id);
            if (index < q->expected && r.scope == q->query.scope && r.target_id == q->query.target_id &&
                r.cutoff == q->query.cutoff)
            {
                outcome = Outcome::Pending;
                if (q->add_answer(index, r.status, r.registered, r.voted))
                {
                    final_message = build(*q, true);
                    map_.erase(r.request_id);
                    delete q;
                    outcome = Outcome::Completed;
                }
            }
        }
        LeaveCriticalSection(&lock_);
        return outcome;
    }

    void QueryTable::mark_lost(uint32_t child_id)
    {
        EnterCriticalSection(&lock_);
        lost_.insert(child_id, true);
        LeaveCriticalSection(&lock_);
    }

    bool QueryTable::is_lost(uint32_t child_id)
    {
        EnterCriticalSection(&lock_);
        const bool lost = lost_.find(child_id) != nullptr;
        LeaveCriticalSection(&lock_);
        return lost;
    }

    size_t QueryTable::fail_child(uint32_t child_id, Message *out, size_t max)
    {
        size_t n = 0;
        EnterCriticalSection(&lock_);
        map_.for_each([&](uint64_t, ActiveQuery *q)
                      {
            const size_t index = q->waiting_index(child_id);
            if (n < max && index < q->expected && q->add_answer(index, Status::Failed, 0, 0))
                out[n++] = build(*q, true); });
        // The map must not change during for_each, so completed queries are removed here.
        for (size_t i = 0; i < n; ++i)
        {
            ActiveQuery **slot = map_.find(out[i].request_id);
            delete *slot;
            map_.erase(out[i].request_id);
        }
        LeaveCriticalSection(&lock_);
        return n;
    }

    bool QueryTable::fail(uint64_t request_id, Message &final_message)
    {
        EnterCriticalSection(&lock_);
        ActiveQuery **slot = map_.find(request_id);
        bool found = slot != nullptr;
        if (found)
        {
            ActiveQuery *q = *slot;
            final_message = build(*q, false);
            map_.erase(request_id);
            delete q;
        }
        LeaveCriticalSection(&lock_);
        return found;
    }

    size_t QueryTable::collect_expired(ULONGLONG now_tick, Message *out, size_t max)
    {
        uint64_t ids[64];
        size_t n = 0;
        if (max > 64)
            max = 64;
        EnterCriticalSection(&lock_);
        map_.for_each([&](uint64_t id, ActiveQuery *q)
                      {
            if (n < max && q->deadline <= now_tick)
                ids[n++] = id; });
        for (size_t i = 0; i < n; ++i)
        {
            ActiveQuery **slot = map_.find(ids[i]);
            ActiveQuery *q = *slot;
            out[i] = build(*q, false);
            map_.erase(ids[i]);
            delete q;
        }
        LeaveCriticalSection(&lock_);
        return n;
    }

    size_t QueryTable::size()
    {
        EnterCriticalSection(&lock_);
        size_t n = map_.size();
        LeaveCriticalSection(&lock_);
        return n;
    }
} // namespace ikp
