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
// File: Patches.cpp
// Started by: Hattozo
// Started on: 12/2/2026
// Description: Pattern-located patches to libroblox.so. The engine allocates
//              only through its built-in mimalloc, but frees buffers that libc
//              functions such as vasprintf, realpath and getcwd hand back; on
//              Android those come from the same allocator, here they do not,
//              so mimalloc's free is routed to ours for host allocations.
#include "Patches.h"
#include "Bionic/Bionic.h"
#include "ElfImage.h"
#include "Runtime.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>

extern "C" SYSV void bionic_free(void *);

namespace NoobWarrior::Android {

namespace {

using FreeFn = SYSV void (*)(void *);
FreeFn sEngineFree = nullptr;

using VerifyFn = SYSV int (*)(void *, void *, const uint8_t *, size_t, int);
VerifyFn sOrigVerifyBytecode = nullptr;
// Our wire cannot carry Roblox.s scheme-1 signature; the NWS1 source rider is
// what noobWarrior trusts instead, so only those are let past.
bool CarriesSourceRider(const uint8_t *blob, size_t size) {
    return blob && size >= 8 && memcmp(blob + size - 4, "NWS1", 4) == 0;
}

SYSV int VerifyBytecodeHook(void *a, void *b, const uint8_t *blob, size_t size, int e) {
    int status = sOrigVerifyBytecode(a, b, blob, size, e);
    if (status != 0 && CarriesSourceRider(blob, size)) {
        static std::atomic<int> accepted {0};
        if (accepted.fetch_add(1) == 0)
            Log("[bytecode] accepting source-carrying server bytecode (status %d)", status);
        status = 0;
    }
    if (status != 0)
        Log("[bytecode] rejected %zu bytes of server bytecode (status %d)", size, status);
    return status;
}

SYSV void RoutedFree(void *p) {
    if (p && IsHostAllocation(p))
        bionic_free(p);
    else
        sEngineFree(p);
}

void *HookFunction(ElfImage &image, uintptr_t target, size_t stolen, void *replacement) {
    uint8_t *tramp = image.AllocateNearImage(stolen + 16);
    memcpy(tramp, (void *)target, stolen);
    int32_t back = (int32_t)((int64_t)(target + stolen) - (int64_t)(tramp + stolen + 5));
    tramp[stolen] = 0xe9;
    memcpy(tramp + stolen + 1, &back, 4);

    uint8_t *gate = image.AllocateNearImage(16);
    uint64_t dst = (uint64_t)replacement;
    gate[0] = 0x48; gate[1] = 0xb8; memcpy(gate + 2, &dst, 8);
    gate[10] = 0xff; gate[11] = 0xe0;

    DWORD old;
    VirtualProtect((void *)target, stolen, PAGE_EXECUTE_READWRITE, &old);
    auto *t = (uint8_t *)target;
    int32_t rel = (int32_t)((int64_t)gate - (int64_t)(target + 5));
    t[0] = 0xe9;
    memcpy(t + 1, &rel, 4);
    for (size_t i = 5; i < stolen; i++)
        t[i] = 0x90;
    VirtualProtect((void *)target, stolen, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void *)target, stolen);
    return tramp;
}

}

void ApplyRuntimePatches(ElfImage &image) {
    auto patchBytes = [&](const char *what, uintptr_t address, std::initializer_list<uint8_t> bytes) {
        auto *at = (uint8_t *)address;
        DWORD old;
        VirtualProtect(at, bytes.size(), PAGE_EXECUTE_READWRITE, &old);
        std::copy(bytes.begin(), bytes.end(), at);
        VirtualProtect(at, bytes.size(), old, &old);
        FlushInstructionCache(GetCurrentProcess(), at, bytes.size());
        Log("[patch] %s at libroblox.so+0x%llx", what, (unsigned long long)(address - image.Base()));
    };
    auto inputModeHits = image.FindPattern(
        "85 c0 75 ?? 80 bb ?? ?? 00 00 00 75 ?? 48 89 df e8 ?? ?? ?? ?? 84 c0 74 ?? 48 89 df be 02 00 00 00");
    if (inputModeHits.size() == 1)
        patchBytes("initial input mode defaults to keyboard and mouse", inputModeHits[0] + 11, {0xeb});
    else
        Log("[patch] initial input mode pattern matched %zu times; relying on the seeded session setting",
            inputModeHits.size());
    auto textHits = image.FindPattern("48 85 c0 74 ?? 41 80 be ?? ?? 00 00 00 74 ?? 0f 57 c0");
    auto caretHits = image.FindPattern("84 c0 74 ?? 41 80 be ?? ?? 00 00 00 75 ?? 31 c0 41 83 fc ff");
    if (textHits.size() == 1 && caretHits.size() == 1 &&
        *(const int32_t *)(textHits[0] + 8) == *(const int32_t *)(caretHits[0] + 7)) {
        patchBytes("focused TextBox keeps rendering its text", textHits[0] + 13, {0xeb});
        patchBytes("focused TextBox keeps its caret", caretHits[0] + 12, {0x90, 0x90});
    } else
        Log("[patch] TextBox native-edit checks not found (%zu/%zu matches); typed text shows only after Enter",
            textHits.size(), caretHits.size());
    auto freeHits = image.FindPattern("55 48 89 e5 41 56 53 48 89 fb 48 8b 05 ?? ?? ?? ?? 48 89 f9 48 c1 e9 1d 48 8b 04 c8");
    if (freeHits.size() == 1) {
        sEngineFree = (FreeFn)HookFunction(image, freeHits[0], 10, (void *)&RoutedFree);
        Log("[patch] mimalloc free at libroblox.so+0x%llx routes host allocations",
            (unsigned long long)(freeHits[0] - image.Base()));
    } else
        Log("[patch] mimalloc free pattern matched %zu times; not patched", freeHits.size());

    auto verifyHits = image.FindPattern(
        "55 48 89 e5 41 57 41 56 41 55 41 54 53 48 81 ec 48 05 00 00 44 89 85 ?? ?? ?? ?? 49 89 ce");
    if (verifyHits.size() == 1) {
        sOrigVerifyBytecode =
            (VerifyFn)HookFunction(image, verifyHits[0], 13, (void *)&VerifyBytecodeHook);
        Log("[patch] bytecode signature check at libroblox.so+0x%llx accepts noobWarrior source riders",
            (unsigned long long)(verifyHits[0] - image.Base()));
    } else
        Log("[patch] bytecode signature pattern matched %zu times; not patched", verifyHits.size());
}

}
