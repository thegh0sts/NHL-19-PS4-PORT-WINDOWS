// SPDX-License-Identifier: GPL-2.0-or-later
// The processor's load for the frame-rate counter (bbport_overlay.cpp). On its own, so windows.h stays here.

#ifdef _WIN32
#include <windows.h>
#else
#include <cstdio>
#endif

namespace BbCounter {

// Percent of the whole processor used since the last call, by every program (as Task Manager); -1 the
// first time and when the system doesn't say. One thread only (the present thread).
float ProcessorLoad() {
    unsigned long long idle = 0, total = 0;
#ifdef _WIN32
    FILETIME idle_time, kernel_time, user_time; // the kernel's includes the idle time
    if (!GetSystemTimes(&idle_time, &kernel_time, &user_time)) return -1;
    const auto number = [](const FILETIME& t) { return (static_cast<unsigned long long>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    idle = number(idle_time);
    total = number(kernel_time) + number(user_time);
#else
    std::FILE* file = std::fopen("/proc/stat", "r");
    if (!file) return -1;
    unsigned long long t[8] = {};
    const int got = std::fscanf(file, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &t[0], &t[1], &t[2], &t[3], &t[4], &t[5], &t[6], &t[7]);
    std::fclose(file);
    if (got < 5) return -1;
    idle = t[3] + t[4];
    for (const auto n : t) total += n;
#endif
    static unsigned long long last_idle = 0, last_total = 0;
    const unsigned long long idle_since = idle - last_idle, total_since = total - last_total;
    const bool first = last_total == 0;
    last_idle = idle;
    last_total = total;
    if (first || total_since == 0 || idle_since > total_since) return -1;
    return 100.0f * float(double(total_since - idle_since) / double(total_since));
}

} // namespace BbCounter
