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
// File: Pthread.cpp
// Started by: Hattozo
// Started on: 12/1/2026
// Description: bionic pthreads on top of Win32, laid out inside bionic's own
//              struct sizes (mutex 40, cond 48, rwlock 56, attr 56 bytes).
#include "Bionic.h"

#include "../Platform.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <pthread.h>
#endif

#include <algorithm>
#include <atomic>
#include <climits>
#include <cstring>
#include <mutex>
#include <vector>

extern "C" SYSV int bionic_clock_gettime(int, void *);

using namespace NoobWarrior::Android;

namespace {

constexpr int kMaxKeys = 1024;
constexpr size_t kDefaultStack = 1024 * 1024;

uint32_t sCookieSlot = 0, sSelfSlot = 0;

struct KeyInfo {
    std::atomic<bool> used{false};
    SYSV void (*dtor)(void *) = nullptr;
};
KeyInfo sKeys[kMaxKeys];

}

namespace NoobWarrior::Android {

struct ThreadRecord {
#ifdef _WIN32
    HANDLE handle = nullptr;
#else
    pthread_t handle{};
    uint64_t tls[16] = {};
#endif
    uint32_t tid = 0;
    SYSV void *(*start)(void *) = nullptr;
    void *arg = nullptr;
    void *result = nullptr;
    size_t stackSize = 0;
    std::atomic<bool> detached{false};
    void *keys[kMaxKeys] = {};
    std::vector<std::pair<SYSV void (*)(void *), void *>> threadAtExit;
    uint64_t cookie = 0;
    uintptr_t stackLow = 0, stackHigh = 0;
    std::atomic<uint32_t> stackKnown{0};
};

}

namespace {

thread_local ThreadRecord *tCurrent = nullptr;

void BindThreadPointer(ThreadRecord *rec) {
    tCurrent = rec;
#ifdef _WIN32
    ULONG_PTR low, high;
    GetCurrentThreadStackLimits(&low, &high);
    rec->stackLow = low;
    rec->stackHigh = high;
#else
    pthread_t self = pthread_self();
#ifdef __linux__
    pthread_attr_t attr;
    void *base;
    size_t size;
    if (pthread_getattr_np(self, &attr) != 0 || pthread_attr_getstack(&attr, &base, &size) != 0)
        Fatal("Cannot query stack bounds");
    pthread_attr_destroy(&attr);
    rec->stackLow = (uintptr_t)base;
    rec->stackHigh = rec->stackLow + size;
#else
    rec->stackHigh = (uintptr_t)pthread_get_stackaddr_np(self);
    rec->stackLow = rec->stackHigh - pthread_get_stacksize_np(self);
#endif
    if (!rec->tid)
        rec->tid = HostThreadId();
#endif
    rec->stackKnown.store(1);
    WakeAllU32(&rec->stackKnown);
    rec->cookie = 0x4e570000'00000000ull ^ ((uint64_t)(uintptr_t)rec << 4);
#ifdef _WIN32
    TlsSetValue(sCookieSlot, (void *)rec->cookie);
    TlsSetValue(sSelfSlot, rec);
#else
    rec->tls[1] = rec->tid;
    rec->tls[5] = rec->cookie;
    pthread_setspecific((pthread_key_t)sSelfSlot, rec->tls);
#endif
}

void RunThreadExit(ThreadRecord *rec) {
    for (auto it = rec->threadAtExit.rbegin(); it != rec->threadAtExit.rend(); ++it)
        it->first(it->second);
    rec->threadAtExit.clear();
    for (int round = 0; round < 4; round++) {
        bool any = false;
        for (int k = 0; k < kMaxKeys; k++) {
            void *v = rec->keys[k];
            if (v && sKeys[k].used && sKeys[k].dtor) {
                rec->keys[k] = nullptr;
                sKeys[k].dtor(v);
                any = true;
            }
        }
        if (!any)
            break;
    }
}

#ifdef _WIN32
DWORD WINAPI ThreadTrampoline(LPVOID param) {
#else
void *ThreadTrampoline(void *param) {
#endif
    auto *rec = (ThreadRecord *)param;
    BindThreadPointer(rec);
    rec->result = rec->start(rec->arg);
    RunThreadExit(rec);
    if (rec->detached)
        delete rec;
    return 0;
}

#ifndef _WIN32
bool SpawnThread(ThreadRecord *rec, size_t stackSize) {
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    stackSize = std::max<size_t>((stackSize + 16383) & ~size_t(16383), PTHREAD_STACK_MIN);
    pthread_attr_setstacksize(&attr, stackSize);
    if (rec->detached)
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    int r = pthread_create(&rec->handle, &attr, ThreadTrampoline, rec);
    pthread_attr_destroy(&attr);
    return r == 0;
}
#endif

struct BionicAttr {
    uint32_t flags;
    void *stack_base;
    size_t stack_size;
    size_t guard_size;
    int32_t sched_policy;
    int32_t sched_priority;
    char reserved[16];
};
static_assert(sizeof(BionicAttr) == 56);

struct Mutex {
    uint32_t init;
    uint32_t pad;
    SlimLock lock;
#ifndef _WIN32
    uint32_t lockPad;
#endif
    uint32_t owner;
    uint32_t count;
    char reserved[16];
};
static_assert(sizeof(Mutex) == 40);

constexpr uint32_t kMutexRecursive = 1, kMutexErrorCheck = 2;

uint32_t MutexType(const Mutex *m) { return (m->init >> 14) & 3; }

struct Cond {
    std::atomic<uint32_t> seq;
    int32_t clock;
    char reserved[40];
};
static_assert(sizeof(Cond) == 48);

struct RwLock {
    SlimLock lock;
#ifndef _WIN32
    uint32_t lockPad;
#endif
    std::atomic<int32_t> writerTid;
    char reserved[44];
};
static_assert(sizeof(RwLock) == 56);

int MutexLock(Mutex *m) {
    uint32_t me = HostThreadId();
    uint32_t type = MutexType(m);
    if (type != 0 && m->owner == me) {
        if (type == kMutexErrorCheck)
            return 35;
        m->count++;
        return 0;
    }
    LockExclusive(&m->lock);
    m->owner = me;
    m->count = 1;
    return 0;
}

int MutexUnlock(Mutex *m) {
    if (MutexType(m) != 0) {
        if (m->owner != HostThreadId())
            return 1;
        if (--m->count)
            return 0;
    }
    m->owner = 0;
    m->count = 0;
    UnlockExclusive(&m->lock);
    return 0;
}

uint32_t AbsTimeoutMs(const long long *abstime, int clock) {
    if (!abstime)
        return kWaitForever;
    struct {
        long long s, ns;
    } now;
    bionic_clock_gettime(clock, &now);
    long long ms = (abstime[0] - now.s) * 1000 + (abstime[1] - now.ns) / 1000000;
    return ms <= 0 ? 0 : (uint32_t)std::min<long long>(ms, kWaitForever - 1);
}

}

namespace NoobWarrior::Android {

void InitThreadPointerSlots(uint32_t cookieSlot, uint32_t selfSlot) {
    sCookieSlot = cookieSlot;
    sSelfSlot = selfSlot;
}

ThreadRecord *CurrentThreadRecord() {
    if (!tCurrent) {
        auto *rec = new ThreadRecord;
        rec->tid = HostThreadId();
        rec->detached = true;
        BindThreadPointer(rec);
    }
    return tCurrent;
}

void *StartElfThread(SYSV void *(*entry)(void *), void *arg, size_t stackSize) {
    auto *rec = new ThreadRecord;
    rec->start = entry;
    rec->arg = arg;
    rec->stackSize = stackSize;
#ifdef _WIN32
    DWORD tid = 0;
    rec->handle = CreateThread(nullptr, stackSize, ThreadTrampoline, rec, 0, &tid);
    rec->tid = tid;
#else
    if (!SpawnThread(rec, stackSize))
        Fatal("could not start a thread with a %zu byte stack", stackSize);
#endif
    return rec;
}

void WaitElfThread(void *thread) {
#ifdef _WIN32
    WaitForSingleObject(((ThreadRecord *)thread)->handle, INFINITE);
#else
    pthread_join(((ThreadRecord *)thread)->handle, nullptr);
#endif
}

}

BIONIC_FN(int, pthread_attr_init, BionicAttr *a) {
    memset(a, 0, sizeof(*a));
    a->stack_size = kDefaultStack;
    a->guard_size = 4096;
    return 0;
}
BIONIC_FN(int, pthread_attr_destroy, BionicAttr *) { return 0; }
BIONIC_FN(int, pthread_attr_setdetachstate, BionicAttr *a, int s) {
    a->flags = s ? (a->flags | 1) : (a->flags & ~1u);
    return 0;
}
BIONIC_FN(int, pthread_attr_setstacksize, BionicAttr *a, size_t s) { a->stack_size = s; return 0; }
BIONIC_FN(int, pthread_attr_setschedparam, BionicAttr *a, const int *p) { a->sched_priority = *p; return 0; }
BIONIC_FN(int, pthread_attr_getstack, const BionicAttr *a, void **base, size_t *size) {
    *base = a->stack_base;
    *size = a->stack_size;
    return 0;
}
BIONIC_FN(int, pthread_getattr_np, ThreadRecord *t, BionicAttr *a) {
    bionic_pthread_attr_init(a);
    if (t == CurrentThreadRecord())
        (void)t;
    while (!t->stackKnown.load())
        WaitOnU32(&t->stackKnown, 0, 50);
    a->stack_base = (void *)t->stackLow;
    a->stack_size = t->stackHigh - t->stackLow;
    a->flags = t->detached ? 1 : 0;
    return 0;
}

BIONIC_FN(int, pthread_create, ThreadRecord **out, const BionicAttr *attr, SYSV void *(*start)(void *), void *arg) {
    size_t stack = attr && attr->stack_size ? attr->stack_size : kDefaultStack;
    auto *rec = new ThreadRecord;
    rec->start = start;
    rec->arg = arg;
    rec->stackSize = stack;
    rec->detached = attr && (attr->flags & 1);
#ifdef _WIN32
    DWORD tid = 0;
    rec->handle = CreateThread(nullptr, stack, ThreadTrampoline, rec, CREATE_SUSPENDED, &tid);
    rec->tid = tid;
    if (!rec->handle) {
        delete rec;
        return 11;
    }
    *out = rec;
    ResumeThread(rec->handle);
#else
    *out = rec;
    if (!SpawnThread(rec, stack)) {
        delete rec;
        return 11;
    }
#endif
    return 0;
}
BIONIC_FN(int, pthread_join, ThreadRecord *t, void **ret) {
#ifdef _WIN32
    WaitForSingleObject(t->handle, INFINITE);
#else
    pthread_join(t->handle, nullptr);
#endif
    if (ret)
        *ret = t->result;
#ifdef _WIN32
    CloseHandle(t->handle);
#endif
    delete t;
    return 0;
}
BIONIC_FN(int, pthread_detach, ThreadRecord *t) {
#ifndef _WIN32
    if (t->handle && !t->detached.exchange(true))
        pthread_detach(t->handle);
#endif
    t->detached = true;
    return 0;
}
BIONIC_FN(ThreadRecord *, pthread_self) { return CurrentThreadRecord(); }
BIONIC_FN(int, pthread_equal, ThreadRecord *a, ThreadRecord *b) { return a == b; }
BIONIC_FN(void, pthread_exit, void *ret) {
    ThreadRecord *rec = CurrentThreadRecord();
    rec->result = ret;
    RunThreadExit(rec);
#ifdef _WIN32
    ExitThread(0);
#else
    if (rec->detached)
        delete rec;
    pthread_exit(nullptr);
#endif
}
BIONIC_FN(int, pthread_setname_np, ThreadRecord *t, const char *name) {
#ifdef _WIN32
    std::wstring w(name, name + strlen(name));
    SetThreadDescription(t->handle ? t->handle : GetCurrentThread(), w.c_str());
#elif defined(__linux__)
    if (t == tCurrent && name)
        pthread_setname_np(pthread_self(), name);
#else
    if (t == tCurrent && name)
        pthread_setname_np(name);
#endif
    return 0;
}
BIONIC_FN(int, pthread_getschedparam, ThreadRecord *, int *policy, int *param) {
    *policy = 0;
    *param = 0;
    return 0;
}
BIONIC_FN(int, pthread_setschedparam, ThreadRecord *, int, const int *) { return 0; }
BIONIC_FN(int, pthread_sigmask, int, const void *, void *) { return 0; }

BIONIC_FN(int, pthread_key_create, uint32_t *key, SYSV void (*dtor)(void *)) {
    for (int k = 0; k < kMaxKeys; k++) {
        bool expected = false;
        if (sKeys[k].used.compare_exchange_strong(expected, true)) {
            sKeys[k].dtor = dtor;
            *key = (uint32_t)k;
            return 0;
        }
    }
    return 11;
}
BIONIC_FN(int, pthread_key_delete, uint32_t key) {
    if (key < kMaxKeys)
        sKeys[key].used = false;
    return 0;
}
BIONIC_FN(void *, pthread_getspecific, uint32_t key) {
    return key < kMaxKeys ? CurrentThreadRecord()->keys[key] : nullptr;
}
BIONIC_FN(int, pthread_setspecific, uint32_t key, const void *v) {
    if (key >= kMaxKeys)
        return 22;
    CurrentThreadRecord()->keys[key] = (void *)v;
    return 0;
}
BIONIC_FN(int, __cxa_thread_atexit_impl, SYSV void (*dtor)(void *), void *obj, void *) {
    CurrentThreadRecord()->threadAtExit.emplace_back(dtor, obj);
    return 0;
}

BIONIC_FN(int, pthread_once, std::atomic<int> *once, SYSV void (*fn)()) {
    int state = once->load(std::memory_order_acquire);
    if (state == 2)
        return 0;
    int expected = 0;
    if (once->compare_exchange_strong(expected, 1)) {
        fn();
        once->store(2, std::memory_order_release);
        WakeAllU32(once);
        return 0;
    }
    while ((state = once->load(std::memory_order_acquire)) != 2)
        WaitOnU32(once, (uint32_t)state, kWaitForever);
    return 0;
}

BIONIC_FN(int, pthread_mutexattr_init, uint32_t *a) { *a = 0; return 0; }
BIONIC_FN(int, pthread_mutexattr_destroy, uint32_t *) { return 0; }
BIONIC_FN(int, pthread_mutexattr_settype, uint32_t *a, int type) { *a = (uint32_t)type & 3; return 0; }
BIONIC_FN(int, pthread_mutex_init, Mutex *m, const uint32_t *attr) {
    memset(m, 0, sizeof(*m));
    m->init = (attr ? (*attr & 3) : 0) << 14;
    return 0;
}
BIONIC_FN(int, pthread_mutex_destroy, Mutex *) { return 0; }
BIONIC_FN(int, pthread_mutex_lock, Mutex *m) { return MutexLock(m); }
BIONIC_FN(int, pthread_mutex_unlock, Mutex *m) { return MutexUnlock(m); }
BIONIC_FN(int, pthread_mutex_trylock, Mutex *m) {
    uint32_t me = HostThreadId();
    if (MutexType(m) == kMutexRecursive && m->owner == me) {
        m->count++;
        return 0;
    }
    if (!TryLockExclusive(&m->lock))
        return 16;
    m->owner = me;
    m->count = 1;
    return 0;
}

BIONIC_FN(int, pthread_condattr_init, int32_t *a) { *a = 0; return 0; }
BIONIC_FN(int, pthread_condattr_destroy, int32_t *) { return 0; }
BIONIC_FN(int, pthread_condattr_setclock, int32_t *a, int clock) { *a = clock; return 0; }
BIONIC_FN(int, pthread_cond_init, Cond *c, const int32_t *attr) {
    memset((void *)c, 0, sizeof(*c));
    c->clock = attr ? *attr : 0;
    return 0;
}
BIONIC_FN(int, pthread_cond_destroy, Cond *) { return 0; }
BIONIC_FN(int, pthread_cond_signal, Cond *c) {
    c->seq.fetch_add(1);
    WakeOneU32(&c->seq);
    return 0;
}
BIONIC_FN(int, pthread_cond_broadcast, Cond *c) {
    c->seq.fetch_add(1);
    WakeAllU32(&c->seq);
    return 0;
}
BIONIC_FN(int, pthread_cond_timedwait, Cond *c, Mutex *m, const long long *abstime) {
    uint32_t seen = c->seq.load();
    uint32_t savedCount = m->count;
    m->count = 1;
    MutexUnlock(m);
    bool ok = WaitOnU32(&c->seq, seen, AbsTimeoutMs(abstime, c->clock));
    MutexLock(m);
    m->count = savedCount;
    return ok || c->seq.load() != seen ? 0 : 110;
}
BIONIC_FN(int, pthread_cond_wait, Cond *c, Mutex *m) { return bionic_pthread_cond_timedwait(c, m, nullptr); }

BIONIC_FN(int, pthread_rwlock_init, RwLock *l, const void *) {
    memset((void *)l, 0, sizeof(*l));
    return 0;
}
BIONIC_FN(int, pthread_rwlock_destroy, RwLock *) { return 0; }
BIONIC_FN(int, pthread_rwlock_rdlock, RwLock *l) { LockShared(&l->lock); return 0; }
BIONIC_FN(int, pthread_rwlock_wrlock, RwLock *l) {
    LockExclusive(&l->lock);
    l->writerTid = (int32_t)HostThreadId();
    return 0;
}
BIONIC_FN(int, pthread_rwlock_unlock, RwLock *l) {
    if (l->writerTid == (int32_t)HostThreadId()) {
        l->writerTid = 0;
        UnlockExclusive(&l->lock);
    } else
        UnlockShared(&l->lock);
    return 0;
}

struct Semaphore {
    std::atomic<int32_t> count;
    char reserved[28];
};
BIONIC_FN(int, sem_init, Semaphore *s, int, unsigned v) { s->count = (int32_t)v; return 0; }
BIONIC_FN(int, sem_destroy, Semaphore *) { return 0; }
BIONIC_FN(int, sem_post, Semaphore *s) {
    s->count.fetch_add(1);
    WakeOneU32(&s->count);
    return 0;
}
BIONIC_FN(int, sem_wait, Semaphore *s) {
    for (;;) {
        int32_t v = s->count.load();
        if (v > 0 && s->count.compare_exchange_weak(v, v - 1))
            return 0;
        if (v <= 0)
            WaitOnU32(&s->count, (uint32_t)v, kWaitForever);
    }
}
