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
// File: Fd.cpp
// Started by: Hattozo
// Started on: 12/2/2026
// Description: Virtual file descriptors and the readiness machinery behind
//              poll, select, epoll, timerfd and ALooper. Waits block on an
//              activity counter; sockets and armed timers have no wakeup
//              source of their own, so waits involving them run in short
//              slices.
#include "Bionic.h"
#include "Fd.h"

#include "../Platform.h"

#ifdef _WIN32
#include <winsock2.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <cstring>
#include <set>
#include <vector>

extern "C" SYSV int bionic_clock_gettime(int, void *);

namespace NoobWarrior::Android {

namespace {

constexpr int kFirstVirtualFd = 512;
constexpr uint32_t kSliceMs = 2;

std::mutex sMutex;
std::map<int, VirtualFile> sTable;
std::atomic<uint32_t> sSeq{0};
std::atomic<int> sSlicedSources{0};

bool NeedsSlicing(const VirtualFile &vf) { return vf.sock != kNoSocket || vf.timer || vf.epoll; }

uint64_t TimerExpirations(TimerFd &t, bool consume) {
    std::lock_guard lock(t.m);
    if (!t.nextNs)
        return 0;
    uint64_t now = MonotonicNs(t.clock);
    if (now < t.nextNs)
        return 0;
    uint64_t count = 1;
    if (t.intervalNs) {
        count += (now - t.nextNs) / t.intervalNs;
        if (consume)
            t.nextNs += count * t.intervalNs;
    } else if (consume)
        t.nextNs = 0;
    return count;
}

}

uint64_t MonotonicNs(int clock) {
    struct {
        long long s, ns;
    } ts;
    bionic_clock_gettime(clock, &ts);
    return (uint64_t)ts.s * 1000000000ull + (uint64_t)ts.ns;
}

void NotifyFdActivity() {
    sSeq.fetch_add(1);
    WakeAllU32(&sSeq);
}

uint32_t FdActivitySeq() { return sSeq.load(); }

void WaitFdActivity(uint32_t seen, unsigned long ms) {
    if (sSlicedSources.load() > 0)
        ms = std::min<unsigned long>(ms, kSliceMs);
    WaitOnU32(&sSeq, seen, (uint32_t)std::min<unsigned long>(ms, kWaitForever));
}

int AddVirtual(VirtualFile vf) {
    std::lock_guard lock(sMutex);
    int fd = kFirstVirtualFd;
    for (auto &[k, v] : sTable) {
        if (k != fd)
            break;
        fd++;
    }
    if (NeedsSlicing(vf))
        sSlicedSources++;
    sTable.emplace(fd, std::move(vf));
    return fd;
}

bool LookupVirtual(int fd, VirtualFile *out) {
    std::lock_guard lock(sMutex);
    auto it = sTable.find(fd);
    if (it == sTable.end())
        return false;
    *out = it->second;
    return true;
}

uint64_t SocketOf(int fd) {
    VirtualFile vf;
    return LookupVirtual(fd, &vf) ? vf.sock : kNoSocket;
}

bool CloseVirtual(int fd) {
    VirtualFile vf;
    {
        std::lock_guard lock(sMutex);
        auto it = sTable.find(fd);
        if (it == sTable.end())
            return false;
        vf = std::move(it->second);
        sTable.erase(it);
        if (NeedsSlicing(vf))
            sSlicedSources--;
    }
    if (vf.sock != kNoSocket)
#ifdef _WIN32
        closesocket((SOCKET)vf.sock);
#else
        ::close((int)vf.sock);
#endif
    NotifyFdActivity();
    return true;
}

bool VirtualNonblock(int fd) {
    VirtualFile vf;
    return LookupVirtual(fd, &vf) && vf.nonblock;
}

void SetVirtualNonblock(int fd, bool nonblock) {
    uint64_t sock = kNoSocket;
    {
        std::lock_guard lock(sMutex);
        auto it = sTable.find(fd);
        if (it == sTable.end())
            return;
        it->second.nonblock = nonblock;
        sock = it->second.sock;
    }
    if (sock != kNoSocket) {
#ifdef _WIN32
        u_long mode = nonblock ? 1 : 0;
        ioctlsocket((SOCKET)sock, FIONBIO, &mode);
#else
        int mode = nonblock ? 1 : 0;
        ioctl((int)sock, FIONBIO, &mode);
#endif
    }
}

short FdReadiness(int fd, short wanted) {
    VirtualFile vf;
    if (!LookupVirtual(fd, &vf))
        return fd >= 0 ? (short)(wanted & (kPollIn | kPollOut)) : kPollErr;
    if (vf.sock != kNoSocket) {
#ifdef _WIN32
        WSAPOLLFD p{(SOCKET)vf.sock, (SHORT)((wanted & kPollIn ? POLLRDNORM : 0) | (wanted & kPollOut ? POLLWRNORM : 0)), 0};
        if (WSAPoll(&p, 1, 0) <= 0)
            return 0;
#else
        pollfd p{(int)vf.sock, (short)((wanted & kPollIn ? POLLRDNORM : 0) | (wanted & kPollOut ? POLLWRNORM : 0)), 0};
        if (::poll(&p, 1, 0) <= 0)
            return 0;
#endif
        short r = 0;
        if (p.revents & (POLLRDNORM | POLLRDBAND)) r |= kPollIn;
        if (p.revents & POLLWRNORM) r |= kPollOut;
        if (p.revents & POLLERR) r |= kPollErr;
        if (p.revents & POLLHUP) r |= kPollHup | kPollIn;
        return r;
    }
    if (vf.timer)
        return TimerExpirations(*vf.timer, false) ? (short)(wanted & kPollIn) : 0;
    if (vf.epoll) {
        std::vector<int> fds;
        {
            std::lock_guard lock(vf.epoll->m);
            for (auto &[k, v] : vf.epoll->interest)
                fds.push_back(k);
        }
        for (int k : fds)
            if (FdReadiness(k, kPollIn | kPollOut) & (kPollIn | kPollErr | kPollHup))
                return (short)(wanted & kPollIn);
        return 0;
    }
    if (vf.chan) {
        if (vf.writeEnd)
            return (short)(wanted & kPollOut);
        std::lock_guard lock(vf.chan->m);
        bool readable = vf.chan->isEvent ? vf.chan->counter > 0 : !vf.chan->q.empty();
        return (short)((readable ? kPollIn : 0) | (vf.chan->isEvent ? kPollOut : 0)) & (short)wanted;
    }
    return (short)(wanted & (kPollIn | kPollOut));
}

bool FdReadable(int fd) { return FdReadiness(fd, kPollIn) & (kPollIn | kPollHup | kPollErr); }

bool ReadVirtual(int fd, void *buf, size_t n, long long *result) {
    VirtualFile vf;
    if (!LookupVirtual(fd, &vf))
        return false;
    if (vf.sock != kNoSocket) {
#ifdef _WIN32
        int r = recv((SOCKET)vf.sock, (char *)buf, (int)n, 0);
        if (r < 0)
            SetErrno(LinuxErrnoFromWsa(WSAGetLastError()));
#else
        long long r = ::recv((int)vf.sock, buf, n, 0);
        if (r < 0)
            SetErrno(LinuxErrnoFromWsa(errno));
#endif
        *result = r;
        return true;
    }
    if (vf.random) {
        FillRandom(buf, n);
        *result = (long long)n;
        return true;
    }
    if (vf.timer) {
        for (;;) {
            uint32_t seen = sSeq.load();
            if (uint64_t c = TimerExpirations(*vf.timer, true)) {
                memcpy(buf, &c, 8);
                *result = 8;
                return true;
            }
            if (vf.nonblock) {
                SetErrno(11);
                *result = -1;
                return true;
            }
            WaitFdActivity(seen, kSliceMs);
        }
    }
    if (vf.chan) {
        Channel &c = *vf.chan;
        for (;;) {
            uint32_t seen = sSeq.load();
            {
                std::lock_guard lock(c.m);
                if (c.isEvent && c.counter > 0 && n >= 8) {
                    memcpy(buf, &c.counter, 8);
                    c.counter = 0;
                    *result = 8;
                    return true;
                }
                if (!c.isEvent && !c.q.empty()) {
                    size_t k = std::min(n, c.q.size());
                    std::copy_n(c.q.begin(), k, (uint8_t *)buf);
                    c.q.erase(c.q.begin(), c.q.begin() + (long long)k);
                    *result = (long long)k;
                    return true;
                }
            }
            if (vf.nonblock) {
                SetErrno(11);
                *result = -1;
                return true;
            }
            WaitOnU32(&sSeq, seen, kWaitForever);
        }
    }
    std::lock_guard lock(sMutex);
    VirtualFile &live = sTable[fd];
    size_t c = std::min(n, live.data.size() - std::min(live.pos, live.data.size()));
    memcpy(buf, live.data.data() + live.pos, c);
    live.pos += c;
    *result = (long long)c;
    return true;
}

bool PreadVirtual(int fd, void *buf, size_t n, long long offset, long long *result) {
    VirtualFile vf;
    if (!LookupVirtual(fd, &vf))
        return false;
    if (vf.sock != kNoSocket || vf.chan || vf.timer || vf.epoll) {
        SetErrno(29);
        *result = -1;
        return true;
    }
    std::string data = vf.data;
    if (!vf.syntheticPath.empty())
        SyntheticFileContents(vf.syntheticPath.c_str(), &data);
    size_t off = std::min((size_t)offset, data.size());
    size_t c = std::min(n, data.size() - off);
    memcpy(buf, data.data() + off, c);
    *result = (long long)c;
    return true;
}

bool WriteVirtual(int fd, const void *buf, size_t n, long long *result) {
    VirtualFile vf;
    if (!LookupVirtual(fd, &vf))
        return false;
    if (vf.sock != kNoSocket) {
#ifdef _WIN32
        int r = send((SOCKET)vf.sock, (const char *)buf, (int)n, 0);
        if (r < 0)
            SetErrno(LinuxErrnoFromWsa(WSAGetLastError()));
#else
        long long r = ::send((int)vf.sock, buf, n, 0);
        if (r < 0)
            SetErrno(LinuxErrnoFromWsa(errno));
#endif
        *result = r;
        return true;
    }
    if (vf.chan) {
        {
            std::lock_guard lock(vf.chan->m);
            if (vf.chan->isEvent) {
                uint64_t v = 0;
                memcpy(&v, buf, std::min<size_t>(n, 8));
                vf.chan->counter += v;
            } else
                vf.chan->q.insert(vf.chan->q.end(), (const uint8_t *)buf, (const uint8_t *)buf + n);
        }
        NotifyFdActivity();
        *result = (long long)n;
        return true;
    }
    SetErrno(9);
    *result = -1;
    return true;
}

}

using namespace NoobWarrior::Android;

namespace {

struct BionicPollFd {
    int fd;
    short events, revents;
};

struct BionicTimespec {
    long long sec, nsec;
};

struct BionicItimerspec {
    BionicTimespec interval, value;
};

#if defined(__x86_64__)
#pragma pack(push, 1)
struct BionicEpollEvent {
    uint32_t events;
    uint64_t data;
};
#pragma pack(pop)
static_assert(sizeof(BionicEpollEvent) == 12);
#else
struct BionicEpollEvent {
    uint32_t events;
    uint64_t data;
};
static_assert(sizeof(BionicEpollEvent) == 16);
#endif

template <typename Ready> int WaitUntil(int timeoutMs, Ready ready) {
    uint64_t deadline = timeoutMs < 0 ? ~0ull : TickMs() + (uint64_t)timeoutMs;
    for (;;) {
        uint32_t seen = FdActivitySeq();
        if (int n = ready())
            return n;
        if (timeoutMs == 0)
            return 0;
        uint64_t now = TickMs();
        if (now >= deadline)
            return 0;
        WaitFdActivity(seen, deadline == ~0ull ? kWaitForever : (uint32_t)(deadline - now));
    }
}

}

BIONIC_FN(int, pipe, int *fds) {
    auto chan = std::make_shared<Channel>();
    VirtualFile r, w;
    r.chan = w.chan = chan;
    w.writeEnd = true;
    fds[0] = AddVirtual(r);
    fds[1] = AddVirtual(w);
    return 0;
}

BIONIC_FN(int, eventfd, unsigned initval, int flags) {
    VirtualFile vf;
    vf.chan = std::make_shared<Channel>();
    vf.chan->isEvent = true;
    vf.chan->counter = initval;
    vf.nonblock = (flags & 04000) != 0;
    return AddVirtual(vf);
}

BIONIC_FN(int, poll, BionicPollFd *fds, unsigned long long n, int timeoutMs) {
    return WaitUntil(timeoutMs, [&] {
        int ready = 0;
        for (unsigned long long i = 0; i < n; i++) {
            fds[i].revents = fds[i].fd < 0 ? 0 : FdReadiness(fds[i].fd, fds[i].events);
            if (fds[i].revents)
                ready++;
        }
        return ready;
    });
}

BIONIC_FN(int, timerfd_create, int clock, int flags) {
    VirtualFile vf;
    vf.timer = std::make_shared<TimerFd>();
    vf.timer->clock = clock;
    vf.nonblock = (flags & 04000) != 0;
    return AddVirtual(vf);
}

BIONIC_FN(int, timerfd_settime, int fd, int flags, const BionicItimerspec *nv, BionicItimerspec *old) {
    VirtualFile vf;
    if (!LookupVirtual(fd, &vf) || !vf.timer) {
        SetErrno(22);
        return -1;
    }
    TimerFd &t = *vf.timer;
    {
        std::lock_guard lock(t.m);
        if (old)
            memset(old, 0, sizeof(*old));
        uint64_t value = (uint64_t)nv->value.sec * 1000000000ull + (uint64_t)nv->value.nsec;
        t.intervalNs = (uint64_t)nv->interval.sec * 1000000000ull + (uint64_t)nv->interval.nsec;
        if (!value)
            t.nextNs = 0;
        else
            t.nextNs = (flags & 1) ? value : MonotonicNs(t.clock) + value;
    }
    NotifyFdActivity();
    return 0;
}

BIONIC_FN(int, epoll_create1, int) {
    VirtualFile vf;
    vf.epoll = std::make_shared<EpollSet>();
    return AddVirtual(vf);
}
BIONIC_FN(int, epoll_create, int) { return bionic_epoll_create1(0); }

BIONIC_FN(int, epoll_ctl, int epfd, int op, int fd, const BionicEpollEvent *ev) {
    VirtualFile vf;
    if (!LookupVirtual(epfd, &vf) || !vf.epoll) {
        SetErrno(9);
        return -1;
    }
    {
        std::lock_guard lock(vf.epoll->m);
        if (op == 2)
            vf.epoll->interest.erase(fd);
        else
            vf.epoll->interest[fd] = {ev->events, ev->data};
    }
    NotifyFdActivity();
    return 0;
}

BIONIC_FN(int, epoll_wait, int epfd, BionicEpollEvent *out, int max, int timeoutMs) {
    VirtualFile vf;
    if (!LookupVirtual(epfd, &vf) || !vf.epoll) {
        SetErrno(9);
        return -1;
    }
    return WaitUntil(timeoutMs, [&] {
        std::vector<std::pair<int, std::pair<uint32_t, uint64_t>>> items;
        {
            std::lock_guard lock(vf.epoll->m);
            items.assign(vf.epoll->interest.begin(), vf.epoll->interest.end());
        }
        int n = 0;
        for (auto &[fd, interest] : items) {
            if (n >= max)
                break;
            short r = FdReadiness(fd, (short)(interest.first & 0xffff));
            if (r) {
                out[n].events = (uint32_t)(uint16_t)r;
                out[n].data = interest.second;
                n++;
            }
        }
        return n;
    });
}

BIONIC_FN(void, __FD_SET_chk, int fd, uint64_t *set, size_t) { set[fd / 64] |= 1ull << (fd % 64); }
BIONIC_FN(void, __FD_CLR_chk, int fd, uint64_t *set, size_t) { set[fd / 64] &= ~(1ull << (fd % 64)); }
BIONIC_FN(int, __FD_ISSET_chk, int fd, const uint64_t *set, size_t) { return (set[fd / 64] >> (fd % 64)) & 1; }

BIONIC_FN(int, select, int nfds, uint64_t *rd, uint64_t *wr, uint64_t *ex, const long long *tv) {
    int timeoutMs = tv ? (int)(tv[0] * 1000 + tv[1] / 1000) : -1;
    std::vector<BionicPollFd> fds;
    for (int fd = 0; fd < nfds; fd++) {
        short ev = 0;
        if (rd && ((rd[fd / 64] >> (fd % 64)) & 1)) ev |= kPollIn;
        if (wr && ((wr[fd / 64] >> (fd % 64)) & 1)) ev |= kPollOut;
        if (ev)
            fds.push_back({fd, ev, 0});
    }
    int r = bionic_poll(fds.data(), fds.size(), timeoutMs);
    size_t words = (size_t)(nfds + 63) / 64;
    if (rd) memset(rd, 0, words * 8);
    if (wr) memset(wr, 0, words * 8);
    if (ex) memset(ex, 0, words * 8);
    int count = 0;
    for (const BionicPollFd &p : fds) {
        if (rd && (p.revents & (kPollIn | kPollHup | kPollErr))) { rd[p.fd / 64] |= 1ull << (p.fd % 64); count++; }
        if (wr && (p.revents & kPollOut)) { wr[p.fd / 64] |= 1ull << (p.fd % 64); count++; }
    }
    return r < 0 ? r : count;
}
