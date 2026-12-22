#pragma once
#include <stdint.h>
namespace ikp
{
    // Helpers shared by the executables (data_source, aggregator, data_destination).

    // Parses a non-negative decimal number not greater than max.
    // Rejects empty text, signs, spaces, other characters and overflow.
    bool parse_number(const char *text, uint64_t max, uint64_t &value);
    // Installs a Ctrl+C / Ctrl+Break / window-close handler that only sets a flag,
    // so main can shut the process down gracefully.
    void install_stop_handler();
    // True after the user asked the process to stop.
    bool stop_requested();
} // namespace ikp
