#include "ikp/child_state_table.h"
namespace ikp
{
    ChildStateTable::ChildStateTable()
    {
        InitializeCriticalSection(&lock_);
    }
    ChildStateTable::~ChildStateTable()
    {
        DeleteCriticalSection(&lock_);
    }
    bool ChildStateTable::store(uint32_t child_id, uint64_t sequence, const Message &update)
    {
        const State next{sequence, update.registered, update.voted};
        EnterCriticalSection(&lock_);
        State *state = states_.find(child_id);
        bool stored = false;
        if (!state)
            stored = states_.insert(child_id, next);
        else if (sequence > state->sequence)
        {
            *state = next;
            stored = true;
        }
        if (stored)
        {
            if (update.cutoff > last_cutoff_)
                last_cutoff_ = update.cutoff;
            dirty_ = true;
        }
        LeaveCriticalSection(&lock_);
        return stored;
    }
    bool ChildStateTable::collect(uint32_t self_id, Message &update)
    {
        EnterCriticalSection(&lock_);
        const bool changed = dirty_;
        if (changed)
        {
            uint64_t registered = 0, voted = 0;
            states_.for_each([&](uint32_t, const State &state)
                             {
                // voted <= registered in every state, so checking registered covers both sums.
                if (UINT64_MAX - registered >= state.registered)
                {
                    registered += state.registered;
                    voted += state.voted;
                } });
            update = Message();
            update.type = MessageType::Update;
            update.sender_id = self_id;
            update.cutoff = last_cutoff_;
            update.registered = registered;
            update.voted = voted;
            dirty_ = false;
        }
        LeaveCriticalSection(&lock_);
        return changed;
    }
} // namespace ikp
