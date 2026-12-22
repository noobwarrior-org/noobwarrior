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
// File: LuaScript.h
// Started by: Hattozo
// Started on: 1/18/2026
// Description:
#pragma once
#include <NoobWarrior/Url.h>
#include <NoobWarrior/Permission.h>

#include <sol/sol.hpp>

namespace NoobWarrior {
class LuaState;

class LuaScript {
public:
    enum class ExecResponse {
        Failed,
        Ok,
        InitFailed
    };

    enum class FailReason {
        None,
        Unknown,
        LuaNotOpen,
        SyntaxError,
        UrlFailed
    };

    LuaScript(LuaState* lua, sol::environment env, const Url &url);
    LuaScript(LuaState* lua, sol::environment env, const std::string &src);
    ~LuaScript();

    bool Fail();
    FailReason GetFailReason();
    ExecResponse Execute();
    sol::object GetLastResult();

    // Takes away script, plugin, print and require, which point at things about to be deleted.
    // Functions the script defined may live on in other plugins' code.
    void Detach();

    Url& GetUrl();
    std::string GetSource();
    ProtocolType GetLocationContext();

    bool HasPermission(Permission perm);
private:
    LuaState* mLua;
    Url mUrl;
    std::string mSource;
    FailReason mFailReason;
    std::optional<sol::object> mResult;
    sol::environment mBaseEnv;
    sol::environment mSandbox;
};
}