#include "ikp/thread_pool.h"
#include <new>

namespace ikp
{
    ThreadPool::ThreadPool(size_t workers, size_t queue_limit)
        : jobs_(queue_limit), count_(workers ? workers : 1) {}

    ThreadPool::~ThreadPool()
    {
        stop();
        delete[] threads_;
    }

    DWORD WINAPI ThreadPool::entry(void *context)
    {
        ThreadPool *self = static_cast<ThreadPool *>(context);
        Job job;
        while (self->jobs_.pop(job))
            job.fn(job.arg);
        return 0;
    }

    bool ThreadPool::start()
    {
        threads_ = new (std::nothrow) HANDLE[count_];
        if (!threads_)
            return false;
        for (size_t i = 0; i < count_; ++i)
        {
            HANDLE h = CreateThread(nullptr, 0, entry, this, 0, nullptr);
            if (!h)
            {
                stop();
                return false;
            }
            threads_[started_++] = h;
        }
        return true;
    }

    bool ThreadPool::submit(void (*fn)(void *), void *arg)
    {
        Job job;
        job.fn = fn;
        job.arg = arg;
        return jobs_.push(job);
    }

    void ThreadPool::stop()
    {
        jobs_.close();
        for (size_t i = 0; i < started_; ++i)
        {
            WaitForSingleObject(threads_[i], INFINITE);
            CloseHandle(threads_[i]);
        }
        started_ = 0;
    }
} // namespace ikp