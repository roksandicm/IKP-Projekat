#pragma once
#include "ikp/network.h"
#include <new>
#include <stddef.h>

namespace ikp
{
    // Generic bounded circular buffer. Many producers / many consumers.
    // push blocks while full, pop blocks while empty. close() wakes everyone;
    // pop still drains items accepted before close.
    // T must be default constructible and copy assignable.
    template <class T>
    class CircularBuffer
    {
        T *items_;
        size_t capacity_;
        size_t head_ = 0, tail_ = 0, count_ = 0;
        bool closed_ = false;
        CRITICAL_SECTION lock_;
        CONDITION_VARIABLE readable_, writable_;

    public:
        // capacity is the maximum number of stored items; 0 is treated as 1.
        explicit CircularBuffer(size_t capacity = 1024) : capacity_(capacity ? capacity : 1)
        {
            items_ = new T[capacity_];
            InitializeCriticalSection(&lock_);
            InitializeConditionVariable(&readable_);
            InitializeConditionVariable(&writable_);
        }
        // All producers and consumers must have finished before destruction.
        ~CircularBuffer()
        {
            close();
            DeleteCriticalSection(&lock_);
            delete[] items_;
        }
        CircularBuffer(const CircularBuffer &) = delete;
        CircularBuffer &operator=(const CircularBuffer &) = delete;

        // Stores a copy of item, blocking while full. Returns false after close().
        bool push(const T &item)
        {
            EnterCriticalSection(&lock_);
            while (count_ == capacity_ && !closed_)
                SleepConditionVariableCS(&writable_, &lock_, INFINITE);
            if (closed_)
            {
                LeaveCriticalSection(&lock_);
                return false;
            }
            items_[tail_] = item;
            tail_ = (tail_ + 1) % capacity_;
            ++count_;
            LeaveCriticalSection(&lock_);
            WakeConditionVariable(&readable_);
            return true;
        }
        // Removes the oldest item, blocking while empty.
        // Returns false only when closed and fully drained.
        bool pop(T &item)
        {
            EnterCriticalSection(&lock_);
            while (count_ == 0 && !closed_)
                SleepConditionVariableCS(&readable_, &lock_, INFINITE);
            if (count_ == 0)
            {
                LeaveCriticalSection(&lock_);
                return false;
            }
            item = items_[head_];
            head_ = (head_ + 1) % capacity_;
            --count_;
            LeaveCriticalSection(&lock_);
            WakeConditionVariable(&writable_);
            return true;
        }
        // Rejects further pushes and wakes all blocked producers and consumers.
        void close()
        {
            EnterCriticalSection(&lock_);
            closed_ = true;
            LeaveCriticalSection(&lock_);
            WakeAllConditionVariable(&readable_);
            WakeAllConditionVariable(&writable_);
        }
        // Current number of stored items.
        size_t size()
        {
            EnterCriticalSection(&lock_);
            size_t n = count_;
            LeaveCriticalSection(&lock_);
            return n;
        }
    };
} // namespace ikp
