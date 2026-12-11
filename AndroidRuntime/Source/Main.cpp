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
// File: Main.cpp
// Started by: Hattozo
// Started on: 12/1/2026
// Description: Loads the Android client's libroblox.so on Windows or macOS, runs
//              its static initializers and JNI_OnLoad, and reports what it
//              touched.
#include "Bionic/Bionic.h"
#include "ElfImage.h"
#include "Jni.h"
#include "Runtime.h"
#include "Startup.h"
#include "Patches.h"
#include "Graphics/Gles.h"
#include "Platform.h"
#include "Window.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <timeapi.h>
#else
#include <pthread.h>
#include <signal.h>
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif
#include <sys/ucontext.h>
#include <unistd.h>
#endif

#include <cstring>
#include <string>

using namespace NoobWarrior::Android;

namespace NoobWarrior::Android {
long CurrentInitializerIndex();
}

namespace {

constexpr size_t kMainStack = 16 * 1024 * 1024;

ElfImage sImage;

#ifdef _WIN32
constexpr uint32_t kTebTlsSlots = 0x1480;

LONG CALLBACK CrashHandler(EXCEPTION_POINTERS *ep) {
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION &&
        code != EXCEPTION_PRIV_INSTRUCTION && code != EXCEPTION_INT_DIVIDE_BY_ZERO &&
        code != EXCEPTION_STACK_OVERFLOW && code != EXCEPTION_BREAKPOINT)
        return EXCEPTION_CONTINUE_SEARCH;
    uintptr_t rip = (uintptr_t)ep->ExceptionRecord->ExceptionAddress;
    Log("---- crash ----");
    Log("exception 0x%08lx at %s", code, DescribeAddress(rip).c_str());
    if (code == EXCEPTION_ACCESS_VIOLATION)
        Log("  %s address 0x%llx", ep->ExceptionRecord->ExceptionInformation[0] ? "writing" : "reading",
            (unsigned long long)ep->ExceptionRecord->ExceptionInformation[1]);
    if (code == EXCEPTION_ILLEGAL_INSTRUCTION && rip >= ImageBase() && rip < ImageEnd())
        Log("  this is a neutralized raw syscall site (eax=%llu)", (unsigned long long)ep->ContextRecord->Rax);
    if (long idx = CurrentInitializerIndex(); idx >= 0)
        Log("  inside static initializer #%ld", idx);
    CONTEXT *c = ep->ContextRecord;
    Log("  rax=%016llx rbx=%016llx rcx=%016llx rdx=%016llx", c->Rax, c->Rbx, c->Rcx, c->Rdx);
    Log("  rsi=%016llx rdi=%016llx rbp=%016llx rsp=%016llx", c->Rsi, c->Rdi, c->Rbp, c->Rsp);
    auto *stack = (const uintptr_t *)c->Rsp;
    int shown = 0;
    for (int i = 0; i < 512 && shown < 12; i++) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery(stack + i, &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT)
            break;
        uintptr_t v = stack[i];
        if (v >= ImageBase() && v < ImageEnd()) {
            Log("  stack[%d] %s", i, DescribeAddress(v).c_str());
            shown++;
        }
    }
    FlushLog();
    TerminateProcess(GetCurrentProcess(), 4);
    return EXCEPTION_CONTINUE_SEARCH;
}
#elif defined(__APPLE__)
void CrashHandler(int sig, siginfo_t *info, void *context) {
    auto *uc = (ucontext_t *)context;
    const auto &ss = uc->uc_mcontext->__ss;
    const uintptr_t pc = (uintptr_t)ss.__pc;
    Log("---- crash ----");
    Log("signal %d (code %d) at %s, fault address 0x%llx", sig, info->si_code, DescribeAddress(pc).c_str(),
        (unsigned long long)(uintptr_t)info->si_addr);
    Log("  lr %s", DescribeAddress((uintptr_t)ss.__lr).c_str());
    if (long idx = CurrentInitializerIndex(); idx >= 0)
        Log("  inside static initializer #%ld", idx);
    for (int i = 0; i < 29; i += 4)
        Log("  x%-2d=%016llx x%-2d=%016llx x%-2d=%016llx x%-2d=%016llx", i, ss.__x[i], i + 1,
            i + 1 < 29 ? ss.__x[i + 1] : 0, i + 2, i + 2 < 29 ? ss.__x[i + 2] : 0, i + 3, i + 3 < 29 ? ss.__x[i + 3] : 0);
    Log("  fp=%016llx sp=%016llx", ss.__fp, ss.__sp);
    pthread_t self = pthread_self();
    const uintptr_t high = (uintptr_t)pthread_get_stackaddr_np(self);
    const uintptr_t low = high - pthread_get_stacksize_np(self);
    uintptr_t fp = (uintptr_t)ss.__fp;
    for (int depth = 0; depth < 32 && fp >= low && fp + 16 <= high && !(fp & 7); depth++) {
        const uintptr_t ret = ((const uintptr_t *)fp)[1];
        Log("  frame %d %s", depth, DescribeAddress(ret).c_str());
        const uintptr_t next = ((const uintptr_t *)fp)[0];
        if (next <= fp)
            break;
        fp = next;
    }
    int shown = 0;
    for (uintptr_t at = (uintptr_t)ss.__sp & ~uintptr_t(7); at + 8 <= high && at < (uintptr_t)ss.__sp + 4096 && shown < 12;
         at += 8) {
        const uintptr_t v = *(const uintptr_t *)at;
        if (v >= ImageBase() && v < ImageEnd()) {
            Log("  stack[%d] %s", (int)((at - (uintptr_t)ss.__sp) / 8), DescribeAddress(v).c_str());
            shown++;
        }
    }
    FlushLog();
    _exit(4);
}

void InstallCrashHandler() {
    static uint8_t altStack[256 * 1024];
    stack_t ss{};
    ss.ss_sp = altStack;
    ss.ss_size = sizeof(altStack);
    sigaltstack(&ss, nullptr);
    struct sigaction sa{};
    sa.sa_sigaction = CrashHandler;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGTRAP, SIGFPE, SIGABRT})
        sigaction(sig, &sa, nullptr);
    signal(SIGPIPE, SIG_IGN);
}

uint64_t HostCacheType() {
    uint64_t line = 0;
    size_t size = sizeof(line);
    if (sysctlbyname("hw.cachelinesize", &line, &size, nullptr, 0) != 0 || line < 16)
        line = 64;
    const uint64_t words = (uint64_t)__builtin_ctzll(line / 4);
    return (1ull << 31) | (words << 24) | (words << 20) | (words << 16) | (3ull << 14) | words;
}

bool TsdSlotIsThreadPointer(pthread_key_t key) {
    static int probe;
    pthread_setspecific(key, &probe);
    uintptr_t base;
    asm volatile("mrs %0, tpidrro_el0" : "=r"(base));
    base &= ~uintptr_t(7);
    const bool ok = ((void **)base)[key] == &probe;
    pthread_setspecific(key, nullptr);
    return ok;
}
#endif

SYSV void *ElfMain(void *) {
    static char arg0[] = "app_process64";
    static char *argv[] = {arg0, nullptr};
    char **envp = *(char ***)FindRegisteredSymbol("environ");

    sImage.RunInitializers(1, argv, envp);
    Log("static initializers finished");

    using OnLoadFn = SYSV int32_t (*)(void *, void *);
    auto onLoad = (OnLoadFn)sImage.FindExport("JNI_OnLoad");
    if (!onLoad) {
        Log("JNI_OnLoad not exported");
        return nullptr;
    }
    void *vm = CreateJavaVm();
    RegisterPlatformJava(StartupOptions{});
    Log("calling JNI_OnLoad");
    int32_t version = onLoad(vm, nullptr);
    Log("JNI_OnLoad returned 0x%x", version);
    RunStartup(sImage, StartupOptions{});
#ifndef _WIN32
    Log("done");
    FlushLog();
    exit(0);
#endif
    return nullptr;
}

}

#ifdef _WIN32

int wmain(int argc, wchar_t **argv) {
    if (argc < 2) {
        fwprintf(stderr, L"usage: %ls <path to x86_64 libroblox.so> [android root dir]\n", argv[0]);
        return 1;
    }
    AddVectoredExceptionHandler(1, CrashHandler);
    timeBeginPeriod(1);

    std::wstring root = argc >= 3 ? std::wstring(argv[2]) : (ExecutableDir() / L"android-root").wstring();
    CreateDirectoryW(root.c_str(), nullptr);
    SetFilesystemRoot(root);

    DWORD cookieSlot = TlsAlloc(), selfSlot = TlsAlloc();
    if (cookieSlot >= 64 || selfSlot >= 64) {
        Log("TLS slots %lu/%lu are outside the TEB's inline slot array", cookieSlot, selfSlot);
        return 2;
    }
    InitThreadPointerSlots(cookieSlot, selfSlot);

    RegisterGlesThunks();
    ElfImage::Response r = sImage.Load(argv[1]);
    if (r != ElfImage::Response::Ok) {
        Log("failed to load image (response %d)", (int)r);
        return 2;
    }
    SetLoadedImage(&sImage);
    Log("loaded libroblox.so at 0x%llx, size 0x%zx, build id %s", (unsigned long long)sImage.Base(), sImage.Size(),
        sImage.BuildId().c_str());
    Log("%zu imports have no implementation yet (they log when called)", sImage.UnresolvedImportCount());
    for (size_t i = 0; i < sImage.UnresolvedImportCount(); i++)
        Log("  unresolved: %s", sImage.ImportName(i));

    ElfPatchStats stats;
    sImage.RewriteThreadPointerAccesses(kTebTlsSlots + cookieSlot * 8, kTebTlsSlots + selfSlot * 8, stats);
    sImage.NeutralizeSyscalls(stats);
    Log("rewrote %zu %%fs:0x28 and %zu %%fs:0x0 accesses to %%gs TEB slots; neutralized %zu raw syscalls",
        stats.fsCookieReads, stats.fsSelfReads, stats.syscalls);
    sImage.ApplyProtections();
    ApplyRuntimePatches(sImage);
    auto *rec = StartElfThread(&ElfMain, nullptr, kMainStack);
    WaitElfThread(rec);
    Log("done");
    return 0;
}
#else
extern "C" void NwSyscallGate();

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <path to libroblox.so> [android root dir]\n", argv[0]);
        return 1;
    }
#ifdef __APPLE__
    InstallCrashHandler();
#else
    signal(SIGPIPE, SIG_IGN);
#endif

    const std::filesystem::path root = argc >= 3 ? std::filesystem::path(argv[2]) : ExecutableDir() / "android-root";
    std::error_code ec;
    std::filesystem::create_directories(root, ec);
    SetFilesystemRoot(root);

    pthread_key_t threadKey;
#ifdef __APPLE__
    if (pthread_key_create(&threadKey, nullptr) != 0 || !TsdSlotIsThreadPointer(threadKey)) {
        Log("the thread pointer TSD slot cannot be read through tpidrro_el0");
        FlushLog();
        return 2;
    }
#else
    if (pthread_key_create(&threadKey, nullptr) != 0) return 2;
#endif
    InitThreadPointerSlots(threadKey, threadKey);

    RegisterGlesThunks();
    ElfImage::Response r = sImage.Load(argv[1]);
    if (r != ElfImage::Response::Ok) {
        Log("failed to load image (response %d)", (int)r);
        FlushLog();
        return 2;
    }
    SetLoadedImage(&sImage);
    Log("loaded libroblox.so at 0x%llx, size 0x%zx, build id %s", (unsigned long long)sImage.Base(), sImage.Size(),
        sImage.BuildId().c_str());
    Log("%zu imports have no implementation yet (they log when called)", sImage.UnresolvedImportCount());
    for (size_t i = 0; i < sImage.UnresolvedImportCount(); i++)
        Log("  unresolved: %s", sImage.ImportName(i));

#ifdef __APPLE__
    ElfPatchStats stats;
    sImage.RewriteThreadPointerReads((uint32_t)threadKey, stats);
    sImage.RouteSyscalls((void *)&NwSyscallGate, stats);
    sImage.RewriteCacheTypeReads(HostCacheType(), stats);
    Log("rewrote %zu tpidr_el0 reads to TSD slot %u and %zu ctr_el0 reads; routed %zu raw syscalls",
        stats.threadPointerReads, (unsigned)threadKey, stats.cacheTypeReads, stats.syscalls);
#endif
    ApplyRuntimePatches(sImage);
    sImage.ApplyProtections();
    StartElfThread(&ElfMain, nullptr, kMainStack);
    RunHostMainLoop();
}
#endif
