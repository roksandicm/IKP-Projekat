#pragma once
#include "ikp/circular_buffer.h"
#include "ikp/transport.h"

namespace ikp
{
    // Receive buffer shared by TP (Transport) and TC. TOZ is the only consumer.
    class InboundBuffer : public InboundSink
    {
        CircularBuffer<ReceivedMessage> buffer_;

    public:
        explicit InboundBuffer(size_t capacity = 4096) : buffer_(capacity) {}
        bool push(const ReceivedMessage &message) override { return buffer_.push(message); }
        void close() override { buffer_.close(); }
        bool pop(ReceivedMessage &message) { return buffer_.pop(message); }
    };
} // namespace ikp