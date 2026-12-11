#pragma once
#include <stddef.h>
#include <stdint.h>
namespace ikp
{
    // Query goes down the tree, Result answers a query, Update is sent unsolicited.
    enum class MessageType : uint32_t
    {
        Query = 1,
        Result = 2,
        Update = 3
    };
    // What a query targets: whole country, one region (with subregions), or one station.
    enum class Scope : uint32_t
    {
        Country = 0,
        Region = 1,
        Station = 2
    };
    // Result quality: all children answered, some did, target unknown, or none did.
    enum class Status : uint32_t
    {
        Ok = 0,
        Partial = 1,
        NotFound = 2,
        Failed = 3
    };
    // Network message. request_id is kept on every level, sender_id is the immediate
    // sender, cutoff is the snapshot time in Unix seconds (0 = latest state).
    struct Message
    {
        MessageType type = MessageType::Query;
        uint64_t request_id = 0;
        uint32_t sender_id = 0;
        Scope scope = Scope::Country;
        uint32_t target_id = 0;
        uint64_t cutoff = 0;
        uint64_t registered = 0;
        uint64_t voted = 0;
        Status status = Status::Ok;
    };
    // Size of one TCP frame: magic, version, fields, reserved.
    constexpr size_t WireSize = 64;
    // Writes a fixed-width big-endian frame. Never transmit a native C++ struct.
    // Returns false if the message is not valid.
    bool encode(const Message &message, unsigned char (&wire)[WireSize]);
    // Parses a frame. Rejects a wrong magic/version/reserved field or an invalid message.
    bool decode(const unsigned char (&wire)[WireSize], Message &message);
    // Structural checks: known enums, nonzero sender, Country <=> target 0, voted <= registered,
    // Query/Result have a request ID, Update has none, Query carries no counts.
    bool valid_message(const Message &message);
} // namespace ikp
