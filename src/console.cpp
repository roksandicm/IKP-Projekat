#include "ikp/console.h"
#include <errno.h>
#include <stdlib.h>
#include <windows.h>
namespace ikp
{
    static volatile LONG g_stop = 0;
    static BOOL WINAPI on_control(DWORD event)
    {
        InterlockedExchange(&g_stop, 1);
        // Windows ends the process as soon as this handler returns for these events.
        // Waiting gives main time to finish; its exit ends the process (and this thread) earlier.
        if (event == CTRL_CLOSE_EVENT || event == CTRL_LOGOFF_EVENT || event == CTRL_SHUTDOWN_EVENT)
            Sleep(4500);
        return TRUE;
    }
    bool parse_number(const char *text, uint64_t max, uint64_t &value)
    {
        if (!text || !*text)
            return false;
        for (const char *digit = text; *digit; ++digit)
            if (*digit < '0' || *digit > '9')
                return false;
        errno = 0;
        unsigned long long number = strtoull(text, nullptr, 10);
        if (errno || number > max)
            return false;
        value = number;
        return true;
    }
    void install_stop_handler()
    {
        SetConsoleCtrlHandler(on_control, TRUE);
    }
    bool stop_requested()
    {
        return InterlockedCompareExchange(&g_stop, 0, 0) != 0;
    }
} // namespace ikp
