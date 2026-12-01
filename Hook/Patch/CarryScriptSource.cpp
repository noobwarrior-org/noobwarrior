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
// File: CarryScriptSource.cpp
// Started by: Hattozo
// Started on: 11/30/2026
// Description: RCCService 0.463: appends script source to replicated bytecode.
#include "Patches.h"
#include "MsvcString.h"
#include "../SourceCarrier.h"

#include <MinHook.h>

#if defined(_M_IX86)
namespace {
using CompileFn = void* (__cdecl*)(void* out, const void* source, const void* options,
                                   const void* parseOptions, void* encoder);
using AppendFn = void* (__thiscall*)(void* self, const char* data, size_t size);

CompileFn gOrigCompile = nullptr;
AppendFn gAppend = nullptr;

void* __cdecl CompileHook(void* out, const void* source, const void* options,
                          const void* parseOptions, void* encoder) {
    void* result = gOrigCompile(out, source, options, parseOptions, encoder);

    std::string_view bytecode;
    std::string_view text;
    if (!NoobHook::MsvcString::View(out, bytecode) || bytecode.empty() || bytecode[0] == '\0')
        return result;
    if (!NoobHook::MsvcString::View(source, text))
        return result;

    std::string footer;
    if (!NoobHook::SourceCarrier::Append(footer, text))
        return result;
    gAppend(out, footer.data(), footer.size());
    return result;
}

bool IsRccService() {
    char path[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, path, MAX_PATH);
    const char* name = strrchr(path, '\\');
    return _stricmp(name ? name + 1 : path, "RCCService.exe") == 0;
}
} // namespace

void NoobHook::Patches::InstallCarryScriptSource() {
    if (!IsRccService())
        return;

    auto compile = hook::pattern(
        "55 8B EC 6A FF 68 ? ? ? ? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 "
        "81 EC 58 01 00 00 53 56 57 8D 4D E8");
    auto append = hook::pattern("55 8B EC 83 EC 10 53 8B 5D 0C 56 57 8B F9 8B 57 14");
    if (compile.size() != 1 || append.size() != 1) {
        Out("CarryScriptSource", "Luau::compile/append not found (%zu/%zu) -- clients "
            "with the source-compile patch will refuse this server's LocalScripts",
            compile.size(), append.size());
        return;
    }

    gAppend = reinterpret_cast<AppendFn>(append.get_first<void>());
    void* target = compile.get_first<void>();

    const MH_STATUS init = MH_Initialize();
    if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) {
        Out("CarryScriptSource", "MH_Initialize failed: %d", static_cast<int>(init));
        return;
    }
    MH_STATUS st = MH_CreateHook(target, reinterpret_cast<LPVOID>(&CompileHook),
                                 reinterpret_cast<LPVOID*>(&gOrigCompile));
    if (st == MH_OK)
        st = MH_EnableHook(target);
    Out("CarryScriptSource", "Luau::compile @ %p hook: %s", target, st == MH_OK ? "ok" : "FAILED");
}
#else
void NoobHook::Patches::InstallCarryScriptSource() {}
#endif
