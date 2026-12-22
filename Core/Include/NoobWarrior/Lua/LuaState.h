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
// File: LuaState.h
// Started by: Hattozo
// Started on: 12/3/2025
// Description:
#pragma once
#include <lua.h>
#include <sol/sol.hpp>

#include <NoobWarrior/Lua/LuaScript.h>
#include <NoobWarrior/Lua/Lhp.h>
#include <NoobWarrior/Permission.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>
#include <unordered_set>
#include <unordered_map>

namespace NoobWarrior {
class Core;
class Plugin;
class ShellSession;
enum class LuaContext {
    NoPlugin,
    InstallPlugin,
    UserPlugin,
};
class LuaState : public sol::state {
public:
    LuaState(Core* core);
    ~LuaState();
    int Open();
    bool Opened();
    void CancelAsync();

    lua_State* Get();

    // Stops whatever Luau is running with an error once it has run for longer than limit, until
    // ClearTimeLimit(). Only checked at function calls and loop iterations.
    void SetTimeLimit(std::chrono::milliseconds limit);
    void ClearTimeLimit();
    Lhp *GetLhp();
    Core *GetCore();

    bool IsScriptLoading(const std::string& resolvedUrl);
    void MarkScriptLoading(const std::string& resolvedUrl);
    void UnmarkScriptLoading(const std::string& resolvedUrl);
    void CacheModule(const std::string& resolvedUrl, std::unique_ptr<LuaScript> module);
    LuaScript* RetrieveCachedModuleFromResolvedUrl(const std::string& resolvedUrl) const;

    // Who Luau code is acting for. Owner set means that plugin; Host means the shell or a task,
    // checked against the console account instead; neither means nothing tagged the environment.
    struct EnvOwner {
        class Plugin *Owner { nullptr };
        bool Host { false };
    };

    // Tags env with its owner under a key Luau code cannot construct. Lookups walk the __index chain,
    // so environments created on top of a tagged one inherit its owner unless tagged themselves.
    void SetEnvOwner(const sol::table &env, Plugin *owner);
    void SetEnvHost(const sol::table &env);
    void *GetOwnEnvTag(const sol::table &env);
    void SetOwnEnvTag(const sol::table &env, void *tag);
    EnvOwner GetEnvOwner(const sol::table &env);

    // Runs cleanup when the plugin behind the running code is unmounted. That's the outermost user
    // plugin on the stack, so a server someone makes through http-base goes away with their plugin.
    void OnPluginRelease(lua_State *L, std::function<void()> cleanup);
    // Undoes everything registered with OnPluginRelease and drops the plugin's pending callbacks.
    void ReleasePlugin(Plugin *plugin);
    // Forgets the modules require() cached from a plugin, so the next require() runs them again.
    void DropModules(const std::string &pluginIdentifier);

    // Checks that the code calling api may use perm. While plugins.enforce_permissions is off, a
    // missing permission is only logged (once per plugin and api); when on, it raises a Luau error.
    void RequirePermission(lua_State *L, const sol::table &env, Permission perm, std::string_view api);
    // Replaces tbl[key] with a wrapper that calls RequirePermission before the original function.
    void GateFunction(sol::table tbl, const std::string &key, Permission perm, const std::string &api);
    // Settings only the host and built-in plugins may write, such as plugins.* and emu.auth.*.
    static bool IsProtectedRegistryKey(std::string_view key);
    static bool IsSecretRegistryKey(std::string_view key);
    // Checks access to whatever url points at: local files, user://, install://, data://, db://, or
    // another plugin's plugin:// files.
    void RequireUrlAccess(lua_State *L, const Url &url, std::string_view api);
    void RequireProtectedKey(lua_State *L, const std::string &key, std::string_view api);
    void RequireSecretKeyRead(lua_State *L, const std::string &key, std::string_view api);
    // What plugin environments fall back to. Until SealPluginGlobals() it passes every lookup to the
    // real globals; after, it is a read-only copy of them, so no plugin can replace core or hash for
    // the others. PluginManager seals it just before plugin code first runs.
    sol::table GetPluginGlobals();
    void SealPluginGlobals();
private:
    Core* mCore;
    Lhp mLhp;

    std::unordered_set<std::string> mLoadingScripts;
    std::unordered_map<std::string, std::unique_ptr<LuaScript>> mCachedModules;

    struct AsyncGate;
    std::shared_ptr<AsyncGate> mAsyncGate;
    uint64_t mNextCallbackId { 1 };
    struct PendingCallback {
        sol::protected_function Function; // empty once the plugin it came from is gone
        Plugin *Owner { nullptr };
    };
    uint64_t AddPendingCallback(sol::protected_function callback);
    Plugin *GetResponsiblePlugin(lua_State *L);
    std::unordered_map<uint64_t, PendingCallback> mPendingCallbacks;
    std::unordered_map<Plugin *, std::vector<std::function<void()>>> mPluginCleanups;
    std::vector<std::weak_ptr<ShellSession>> mShellSessions;
    void ReportDenied(lua_State *L, const EnvOwner &owner, std::string_view api, const std::string &reason);
    sol::table mPluginGlobals;
    bool mPluginGlobalsSealed { false };
    std::unordered_set<std::string> mReportedPermissionMisses;
};
}