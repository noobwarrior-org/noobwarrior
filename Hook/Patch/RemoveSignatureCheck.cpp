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
// File: RemoveSignatureCheck.cpp
// Started by: Hattozo
// Started on: 3/24/2026
// Description:
#include "Patches.h"
#include <windows.h>
#include <cctype>

// 2016 builds embed their script-signing key as base64 text. Swapping it for the one noobWarrior signs
// with keeps the check working instead of patching it out.
static bool ReplaceScriptSigningKey() {
    // The key is in a data section, which a plain hook::pattern (code only) never searches. Scan one
    // readable section at a time: a ranged scan stops quietly at its first access violation, and the
    // 0.271 Player has a no-access .zero section before .rdata.
    const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    std::vector<char*> keys;
    const IMAGE_SECTION_HEADER* section = IMAGE_FIRST_SECTION(nt);
    for (WORD s = 0; s < nt->FileHeader.NumberOfSections; s++, section++) {
        if (!(section->Characteristics & IMAGE_SCN_MEM_READ) || section->Misc.VirtualSize == 0)
            continue;
        const uintptr_t start = base + section->VirtualAddress;
        auto found = hook::pattern(start, start + section->Misc.VirtualSize, "42 67 49 41 41 41 43 6B 41 41 42 53 55 30 45 78");
        for (size_t i = 0; i < found.size(); i++)
            keys.push_back(found.get(i).get<char>(0));
    }
    if (keys.empty())
        return false;

    char replacement[256] = {};
    const DWORD length = GetEnvironmentVariableA("NOOBHOOK_SCRIPT_KEY", replacement, sizeof(replacement));
    bool replaced = false;
    for (char* key : keys) {
        size_t keyLength = 0;
        while (keyLength < 256 && (isalnum(static_cast<unsigned char>(key[keyLength])) || key[keyLength] == '+'
                                   || key[keyLength] == '/' || key[keyLength] == '='))
            keyLength++;
        if (length != keyLength) {
            NoobHook::Out("RemoveSignatureCheck", "Script key is %zu chars, replacement is %lu; left as is", keyLength, length);
            continue;
        }
        NoobHook::WriteMemory<char>(reinterpret_cast<uintptr_t>(key), std::vector<char>(replacement, replacement + length));
        NoobHook::Out("RemoveSignatureCheck", "Replaced the embedded script-signing key");
        replaced = true;
    }
    return replaced;
}

void NoobHook::Patches::RemoveSignatureCheck() {
    if (ReplaceScriptSigningKey())
        return;

    auto pattern = hook::pattern("CC CC CC CC CC CC CC CC CC CC CC CC CC CC 55 8B EC 6A FF 68 50 D6");
    if (!pattern.count_hint(1).empty()) {
        Out("RemoveSignatureCheck", "Found rbxsig pattern");
        uintptr_t* address = pattern.get(0).get<uintptr_t>(14);
        NoobHook::WriteMemory<uint8_t>(reinterpret_cast<uintptr_t>(address), { 0xC3 });
    }

    auto corePatch = hook::pattern("8D 45 A4 50 53 E8 ? ? ? ? 84 C0 0F 84 ? ? ? ? 8B 0F 8B 41 04 85 C0 74 07");
    if (corePatch.size() == 1) {
        Out("RemoveSignatureCheck", "Found DataModelPatch signature check");
        NoobHook::WriteMemory<uint8_t>(reinterpret_cast<uintptr_t>(corePatch.get_first<uint8_t>(12)),
            { 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 });
    }
}
