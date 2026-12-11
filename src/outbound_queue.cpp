#include "ikp/outbound_queue.h"
#include <new>
namespace ikp
{
    OutboundQueue::OutboundQueue(size_t limit) : limit_(limit ? limit : 1)
    {
        InitializeCriticalSection(&lock_);
        InitializeConditionVariable(&readable_);
        InitializeConditionVariable(&writable_);
    }
    OutboundQueue::~OutboundQueue()
    {
        close();
        while (head_)
        {
            Entry *entry = head_;
            head_ = head_->next;
            delete entry;
        }
        DeleteCriticalSection(&lock_);
    }
    bool OutboundQueue::push(const OutboundMessage &item)
    {
        EnterCriticalSection(&lock_);
        while (size_ == limit_ && !closed_)
            SleepConditionVariableCS(&writable_, &lock_, INFINITE);
        if (closed_)
        {
            LeaveCriticalSection(&lock_);
            return false;
        }
        Entry *entry = new (std::nothrow) Entry{item, nullptr};
        if (!entry)
        {
            LeaveCriticalSection(&lock_);
            return false;
        }
        if (tail_)
            tail_->next = entry;
        else
            head_ = entry;
        tail_ = entry;
        ++size_;
        WakeConditionVariable(&readable_);
        LeaveCriticalSection(&lock_);
        return true;
    }
    bool OutboundQueue::pop(OutboundMessage &item)
    {
        EnterCriticalSection(&lock_);
        while (!head_ && !closed_)
            SleepConditionVariableCS(&readable_, &lock_, INFINITE);
        if (!head_)
        {
            LeaveCriticalSection(&lock_);
            return false;
        }
        Entry *entry = head_;
        item = entry->item;
        head_ = entry->next;
        if (!head_)
            tail_ = nullptr;
        delete entry;
        --size_;
        WakeConditionVariable(&writable_);
        LeaveCriticalSection(&lock_);
        return true;
    }
    void OutboundQueue::close()
    {
        EnterCriticalSection(&lock_);
        closed_ = true;
        WakeAllConditionVariable(&readable_);
        WakeAllConditionVariable(&writable_);
        LeaveCriticalSection(&lock_);
    }
    size_t OutboundQueue::size()
    {
        EnterCriticalSection(&lock_);
        size_t count = size_;
        LeaveCriticalSection(&lock_);
        return count;
    }
} // namespace ikp
