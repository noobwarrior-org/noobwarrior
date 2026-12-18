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
// File: LuaCommand.cpp
// Started by: Hattozo
// Started on: 12/5/2026
// Description: The shell's Luau prompt. "lua" on its own switches the console to it, and "lua <code>" runs one line.
#include <NoobWarrior/Console/Command/LuaCommand.h>
#include <NoobWarrior/Console/Console.h>
#include <NoobWarrior/Lua/LuaState.h>
#include <NoobWarrior/NoobWarrior.h>

#include <chrono>

using namespace NoobWarrior;

static void WriteError(Console *console, const std::string &message) {
    *console->GetOutputStream() << "\x1b[31m" << message << "\x1b[0m" << std::endl;
    console->MarkFailed();
}

sol::environment &LuaCommand::GetEnvironment(Console *console) {
    if (!mEnv.has_value()) {
        LuaState *lua = console->GetCore()->GetLuaState();
        mEnv.emplace(*lua, sol::create, lua->globals());
        lua->SetEnvHost(*mEnv);
        // print goes to whoever is typing, not to the log.
        (*mEnv)["print"] = [console](sol::this_state state, sol::variadic_args args) {
            sol::state_view view(state);
            sol::protected_function tostring = view["tostring"];
            std::string line;
            for (std::size_t i = 0; i < args.size(); i++) {
                if (i > 0)
                    line += '\t';
                sol::protected_function_result text = tostring(args[i]);
                line += text.valid() ? text.get<std::string>() : "?";
            }
            *console->GetOutputStream() << line << std::endl;
        };
    }
    return *mEnv;
}

void LuaCommand::Run(Console *console, sol::protected_function fn) {
    LuaState *lua = console->GetCore()->GetLuaState();
    GetEnvironment(console).set_on(fn);

    auto limit = console->GetCore()->GetRegistry()->GetKeyValue<int64_t>("shell.lua_time_limit").value_or(10);
    if (limit > 0)
        lua->SetTimeLimit(std::chrono::seconds(limit));
    sol::protected_function_result result = fn();
    lua->ClearTimeLimit();

    if (!result.valid()) {
        sol::error err = result;
        WriteError(console, err.what());
        return;
    }
    if (result.return_count() == 0)
        return;

    sol::state_view view(lua->lua_state());
    sol::table serpent = view["serpent"];
    sol::protected_function tostring = view["tostring"];
    std::string line;
    for (int i = 0; i < result.return_count(); i++) {
        sol::object value = result[i];
        if (i > 0)
            line += '\t';
        sol::protected_function_result text;
        if (value.get_type() == sol::type::table && serpent.valid())
            text = serpent["block"].get<sol::protected_function>()(value, view.create_table_with("comment", false));
        else
            text = tostring(value);
        line += text.valid() ? text.get<std::string>() : "?";
    }
    *console->GetOutputStream() << line << std::endl;
}

bool LuaCommand::RunScript(Console *console, const std::string &code, const std::string &chunkName) {
    const int failedBefore = console->GetFailedCount();
    sol::load_result chunk = console->GetCore()->GetLuaState()->load(code, "=" + chunkName, sol::load_mode::text);
    if (!chunk.valid()) {
        sol::error err = chunk;
        WriteError(console, err.what());
        return false;
    }
    Run(console, chunk.get<sol::protected_function>());
    return console->GetFailedCount() == failedBefore;
}

void LuaCommand::Feed(Console *console, const std::string &line) {
    LuaState *lua = console->GetCore()->GetLuaState();
    mBuffer += line;
    mBuffer += '\n';

    // An expression first, so typing 1 + 1 prints 2.
    sol::load_result expression = lua->load("return " + mBuffer, "=shell", sol::load_mode::text);
    if (expression.valid()) {
        mBuffer.clear();
        Run(console, expression.get<sol::protected_function>());
        return;
    }

    sol::load_result statement = lua->load(mBuffer, "=shell", sol::load_mode::text);
    if (statement.valid()) {
        mBuffer.clear();
        Run(console, statement.get<sol::protected_function>());
        return;
    }

    sol::error err = statement;
    std::string message = err.what();
    // An unfinished block, like a function with no "end" yet, keeps reading lines.
    if (message.find("<eof>") != std::string::npos)
        return;
    mBuffer.clear();
    WriteError(console, message);
}

void LuaCommand::Main(CommandContext& ctx) {
    Console *console = ctx.GetConsole();
    if (!ctx.Args.empty()) {
        std::string code;
        for (const std::string &arg : ctx.Args) {
            if (!code.empty())
                code += ' ';
            code += arg;
        }
        mBuffer.clear();
        Feed(console, code);
        if (!mBuffer.empty()) {
            mBuffer.clear();
            WriteError(console, "That line isn't finished. Type \"lua\" on its own to write more than one line.");
        }
        return;
    }

    ctx.Reply("\x1b[36mEntered Luau interactive shell mode. Type \"exit\" to go back.\x1b[0m");
    console->PushMode({
        [this] { return mBuffer.empty() ? std::string("lua> ") : std::string(">> "); },
        [this, console](const std::string &line) {
            if (mBuffer.empty() && (line == "exit" || line == "quit")) {
                console->PopMode();
                return;
            }
            Feed(console, line);
        },
        [this] { mBuffer.clear(); }
    });
}
