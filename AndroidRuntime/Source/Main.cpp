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
// Description: Loads the Android client's libroblox.so on Windows, runs its
//              static initializers and JNI_OnLoad, and reports what it touched.
#include "Bionic/Bionic.h"
#include "ElfImage.h"
#include "Jni.h"
#include "Runtime.h"
#include "Startup.h"
#include "Patches.h"
#include "Graphics/Gles.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <timeapi.h>

#include <cstring>
#include <string>

using namespace NoobWarrior::Android;

namespace NoobWarrior::Android {
long CurrentInitializerIndex();
}

namespace {

constexpr uint32_t kTebTlsSlots = 0x1480;
constexpr size_t kMainStack = 16 * 1024 * 1024;

ElfImage sImage;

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
    return nullptr;
}

std::wstring ExeDir() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring p = path;
    return p.substr(0, p.find_last_of(L"\\/"));
}

}

int wmain(int argc, wchar_t **argv) {
    if (argc < 2) {
        fwprintf(stderr, L"usage: %ls <path to x86_64 libroblox.so> [android root dir]\n", argv[0]);
        return 1;
    }
    AddVectoredExceptionHandler(1, CrashHandler);
    timeBeginPeriod(1);

    std::wstring root = argc >= 3 ? argv[2] : ExeDir() + L"\\android-root";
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
