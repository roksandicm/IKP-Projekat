#pragma once
#include "ikp/network.h"
namespace ikp
{
    // One frame waiting for TS: destination child socket and the message to encode.
    // to_parent frames ignore socket: TS resolves the current parent when it sends.
    struct OutboundMessage
    {
        SOCKET socket = INVALID_SOCKET;
        Message message;
        bool to_parent = false;
    };

    // Bounded, thread-safe FIFO implemented as a singly linked list (no STL).
    // Many producers (workers) push, one consumer (TS) pops. A full queue blocks
    // producers (backpressure). close() wakes every waiter; the consumer may still
    // drain messages that were accepted before close.
    class OutboundQueue
    {
        struct Entry
        {
            OutboundMessage item;
            Entry *next;
        };
        Entry *head_ = nullptr;
        Entry *tail_ = nullptr;
        size_t size_ = 0;
        const size_t limit_;
        bool closed_ = false;
        CRITICAL_SECTION lock_;
        CONDITION_VARIABLE readable_, writable_;

    public:
        // limit is the maximum number of queued messages; 0 is treated as 1.
        explicit OutboundQueue(size_t limit = 4096);
        // Closes the queue and frees messages that were never sent.
        ~OutboundQueue();
        OutboundQueue(const OutboundQueue &) = delete;
        OutboundQueue &operator=(const OutboundQueue &) = delete;
        // Appends a copy of item, blocking while the queue is full.
        // Returns false if the queue is closed or memory allocation fails.
        bool push(const OutboundMessage &item);
        // Removes the oldest item, blocking while the queue is empty.
        // Returns false only when the queue is closed and fully drained.
        bool pop(OutboundMessage &item);
        // Rejects further pushes and wakes all blocked producers and consumers.
        void close();
        // Current number of queued messages.
        size_t size();
    };
} // namespace ikp
