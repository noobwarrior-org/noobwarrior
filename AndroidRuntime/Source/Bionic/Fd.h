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
// File: Fd.h
// Started by: Hattozo
// Started on: 12/2/2026
// Description: The Linux file descriptor namespace for everything that is not a
//              plain host file: pipes, eventfds, timerfds, epoll sets, sockets
//              and synthetic /proc and /dev files.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>

namespace NoobWarrior::Android {

constexpr short kPollIn = 1, kPollOut = 4, kPollErr = 8, kPollHup = 16;
constexpr uint64_t kNoSocket = ~0ull;

struct Channel {
    std::mutex m;
    std::deque<uint8_t> q;
    bool isEvent = false;
    uint64_t counter = 0;
};

struct TimerFd {
    std::mutex m;
    int clock = 1;
    uint64_t nextNs = 0;
    uint64_t intervalNs = 0;
};

struct EpollSet {
    std::mutex m;
    std::map<int, std::pair<uint32_t, uint64_t>> interest;
};

struct VirtualFile {
    bool random = false;
    std::string data;
    size_t pos = 0;
    std::shared_ptr<Channel> chan;
    bool writeEnd = false;
    bool nonblock = false;
    std::shared_ptr<TimerFd> timer;
    std::shared_ptr<EpollSet> epoll;
    uint64_t sock = kNoSocket;
    std::string syntheticPath;
    int family = 0;
};

int AddVirtual(VirtualFile vf);
bool LookupVirtual(int fd, VirtualFile *out);
bool CloseVirtual(int fd);
bool ReadVirtual(int fd, void *buf, size_t n, long long *result);
bool PreadVirtual(int fd, void *buf, size_t n, long long offset, long long *result);
bool WriteVirtual(int fd, const void *buf, size_t n, long long *result);
bool VirtualNonblock(int fd);
void SetVirtualNonblock(int fd, bool nonblock);
uint64_t SocketOf(int fd);

void NotifyFdActivity();
short FdReadiness(int fd, short wanted);
uint64_t MonotonicNs(int clock);

int LinuxErrnoFromWsa(int wsa);

}
