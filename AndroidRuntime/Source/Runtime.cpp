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
#include "Platform.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#ifdef __APPLE__
#include <libkern/OSCacheControl.h>
#include <mach-o/dyld.h>
#endif
#include <sys/mman.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <chrono>
#include <condition_variable>
#include <cstring>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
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
#ifdef _WIN32
    static const bool toStderr = [] {
        HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
        return h && h != INVALID_HANDLE_VALUE && GetFileType(h) != FILE_TYPE_CHAR;
    }();
#else
    static const bool toStderr = true;
#endif
    if (!sLogFile) {
#ifdef _WIN32
        sLogFile = _wfopen((ExecutableDir() / L"android-runtime.log").c_str(), L"w");
#else
        sLogFile = fopen((ExecutableDir() / "android-runtime.log").c_str(), "w");
#endif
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
#ifdef _WIN32
    TerminateProcess(GetCurrentProcess(), 3);
#endif
    _exit(3);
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

std::filesystem::path ExecutableDir() {
#ifdef _WIN32
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    return std::filesystem::path(path).parent_path();
#elif defined(__linux__)
    return std::filesystem::read_symlink("/proc/self/exe").parent_path();
#else
    char path[4096];
    uint32_t size = sizeof(path);
    if (_NSGetExecutablePath(path, &size) != 0)
        return std::filesystem::current_path();
    std::error_code ec;
    std::filesystem::path p = std::filesystem::canonical(path, ec);
    return (ec ? std::filesystem::path(path) : p).parent_path();
#endif
}

void WriteJumpStub(uint8_t *p, uint64_t firstArgument, const void *handler) {
    const uint64_t target = (uint64_t)handler;
#if defined(__x86_64__)
    p[0] = 0x48; p[1] = 0xbf; memcpy(p + 2, &firstArgument, 8);
    p[10] = 0x48; p[11] = 0xb8; memcpy(p + 12, &target, 8);
    p[20] = 0xff; p[21] = 0xe0;
#elif defined(__aarch64__)
    if (firstArgument > 0xffff)
        Fatal("jump stub argument %llu does not fit", (unsigned long long)firstArgument);
    const uint32_t code[4] = {0xd2800000u | (uint32_t)(firstArgument << 5), 0x58000070u, 0xd61f0200u, 0xd503201fu};
    memcpy(p, code, sizeof(code));
    memcpy(p + 16, &target, 8);
#endif
}

uint8_t *AllocateCodePages(size_t size) {
#ifdef _WIN32
    return (uint8_t *)VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
#else
    void *p = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (p == MAP_FAILED)
        Fatal("could not allocate %zu bytes for code", size);
    return (uint8_t *)p;
#endif
}

void SealCodePages(uint8_t *pages, size_t size) {
#ifdef _WIN32
    FlushInstructionCache(GetCurrentProcess(), pages, size);
#else
    if (mprotect(pages, size, PROT_READ | PROT_EXEC) != 0)
        Fatal("could not make generated code executable (errno %d)", errno);
#ifdef __APPLE__
    sys_icache_invalidate(pages, size);
#endif
#endif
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
#ifdef _WIN32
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
#else
    Dl_info info;
    if (dladdr((const void *)address, &info) && info.dli_fname) {
        const char *base = strrchr(info.dli_fname, '/');
        if (info.dli_sname && info.dli_saddr)
            snprintf(buf, sizeof(buf), "%s+0x%llx (%s+0x%llx)", base ? base + 1 : info.dli_fname,
                     (unsigned long long)(address - (uintptr_t)info.dli_fbase), info.dli_sname,
                     (unsigned long long)(address - (uintptr_t)info.dli_saddr));
        else
            snprintf(buf, sizeof(buf), "%s+0x%llx", base ? base + 1 : info.dli_fname,
                     (unsigned long long)(address - (uintptr_t)info.dli_fbase));
        return buf;
    }
#endif
    snprintf(buf, sizeof(buf), "0x%llx", (unsigned long long)address);
    return buf;
}

}

BIONIC_FN(int *, __errno) { return NoobWarrior::Android::ErrnoLocation(); }
