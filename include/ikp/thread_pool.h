#pragma once
#include "ikp/circular_buffer.h"

namespace ikp
{
    // One unit of work: the function fn is called with arg by some worker.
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
        // Worker body: runs jobs until the queue is closed and drained.
        static DWORD WINAPI entry(void *context);

    public:
        // Threads are created by start(), not here.
        explicit ThreadPool(size_t workers = 3, size_t queue_limit = 1024);
        // Calls stop().
        ~ThreadPool();
        ThreadPool(const ThreadPool &) = delete;
        ThreadPool &operator=(const ThreadPool &) = delete;
        // Creates the workers. Call once. Returns false if a thread could not be created.
        bool start();
        // Blocks while the job queue is full. Returns false after stop().
        bool submit(void (*fn)(void *), void *arg);
        // Rejects new jobs, runs the queued ones and joins all workers.
        void stop();
    };
} // namespace ikp
