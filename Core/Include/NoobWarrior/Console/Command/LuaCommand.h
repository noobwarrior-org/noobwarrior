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
// File: LuaCommand.h
// Started by: Hattozo
// Started on: 12/5/2026
// Description: The shell's Luau prompt. "lua" on its own switches the console to it, and "lua <code>" runs one line.
#pragma once
#include <NoobWarrior/Console/Command/Command.h>

#include <sol/sol.hpp>

#include <optional>
#include <string>

namespace NoobWarrior {
class LuaCommand : public Command {
public:
    LuaCommand() = default;
    ~LuaCommand() override = default;
    void Main(CommandContext& ctx) override;
    // Runs a whole script as one chunk, the way a scheduled task does, so its locals reach every
    // line. Errors are written and counted like the prompt's. False if it didn't finish.
    bool RunScript(Console *console, const std::string &code, const std::string &chunkName);
private:
    void Feed(Console *console, const std::string &line);
    void Run(Console *console, sol::protected_function fn);
    sol::environment &GetEnvironment(Console *console);

    // Globals set at the prompt live here for the whole session, falling back to the real globals.
    std::optional<sol::environment> mEnv;
    std::string mBuffer;
};
}
