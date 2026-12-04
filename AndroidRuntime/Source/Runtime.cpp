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
// File: Runtime.cpp
// Started by: Hattozo
// Started on: 12/1/2026
// Description: Logging, the bionic symbol registry, errno and address
//              descriptions for the Android runtime.
#include "Runtime.h"
#include "Bionic/Bionic.h"
#include "ElfImage.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>

namespace NoobWarrior::Android {

namespace {

FILE *sLogFile = nullptr;
ElfImage *sImage = nullptr;
thread_local int tErrno = 0;

std::unordered_map<std::string, void *> &Registry() {
    static std::unordered_map<std::string, void *> r;
    return r;
}

std::timed_mutex sWriteMutex;
std::mutex sQueueMutex;
std::condition_variable sQueueCv;
std::deque<std::string> sQueue;

void WriteBatch(std::deque<std::string> &batch) {
    static const bool toStderr = [] {
        HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
        return h && h != INVALID_HANDLE_VALUE && GetFileType(h) != FILE_TYPE_CHAR;
    }();
    if (!sLogFile) {
        wchar_t path[MAX_PATH];
        GetModuleFileNameW(nullptr, path, MAX_PATH);
        std::wstring p = path;
        p = p.substr(0, p.find_last_of(L"\\/") + 1) + L"android-runtime.log";
        sLogFile = _wfopen(p.c_str(), L"w");
    }
    for (const std::string &line : batch) {
        if (toStderr)
            fprintf(stderr, "%s\n", line.c_str());
        if (sLogFile)
            fprintf(sLogFile, "%s\n", line.c_str());
    }
    if (toStderr)
        fflush(stderr);
    if (sLogFile)
        fflush(sLogFile);
    batch.clear();
}

void DrainLocked() {
    std::deque<std::string> batch;
    {
        std::lock_guard lock(sQueueMutex);
        batch.swap(sQueue);
    }
    WriteBatch(batch);
}

void WriterLoop() {
    for (;;) {
        {
            std::unique_lock lock(sQueueMutex);
            sQueueCv.wait(lock, [] { return !sQueue.empty(); });
        }
        std::lock_guard write(sWriteMutex);
        DrainLocked();
    }
}

void WriteLine(const char *fmt, va_list ap) {
    char buf[4096];
    vsnprintf(buf, sizeof(buf), fmt, ap);
    static std::once_flag started;
    std::call_once(started, [] { std::thread(WriterLoop).detach(); });
    {
        std::lock_guard lock(sQueueMutex);
        sQueue.emplace_back(buf);
    }
    sQueueCv.notify_one();
}

}

void Log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    WriteLine(fmt, ap);
    va_end(ap);
}

void Fatal(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    WriteLine(fmt, ap);
    va_end(ap);
    Log("fatal; terminating");
    FlushLog();
    TerminateProcess(GetCurrentProcess(), 3);
    __builtin_unreachable();
}

void FlushLog() {
    std::unique_lock write(sWriteMutex, std::defer_lock);
    if (write.try_lock_for(std::chrono::milliseconds(500)))
        DrainLocked();
}

void RegisterSymbol(const char *name, void *address) { Registry()[name] = address; }

void *FindRegisteredSymbol(const char *name) {
    auto &r = Registry();
    auto it = r.find(name);
    return it == r.end() ? nullptr : it->second;
}

int *ErrnoLocation() { return &tErrno; }
void SetErrno(int linuxErrno) { tErrno = linuxErrno; }

void SetLoadedImage(ElfImage *image) { sImage = image; }
ElfImage *LoadedImage() { return sImage; }
uintptr_t ImageBase() { return sImage ? sImage->Base() : 0; }
uintptr_t ImageEnd() { return sImage ? sImage->Base() + sImage->Size() : 0; }

std::string DescribeAddress(uintptr_t address) {
    char buf[512];
    if (sImage && address >= sImage->Base() && address < sImage->Base() + sImage->Size()) {
        uintptr_t off;
        std::string sym = sImage->NearestExport(address, &off);
        if (!sym.empty() && off < 0x100000)
            snprintf(buf, sizeof(buf), "libroblox.so+0x%llx (%s+0x%llx)",
                     (unsigned long long)(address - sImage->Base()), sym.c_str(), (unsigned long long)off);
        else
            snprintf(buf, sizeof(buf), "libroblox.so+0x%llx", (unsigned long long)(address - sImage->Base()));
        return buf;
    }
    HMODULE mod = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCWSTR)address, &mod)) {
        char name[MAX_PATH];
        GetModuleFileNameA(mod, name, MAX_PATH);
        const char *base = strrchr(name, '\\');
        snprintf(buf, sizeof(buf), "%s+0x%llx", base ? base + 1 : name,
                 (unsigned long long)(address - (uintptr_t)mod));
        return buf;
    }
    snprintf(buf, sizeof(buf), "0x%llx", (unsigned long long)address);
    return buf;
}

}

BIONIC_FN(int *, __errno) { return NoobWarrior::Android::ErrnoLocation(); }
