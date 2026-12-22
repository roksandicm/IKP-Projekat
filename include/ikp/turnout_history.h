#pragma once
#include "ikp/network.h"
namespace ikp
{
    // State of one polling station at a moment (Unix seconds).
    struct TurnoutSample
    {
        uint64_t time = 0;
        uint64_t registered = 0;
        uint64_t voted = 0;
    };

    // Growing array of samples ordered by time. Every public method takes the internal lock.
    class TurnoutHistory
    {
        TurnoutSample *samples_ = nullptr;
        size_t count_ = 0;
        size_t capacity_ = 0;
        CRITICAL_SECTION lock_;

    public:
        TurnoutHistory();
        ~TurnoutHistory();
        TurnoutHistory(const TurnoutHistory &) = delete;
        TurnoutHistory &operator=(const TurnoutHistory &) = delete;
        // Appends a sample. Returns false if it is older than the last one, if
        // voted > registered, or if memory allocation fails.
        bool append(const TurnoutSample &sample);
        // Finds the latest sample with time <= cutoff (cutoff 0 = latest overall).
        // Returns false if there is none.
        bool snapshot(uint64_t cutoff, TurnoutSample &out);
    };
} // namespace ikp
