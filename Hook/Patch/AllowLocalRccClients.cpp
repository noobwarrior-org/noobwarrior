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
// File: AllowLocalRccClients.cpp
// Started by: Hattozo
// Started on: 12/19/2026
// Description:
#include "Patches.h"
#include <windows.h>
#include <cstdio>
#include <cstring>

char *GetProductVersion();

// A pre-0.463 RCCService refuses every client (ID 148, "version is out of date") whose security
// version and MD5 are not on the lists it fetches from versioncompatibility.api. The MD5 is not
// the exe file's, so no list here can match it; DebugLocalRccServerConnection skips the check.
// The flag also switches the RakNet password to "test", so the Player needs it as well, or the
// server rejects it ("This game is not available").
// The flag registers as: push 0; push 0; push &flag; push "DebugLocalRccServerConnection"; call.
void NoobHook::Patches::AllowLocalRccClients() {
#if !defined(_M_IX86)
    return;
#else
    wchar_t exePath[MAX_PATH] = {0};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    const wchar_t *name = wcsrchr(exePath, L'\\');
    const wchar_t *file = name ? name + 1 : exePath;
    if (_wcsicmp(file, L"RCCService.exe") != 0 && _wcsicmp(file, L"RobloxPlayerBeta.exe") != 0)
        return;
    const char *version = GetProductVersion();
    int major = 0, minor = 0;
    if (version == nullptr || sscanf_s(version, "%d, %d", &major, &minor) != 2 || major != 0 || minor >= 463)
        return;

    const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS *>(base + reinterpret_cast<const IMAGE_DOS_HEADER *>(base)->e_lfanew);
    static const char kName[] = "DebugLocalRccServerConnection";
    uintptr_t nameAddress = 0;
    const IMAGE_SECTION_HEADER *section = IMAGE_FIRST_SECTION(nt);
    for (WORD s = 0; s < nt->FileHeader.NumberOfSections && !nameAddress; s++, section++) {
        if (!(section->Characteristics & IMAGE_SCN_MEM_READ) || (section->Characteristics & IMAGE_SCN_MEM_EXECUTE))
            continue;
        const char *start = reinterpret_cast<const char *>(base + section->VirtualAddress);
        const size_t size = section->Misc.VirtualSize < section->SizeOfRawData ? section->Misc.VirtualSize : section->SizeOfRawData;
        for (size_t i = 0; i + sizeof(kName) <= size; i++) {
            if (start[i] == 'D' && memcmp(start + i, kName, sizeof(kName)) == 0 && (i == 0 || start[i - 1] == 0)) {
                nameAddress = reinterpret_cast<uintptr_t>(start + i);
                break;
            }
        }
    }
    if (!nameAddress) {
        Out("AllowLocalRccClients", "DebugLocalRccServerConnection not found");
        return;
    }

    char pushName[5] = { 0x68 };
    memcpy(pushName + 1, &nameAddress, 4);
    char pattern[64];
    snprintf(pattern, sizeof(pattern), "68 ? ? ? ? 68 %02X %02X %02X %02X", pushName[1] & 0xFF, pushName[2] & 0xFF,
             pushName[3] & 0xFF, pushName[4] & 0xFF);
    auto sites = hook::pattern(pattern);
    if (sites.empty()) {
        Out("AllowLocalRccClients", "DebugLocalRccServerConnection is never registered");
        return;
    }
    const uintptr_t flag = *sites.get_first<uintptr_t>(1);
    NoobHook::WriteMemory<uint8_t>(flag, { 1 });
    Out("AllowLocalRccClients", "Turned on DebugLocalRccServerConnection at %p", reinterpret_cast<void *>(flag));
#endif
}
