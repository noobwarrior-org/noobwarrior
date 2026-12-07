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

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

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

#if defined(__x86_64__)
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

    uint8_t jump[32];
    int32_t rel = (int32_t)((int64_t)gate - (int64_t)(target + 5));
    jump[0] = 0xe9;
    memcpy(jump + 1, &rel, 4);
    for (size_t i = 5; i < stolen; i++)
        jump[i] = 0x90;
    image.WriteCode(target, jump, stolen);
    return tramp;
}
#elif defined(__aarch64__)
uint32_t Branch(uintptr_t from, uintptr_t to) {
    return 0x14000000u | ((uint32_t)(((int64_t)to - (int64_t)from) >> 2) & 0x03ffffffu);
}

bool PcRelative(uint32_t insn) {
    return (insn & 0x1f000000u) == 0x10000000u || (insn & 0x7c000000u) == 0x14000000u ||
           (insn & 0xff000010u) == 0x54000000u || (insn & 0x7e000000u) == 0x34000000u ||
           (insn & 0x7e000000u) == 0x36000000u || (insn & 0x3b000000u) == 0x18000000u;
}

void *HookFunction(ElfImage &image, uintptr_t target, size_t stolen, void *replacement) {
    auto *code = (const uint32_t *)target;
    const size_t count = stolen / 4;
    for (size_t i = 0; i < count; i++)
        if (PcRelative(code[i]))
            Fatal("cannot relocate the pc-relative instruction at libroblox.so+0x%llx",
                  (unsigned long long)(target + i * 4 - image.Base()));
    auto *tramp = (uint32_t *)image.AllocateNearImage(stolen + 4);
    memcpy(tramp, code, stolen);
    tramp[count] = Branch((uintptr_t)&tramp[count], target + stolen);

    auto *gate = (uint32_t *)image.AllocateNearImage(16);
    gate[0] = 0x58000050u;
    gate[1] = 0xd61f0200u;
    memcpy(&gate[2], &replacement, 8);

    const uint32_t jump = Branch(target, (uintptr_t)gate);
    image.WriteCode(target, &jump, 4);
    for (size_t i = 1; i < count; i++) {
        const uint32_t nop = 0xd503201fu;
        image.WriteCode(target + i * 4, &nop, 4);
    }
    return tramp;
}
#endif

}

void ApplyRuntimePatches(ElfImage &image) {
    auto patchBytes = [&](const char *what, uintptr_t address, std::initializer_list<uint8_t> bytes) {
        image.WriteCode(address, bytes.begin(), bytes.size());
        Log("[patch] %s at libroblox.so+0x%llx", what, (unsigned long long)(address - image.Base()));
    };
#if defined(__x86_64__)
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
#elif defined(__aarch64__)
    auto patchInsn = [&](const char *what, uintptr_t address, uint32_t insn) {
        image.WriteCode(address, &insn, 4);
        Log("[patch] %s at libroblox.so+0x%llx", what, (unsigned long long)(address - image.Base()));
    };
    auto insnAt = [](uintptr_t address) { return *(const uint32_t *)address; };
    auto conditionalTarget = [&](uintptr_t address) {
        const uint32_t insn = insnAt(address);
        if ((insn & 0x7e000000u) == 0x36000000u)
            return address + (int64_t)((int32_t)(((insn >> 5) & 0x3fff) << 18) >> 16);
        return address + (int64_t)((int32_t)(((insn >> 5) & 0x7ffff) << 13) >> 11);
    };
    auto ldrbOffset = [&](uintptr_t address) { return (insnAt(address) >> 10) & 0xfff; };

    auto inputModeHits = image.FindPattern("1f 09 00 71 ?? ?? 00 54 1f 05 00 71 ?? ?? 00 54 ?? ?? 00 35 ?? ?? ?? 91 ?? ?? ?? "
                                           "94 ?? ?? 00 37 ?? ?? ?? 91 ?? ?? ?? 94 ?? ?? 00 36 ?? 03 ?? aa 41 00 80 52");
    if (inputModeHits.size() == 1) {
        const uintptr_t site = inputModeHits[0] + 28;
        patchInsn("initial input mode defaults to keyboard and mouse", site, Branch(site, conditionalTarget(site)));
    } else
        Log("[patch] initial input mode pattern matched %zu times; relying on the seeded session setting",
            inputModeHits.size());

    auto textHits = image.FindPattern("?? ?? ?? b4 ?? ?? 6f 39 ?? ?? ?? 34 ff ff 00 a9");
    auto caretHits = image.FindPattern("?? ?? 00 36 ?? ?? 6f 39 ?? ?? ?? 35 ?? 06 00 31");
    if (textHits.size() == 1 && caretHits.size() == 1 && ldrbOffset(textHits[0] + 4) == ldrbOffset(caretHits[0] + 4)) {
        const uintptr_t text = textHits[0] + 8;
        patchInsn("focused TextBox keeps rendering its text", text, Branch(text, conditionalTarget(text)));
        patchInsn("focused TextBox keeps its caret", caretHits[0] + 8, 0xd503201fu);
    } else
        Log("[patch] TextBox native-edit checks not found (%zu/%zu matches); typed text shows only after Enter",
            textHits.size(), caretHits.size());

    auto freeHits = image.FindPattern("fd 7b be a9 f4 4f 01 a9 fd 03 00 91 ?? ?? ?? ?? 09 fc 5d d3 ?? ?? ?? ?? 08 0d 09 8b "
                                      "09 70 50 d3 08 fd df c8 14 79 69 f8");
    if (freeHits.size() == 1) {
        sEngineFree = (FreeFn)HookFunction(image, freeHits[0], 4, (void *)&RoutedFree);
        Log("[patch] mimalloc free at libroblox.so+0x%llx routes host allocations",
            (unsigned long long)(freeHits[0] - image.Base()));
    } else
        Log("[patch] mimalloc free pattern matched %zu times; not patched", freeHits.size());

    auto verifyHits = image.FindPattern("fd 7b ba a9 fc 6f 01 a9 fa 67 02 a9 f8 5f 03 a9 f6 57 04 a9 f4 4f 05 a9 fd 03 00 "
                                        "91 ff c3 14 d1 ?? ?? ?? ?? fc 03 04 2a f4 03 03 aa");
    if (verifyHits.size() == 1) {
        sOrigVerifyBytecode = (VerifyFn)HookFunction(image, verifyHits[0], 4, (void *)&VerifyBytecodeHook);
        Log("[patch] bytecode signature check at libroblox.so+0x%llx accepts noobWarrior source riders",
            (unsigned long long)(verifyHits[0] - image.Base()));
    } else
        Log("[patch] bytecode signature pattern matched %zu times; not patched", verifyHits.size());
#endif

}

}
