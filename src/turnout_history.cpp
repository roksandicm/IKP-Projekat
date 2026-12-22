#include "ikp/turnout_history.h"
#include <new>
namespace ikp
{
    TurnoutHistory::TurnoutHistory()
    {
        InitializeCriticalSection(&lock_);
    }
    TurnoutHistory::~TurnoutHistory()
    {
        DeleteCriticalSection(&lock_);
        delete[] samples_;
    }
    bool TurnoutHistory::append(const TurnoutSample &sample)
    {
        if (sample.voted > sample.registered)
            return false;
        EnterCriticalSection(&lock_);
        bool ok = !count_ || sample.time >= samples_[count_ - 1].time;
        if (ok && count_ == capacity_)
        {
            const size_t capacity = capacity_ ? capacity_ * 2 : 64;
            TurnoutSample *grown = new (std::nothrow) TurnoutSample[capacity];
            ok = grown != nullptr;
            if (ok)
            {
                for (size_t i = 0; i < count_; ++i)
                    grown[i] = samples_[i];
                delete[] samples_;
                samples_ = grown;
                capacity_ = capacity;
            }
        }
        if (ok)
            samples_[count_++] = sample;
        LeaveCriticalSection(&lock_);
        return ok;
    }
    bool TurnoutHistory::snapshot(uint64_t cutoff, TurnoutSample &out)
    {
        EnterCriticalSection(&lock_);
        // Binary search for the number of samples with time <= cutoff.
        size_t low = 0, high = count_;
        if (!cutoff)
            low = high;
        while (low < high)
        {
            const size_t middle = low + (high - low) / 2;
            if (samples_[middle].time <= cutoff)
                low = middle + 1;
            else
                high = middle;
        }
        const bool found = low > 0;
        if (found)
            out = samples_[low - 1];
        LeaveCriticalSection(&lock_);
        return found;
    }
} // namespace ikp
