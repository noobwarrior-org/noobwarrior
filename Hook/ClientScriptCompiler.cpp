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
// File: ClientScriptCompiler.cpp
// Started by: Hattozo
// Started on: 11/30/2026
// Description: Compiles replicated Luau source inside the 0.719 Player.
#include "ClientScriptCompiler.h"

#include "SourceCarrier.h"

#if defined(NOOBHOOK_CLIENT_SCRIPT_COMPILER)

#include <Luau/Bytecode.h>
#include <Luau/BytecodeBuilder.h>
#include <Luau/BytecodeUtils.h>
#include <Luau/Compiler.h>

#include <cstdint>

namespace {

constexpr uint8_t kWireOpcodeMultiplier = 227;

class PlayerOpcodeEncoder : public Luau::BytecodeEncoder {
public:
    void encode(uint32_t* data, size_t count) override {
        for (size_t i = 0; i < count;) {
            const uint8_t op = LUAU_INSN_OP(data[i]);
            data[i] = static_cast<uint8_t>(op * kWireOpcodeMultiplier) | (data[i] & ~0xffu);
            i += Luau::getOpLength(static_cast<LuauOpcode>(op));
        }
    }
};

const char* const kMutableGlobals[] = {
    "game", "Game", "workspace", "Workspace",
    "script", "shared", "plugin",
    nullptr
};

}

namespace NoobHook::ClientScriptCompiler {

bool Available() {
    return true;
}

bool Compile(std::string_view source, std::string& bytecode, std::string& error) {
    bytecode.clear();
    error.clear();

    Luau::CompileOptions options {};
    options.optimizationLevel = 2;
    options.debugLevel = 1;
    options.vectorLib = "Vector3";
    options.vectorCtor = "new";
    options.vectorType = "Vector3";
    options.mutableGlobals = kMutableGlobals;

    PlayerOpcodeEncoder encoder;
    std::string compiled;
    try {
        compiled = Luau::compile(std::string(source), options, {}, &encoder);
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    } catch (...) {
        error = "Luau compiler threw";
        return false;
    }

    if (compiled.empty() || compiled[0] == '\0') {
        error = compiled.empty() ? "Luau compiler produced no output"
                                 : std::string(compiled.data() + 1);
        return false;
    }
    if (static_cast<uint8_t>(compiled[0]) != LBC_VERSION_TARGET) {
        error = "unexpected bytecode version";
        return false;
    }

    bytecode = std::move(compiled);
    return true;
}

bool TakesSourceFooter(std::string_view decoded, std::string_view& source,
                       size_t* bytecodeSize) {
    if (decoded.size() <= SourceCarrier::kFooterSize)
        return false;

    if (SourceCarrier::Extract(decoded.data(), decoded.size(), source, bytecodeSize))
        return true;

    constexpr size_t kScheme0TrailerSize = 40;
    if (decoded.size() <= SourceCarrier::kFooterSize + kScheme0TrailerSize)
        return false;
    return SourceCarrier::Extract(decoded.data(), decoded.size() - kScheme0TrailerSize,
                                  source, bytecodeSize);
}

}

#else

namespace NoobHook::ClientScriptCompiler {

bool Available() {
    return false;
}

bool Compile(std::string_view, std::string& bytecode, std::string& error) {
    bytecode.clear();
    error = "client script compiler is not part of this build";
    return false;
}

bool TakesSourceFooter(std::string_view, std::string_view&, size_t*) {
    return false;
}

}

#endif
