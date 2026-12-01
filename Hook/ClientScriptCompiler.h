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
// File: ClientScriptCompiler.h
// Started by: Hattozo
// Started on: 11/30/2026
// Description: Compiles replicated Luau source inside the 0.719 Player.
#pragma once
#include <cstddef>
#include <string>
#include <string_view>

namespace NoobHook::ClientScriptCompiler {

bool Available();
bool Compile(std::string_view source, std::string& bytecode, std::string& error);
bool TakesSourceFooter(std::string_view decoded, std::string_view& source,
                       size_t* bytecodeSize);

}
