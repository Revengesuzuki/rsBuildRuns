// Copyright (C) 2026 Revengesuzuki
// SPDX-License-Identifier: GPL-3.0-or-later
// Additional terms: see NOTICE

#include "limits.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#else
#include <unistd.h>
#endif

// Nothing when the system does not say
static size_t taken() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS m{};
    return K32GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof m) ? m.PagefileUsage : 0;
#elif defined(__APPLE__)
    mach_task_basic_info m{};
    mach_msg_type_number_t n = MACH_TASK_BASIC_INFO_COUNT;
    return task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&m), &n) == KERN_SUCCESS ? static_cast<size_t>(m.resident_size) : 0;
#else
    unsigned long all = 0, here = 0;
    std::FILE* f = std::fopen("/proc/self/statm", "re");
    if (!f) return 0;
    const int got = std::fscanf(f, "%lu %lu", &all, &here);
    std::fclose(f);
    return got == 2 ? here * static_cast<size_t>(sysconf(_SC_PAGESIZE)) : 0;
#endif
}

static std::atomic<bool> finished{false};
static std::atomic<void (*)()> last{nullptr};

void beforeTheEnd(void (*what)()) { last = what; }

void limit(std::chrono::seconds time, size_t megabytes) {
    std::thread([=] {
        const auto end = std::chrono::steady_clock::now() + time;
        for (;;) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            if (finished) return;
            const bool late = std::chrono::steady_clock::now() >= end;
            if (!late && taken() >> 20 < megabytes) continue;
            if (finished.exchange(true)) return;
            const std::string most = late ? std::to_string(time.count()) + " seconds" : std::to_string(megabytes) + " MB of memory";
            std::fprintf(stderr, "rsbuildruns: this takes more than %s, so nothing was checked\n", most.c_str());
            std::fflush(stderr);
            if (const auto what = last.load()) what();
            std::_Exit(2);
        }
    }).detach();
}

void unlimited() {
    // the other side may be at its last words, and those count
    if (finished.exchange(true)) for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));
}
