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
// File: LuauCompile.cpp
// Started by: Hattozo
// Started on: 11/30/2026
// Description: Per-era Luau compiler sidecar for client-side script compilation.
#include "LuauCompile.h"

#include <Luau/BytecodeBuilder.h>
#include <Luau/Compiler.h>

#include <windows.h>

#include <cstring>
#include <string>

#ifndef NOOB_LUAU_PROFILE
#error "NOOB_LUAU_PROFILE must be defined"
#endif
#ifndef NOOB_LUAU_OPCODE_MULTIPLIER
#error "NOOB_LUAU_OPCODE_MULTIPLIER must be defined"
#endif
#ifndef NOOB_LUAU_EXPECTED_VERSION
#error "NOOB_LUAU_EXPECTED_VERSION must be defined"
#endif
#ifndef NOOB_LUAU_OPTIMIZATION_LEVEL
#define NOOB_LUAU_OPTIMIZATION_LEVEL 1
#endif

namespace {

class PlayerOpcodeEncoder : public Luau::BytecodeEncoder {
public:
    uint8_t encodeOp(uint8_t op) override {
        return static_cast<uint8_t>(op * NOOB_LUAU_OPCODE_MULTIPLIER);
    }
};

void EnableFlags() {
#if defined(NOOB_LUAU_ENABLE_FLAGS)
    const std::string wanted = std::string(",") + NOOB_LUAU_ENABLE_FLAGS + ",";
    for (Luau::FValue<bool>* flag = Luau::FValue<bool>::list; flag; flag = flag->next) {
        if (wanted.find(std::string(",") + flag->name + ",") != std::string::npos)
            flag->value = true;
    }
#endif
}

char* CopyOut(const std::string& bytes, size_t* size) {
    auto* out = static_cast<char*>(HeapAlloc(GetProcessHeap(), 0, bytes.size() ? bytes.size() : 1));
    if (!out)
        return nullptr;
    std::memcpy(out, bytes.data(), bytes.size());
    *size = bytes.size();
    return out;
}

} // namespace

extern "C" __declspec(dllexport) const char* NoobLuauProfile() {
    return NOOB_LUAU_PROFILE;
}

extern "C" __declspec(dllexport) int NoobLuauCompile(const char* source, size_t sourceSize,
                                                     char** bytecode, size_t* bytecodeSize) {
    if (!bytecode || !bytecodeSize)
        return NOOB_LUAU_COMPILE_INTERNAL_ERROR;
    *bytecode = nullptr;
    *bytecodeSize = 0;

    static const bool flagsEnabled = (EnableFlags(), true);
    (void)flagsEnabled;

    static const char* kMutableGlobals[] = {
        "game", "Game", "workspace", "Workspace", "script", "shared", "plugin", nullptr
    };

    Luau::CompileOptions options {};
    options.optimizationLevel = NOOB_LUAU_OPTIMIZATION_LEVEL;
    options.debugLevel = 1;
#if defined(NOOB_LUAU_VECTOR_LIB)
    options.vectorLib = "Vector3";
    options.vectorCtor = "new";
#endif
    options.mutableGlobals = kMutableGlobals;

    std::string out;
    try {
        PlayerOpcodeEncoder encoder;
        out = Luau::compile(std::string(source ? source : "", sourceSize), options, {}, &encoder);
    } catch (...) {
        return NOOB_LUAU_COMPILE_INTERNAL_ERROR;
    }

    if (out.empty())
        return NOOB_LUAU_COMPILE_INTERNAL_ERROR;

    const bool compileError = out[0] == '\0';
    if (!compileError && static_cast<uint8_t>(out[0]) != NOOB_LUAU_EXPECTED_VERSION)
        return NOOB_LUAU_COMPILE_INTERNAL_ERROR;

    *bytecode = CopyOut(out, bytecodeSize);
    if (!*bytecode)
        return NOOB_LUAU_COMPILE_INTERNAL_ERROR;
    return compileError ? NOOB_LUAU_COMPILE_SYNTAX_ERROR : NOOB_LUAU_COMPILE_OK;
}

extern "C" __declspec(dllexport) void NoobLuauFree(char* bytecode) {
    if (bytecode)
        HeapFree(GetProcessHeap(), 0, bytecode);
}
