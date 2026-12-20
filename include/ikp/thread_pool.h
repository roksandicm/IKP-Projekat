#pragma once
#include "ikp/circular_buffer.h"

namespace ikp
{
    struct Job
    {
        void (*fn)(void *) = nullptr;
        void *arg = nullptr;
    };

    // Fixed pool of worker threads fed by a CircularBuffer of jobs.
    // stop() lets workers drain queued jobs, then joins them.
    class ThreadPool
    {
        CircularBuffer<Job> jobs_;
        size_t count_;
        HANDLE *threads_ = nullptr;
        size_t started_ = 0;
        static DWORD WINAPI entry(void *context);

    public:
        explicit ThreadPool(size_t workers = 3, size_t queue_limit = 1024);
        ~ThreadPool();
        ThreadPool(const ThreadPool &) = delete;
        ThreadPool &operator=(const ThreadPool &) = delete;
        bool start();
        // Blocks while the job queue is full. Returns false after stop().
        bool submit(void (*fn)(void *), void *arg);
        void stop();
    };
} // namespace ikp