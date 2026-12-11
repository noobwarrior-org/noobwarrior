/*
 * Copyright (C) 2026 Hattozo
 *
 * This file is part of noobWarrior.
 *
 * noobWarrior is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 3 of the License, or (at your option) any later version.
 *
 * noobWarrior is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with noobWarrior; if not, see
 * <https://www.gnu.org/licenses/>.
 */
// === noobWarrior ===
// File: Platform.h
// Started by: Hattozo
// Started on: 12/7/2026
// Description: The host primitives the runtime shares between Windows and
//              macOS: waiting on a 32-bit value, slim locks that fit inside
//              bionic's lock structs, ticks, thread ids and randomness.
#pragma once

#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <filesystem>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#else
#ifdef __linux__
#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>
#else
#include <os/os_sync_wait_on_address.h>
#endif
#include <pthread.h>
#include <sched.h>
#include <stdlib.h>
#include <time.h>
#endif

namespace NoobWarrior::Android {

constexpr uint32_t kWaitForever = 0xffffffffu;

#ifdef _WIN32

inline bool WaitOnU32(volatile void *addr, uint32_t expected, uint32_t ms) {
    return WaitOnAddress(addr, &expected, sizeof(expected), ms == kWaitForever ? INFINITE : ms);
}
inline void WakeOneU32(void *addr) { WakeByAddressSingle(addr); }
inline void WakeAllU32(void *addr) { WakeByAddressAll(addr); }
inline uint64_t TickMs() { return GetTickCount64(); }
inline void SleepMs(uint32_t ms) { Sleep(ms); }
inline uint32_t HostThreadId() { return GetCurrentThreadId(); }
inline void FillRandom(void *buf, size_t n) {
    BCryptGenRandom(nullptr, (PUCHAR)buf, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
}

using SlimLock = SRWLOCK;
inline void LockExclusive(SlimLock *l) { AcquireSRWLockExclusive(l); }
inline bool TryLockExclusive(SlimLock *l) { return TryAcquireSRWLockExclusive(l); }
inline void UnlockExclusive(SlimLock *l) { ReleaseSRWLockExclusive(l); }
inline void LockShared(SlimLock *l) { AcquireSRWLockShared(l); }
inline void UnlockShared(SlimLock *l) { ReleaseSRWLockShared(l); }

#else

inline bool WaitOnU32(volatile void *addr, uint32_t expected, uint32_t ms) {
#ifdef __linux__
    timespec timeout{ms / 1000, long(ms % 1000) * 1000000};
    return syscall(SYS_futex, addr, FUTEX_WAIT_PRIVATE, expected, ms == kWaitForever ? nullptr : &timeout) >= 0 || errno != ETIMEDOUT;
}
inline void WakeOneU32(void *addr) { syscall(SYS_futex, addr, FUTEX_WAKE_PRIVATE, 1); }
inline void WakeAllU32(void *addr) { syscall(SYS_futex, addr, FUTEX_WAKE_PRIVATE, INT32_MAX); }
inline uint64_t TickMs() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000ull + ts.tv_nsec / 1000000;
}
#else
    int r;
    if (ms == kWaitForever)
        r = os_sync_wait_on_address((void *)addr, expected, 4, OS_SYNC_WAIT_ON_ADDRESS_NONE);
    else
        r = os_sync_wait_on_address_with_timeout((void *)addr, expected, 4, OS_SYNC_WAIT_ON_ADDRESS_NONE,
                                                 OS_CLOCK_MACH_ABSOLUTE_TIME, (uint64_t)ms * 1000000ull);
    return r >= 0 || errno != ETIMEDOUT;
}
inline void WakeOneU32(void *addr) { os_sync_wake_by_address_any(addr, 4, OS_SYNC_WAKE_BY_ADDRESS_NONE); }
inline void WakeAllU32(void *addr) { os_sync_wake_by_address_all(addr, 4, OS_SYNC_WAKE_BY_ADDRESS_NONE); }
inline uint64_t TickMs() { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000ull; }
#endif
inline void SleepMs(uint32_t ms) {
    timespec ts{(time_t)(ms / 1000), (long)(ms % 1000) * 1000000L};
    nanosleep(&ts, nullptr);
}
inline uint32_t HostThreadId() {
#ifdef __linux__
    return gettid();
#else
    uint64_t id = 0;
    pthread_threadid_np(nullptr, &id);
    return (uint32_t)id;
#endif
}
inline void FillRandom(void *buf, size_t n) { arc4random_buf(buf, n); }

struct SlimLock {
    std::atomic<uint32_t> state{0};
};
static_assert(sizeof(SlimLock) == 4);

constexpr uint32_t kSlimWriter = 0x80000000u, kSlimWaiters = 0x40000000u, kSlimReaders = 0x3fffffffu;

inline bool TryLockExclusive(SlimLock *l) {
    uint32_t expected = 0;
    return l->state.compare_exchange_strong(expected, kSlimWriter, std::memory_order_acquire);
}
inline void LockExclusive(SlimLock *l) {
    for (;;) {
        uint32_t s = l->state.load(std::memory_order_relaxed);
        if ((s & ~kSlimWaiters) == 0) {
            if (l->state.compare_exchange_weak(s, kSlimWriter | (s & kSlimWaiters), std::memory_order_acquire))
                return;
            continue;
        }
        if (!(s & kSlimWaiters) && !l->state.compare_exchange_weak(s, s | kSlimWaiters, std::memory_order_relaxed))
            continue;
        WaitOnU32(&l->state, s | kSlimWaiters, kWaitForever);
    }
}
inline void LockShared(SlimLock *l) {
    for (;;) {
        uint32_t s = l->state.load(std::memory_order_relaxed);
        if (!(s & kSlimWriter)) {
            if (l->state.compare_exchange_weak(s, s + 1, std::memory_order_acquire))
                return;
            continue;
        }
        if (!(s & kSlimWaiters) && !l->state.compare_exchange_weak(s, s | kSlimWaiters, std::memory_order_relaxed))
            continue;
        WaitOnU32(&l->state, s | kSlimWaiters, kWaitForever);
    }
}
inline void ReleaseSlim(SlimLock *l, uint32_t s, uint32_t next) {
    while (!l->state.compare_exchange_weak(s, next | (s & kSlimWaiters & (next ? ~0u : 0u)), std::memory_order_release))
        next = (s & kSlimWriter) ? 0 : (s & kSlimReaders) - 1;
    if (!next && (s & kSlimWaiters))
        WakeAllU32(&l->state);
}
inline void UnlockExclusive(SlimLock *l) { ReleaseSlim(l, l->state.load(std::memory_order_relaxed), 0); }
inline void UnlockShared(SlimLock *l) {
    uint32_t s = l->state.load(std::memory_order_relaxed);
    ReleaseSlim(l, s, (s & kSlimReaders) - 1);
}

#endif

std::filesystem::path ExecutableDir();

}
