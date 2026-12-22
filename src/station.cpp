#include "ikp/station.h"
#include <time.h>
namespace ikp
{
    static uint64_t now_seconds()
    {
        return static_cast<uint64_t>(time(nullptr));
    }
    Station::Station(const NodeConfig &config, uint64_t registered) : config_(config), registered_(registered)
    {
        InitializeCriticalSection(&send_lock_);
        history_.append(TurnoutSample{now_seconds(), registered_, 0});
    }
    Station::~Station()
    {
        stop();
        close_socket(listener_);
        close_socket(parent_);
        DeleteCriticalSection(&send_lock_);
    }
    bool Station::start(DWORD accept_timeout_ms)
    {
        if (thread_ || InterlockedCompareExchange(&stopping_, 0, 0) || config_.kind != NodeKind::Station)
            return false;
        listener_ = listen_tcp(config_.host, config_.port);
        if (listener_ == INVALID_SOCKET)
            return false;
        accept_timeout_ms_ = accept_timeout_ms;
        InterlockedExchange(&running_, 1);
        thread_ = CreateThread(nullptr, 0, entry, this, 0, nullptr);
        if (thread_)
            return true;
        InterlockedExchange(&running_, 0);
        close_socket(listener_);
        return false;
    }
    void Station::stop()
    {
        InterlockedExchange(&stopping_, 1);
        if (thread_)
        {
            WaitForSingleObject(thread_, INFINITE);
            CloseHandle(thread_);
            thread_ = nullptr;
        }
    }
    bool Station::connected()
    {
        return InterlockedCompareExchange(&connected_, 0, 0) != 0;
    }
    bool Station::running()
    {
        return InterlockedCompareExchange(&running_, 0, 0) != 0;
    }
    DWORD WINAPI Station::entry(void *context)
    {
        Station *self = static_cast<Station *>(context);
        self->run();
        InterlockedExchange(&self->running_, 0);
        return 0;
    }
    bool Station::accept_parent()
    {
        const ULONGLONG deadline = GetTickCount64() + accept_timeout_ms_;
        while (parent_ == INVALID_SOCKET && !InterlockedCompareExchange(&stopping_, 0, 0) &&
               GetTickCount64() < deadline)
            parent_ = accept_tcp(listener_, 100);
        close_socket(listener_);
        if (parent_ == INVALID_SOCKET)
            return false;
        InterlockedExchange(&connected_, 1);
        return true;
    }
    void Station::run()
    {
        if (!accept_parent())
            return;
        while (!InterlockedCompareExchange(&stopping_, 0, 0))
        {
            WSAPOLLFD poll{};
            poll.fd = parent_;
            poll.events = POLLRDNORM;
            const int ready = WSAPoll(&poll, 1, 100);
            if (ready == 0)
                continue;
            Message query;
            if (ready < 0 || !receive_message(parent_, query, 3000, &stopping_))
                break; // parent closed, sent an invalid frame, or stop() was called
            if (query.type != MessageType::Query || query.sender_id != config_.parent_id)
                continue;
            if (!send(answer(query)))
                break;
        }
        // Tells the parent at once. The handle stays allocated because publish() may use it.
        shutdown(parent_, SD_BOTH);
    }
    Message Station::answer(const Message &query)
    {
        Message result = query;
        result.type = MessageType::Result;
        result.sender_id = config_.id;
        TurnoutSample sample;
        if (query.scope == Scope::Station && query.target_id != config_.id)
            result.status = Status::NotFound;
        else if (history_.snapshot(query.cutoff, sample)) // no data before cutoff -> Ok with 0 / 0
        {
            result.registered = sample.registered;
            result.voted = sample.voted;
        }
        return result;
    }
    bool Station::send(const Message &message)
    {
        EnterCriticalSection(&send_lock_);
        const bool ok = send_message(parent_, message);
        if (!ok)
            shutdown(parent_, SD_BOTH);
        LeaveCriticalSection(&send_lock_);
        return ok;
    }
    bool Station::publish(uint64_t voted)
    {
        if (!connected() || !running())
            return false;
        Message update;
        update.type = MessageType::Update;
        update.sender_id = config_.id;
        update.cutoff = now_seconds();
        update.registered = registered_;
        update.voted = voted;
        return history_.append(TurnoutSample{update.cutoff, registered_, voted}) && send(update);
    }
} // namespace ikp
