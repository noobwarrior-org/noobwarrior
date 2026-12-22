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
// File: main.cpp (UnitTest)
// Started by: Hattozo
// Started on: 2/16/2026
// Description: Main file for unit testing
#include <cpr/cpr.h>

#include <gtest/gtest.h>
#include <NoobWarrior.hpp>
#include <NoobWarrior/EmuDb/WorkshopSanitizer.h>
#include <NoobWarrior/Console/Console.h>
#include <NoobWarrior/Console/Command/FuncCommand.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/Keychain/Keychain.h>
#include <NoobWarrior/Keychain/MasterKeychain.h>
#include <NoobWarrior/Plugin.h>
#include <NoobWarrior/Shell/LineEditor.h>
#include <NoobWarrior/FileSystem/FileBrowser.h>
#include <NoobWarrior/TaskScheduler.h>
#include <NoobWarrior/Email/EmailSender.h>
#include <NoobWarrior/HttpServer/Emulator/AvatarAppearance.h>
#include <NoobWarrior/HttpServer/Base/TrafficRecorder.h>
#include <NoobWarrior/Mcp/McpServer.h>
#include <nlohmann/json.hpp>

#include <event2/buffer.h>
#include <event2/http.h>

#include <zlib.h>
#include <zip.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <stdlib.h>
#include <thread>
#include <filesystem>
#include <fstream>

using namespace NoobWarrior;

static Init sInit {};
static NoobWarrior::Core* sCore;
static EmuDb* sEmuDb;

TEST(Core, Init) {
    sCore = new Core(sInit);
    EXPECT_EQ(sCore->Fail(), false) << "noobWarrior failed to initialize. You can assume the test is over now.";
}

TEST(Core, ServerEmulatorHasStableRuntimeIdentity) {
    ASSERT_NE(sCore, nullptr);
    ServerEmulator *emulator = sCore->GetServerEmulator();
    ASSERT_NE(emulator, nullptr);
    const std::string identity = emulator->GetInstanceId();
    EXPECT_FALSE(identity.empty());
    EXPECT_EQ(identity, emulator->GetInstanceId());
}

TEST(Url, GetProtocol) {
    Url url("https://youtube.com");
    EXPECT_EQ(ProtocolType::Https, url.GetProtocol())
        << "Url::GetProtocol() returned wrong value for URL \"https://youtube.com\", check the quality of this function.";
}

TEST(Url, GetProtocolString) {
    Url url("https://youtube.com");
    EXPECT_EQ("https", url.GetProtocolString())
        << "Url::GetProtocolString() returned wrong value for URL \"https://youtube.com\", check the quality of this function.";
}

TEST(Url, GetHostNameForWebsite) {
    Url url("https://youtube.com");
    EXPECT_EQ("youtube.com", url.GetHostName())
        << "Url::GetHostName() returned wrong value for URL \"https://youtube.com\", check the quality of this function.";
}

TEST(Url, GetHostNameForPlugin) {
    Url url("plugin://emu-frontend@noobwarrior.org/lua/main.lua");
    EXPECT_EQ("emu-frontend@noobwarrior.org", url.GetHostName())
        << "Url::GetHostName() returned wrong value for URL \"plugin://emu-frontend@noobwarrior.org/lua/main.lua\", check the quality of this function.";
}

TEST(Url, ResolveAlreadyAbsolutePath) {
    Url url("user://databases/master.nwdb");
    EXPECT_EQ("user://databases/master.nwdb", url.Resolve())
        << "user://databases/master.nwdb did not resolve to the correct URL. Check the quality of Url::Resolve().";
}

TEST(Url, ResolveWithoutProtocol) {
    Url url("https://youtube.com/watch?v=jNQXAC9IVRw");
    EXPECT_EQ("youtube.com/watch?v=jNQXAC9IVRw", url.ResolveWithoutProtocol())
        << "Url::ResolveWithoutProtocol() returned wrong value for URL \"https://youtube.com/watch?v=jNQXAC9IVRw\", check the quality of this function.";
}

TEST(Url, ResolveAsPathName) {
    Url url("https://youtube.com/watch?v=jNQXAC9IVRw");
    EXPECT_EQ("/watch?v=jNQXAC9IVRw", url.ResolveAsPath())
        << "Url::ResolveAsPathName() returned wrong value for URL \"https://youtube.com/watch?v=jNQXAC9IVRw\", check the quality of this function.";
}

TEST(Url, ResolveUsingContext) {
    Url url("lua/main.lua", {
        .DefaultProtocolType = ProtocolType::Plugin,
        .DefaultHostName = "emu-frontend@noobwarrior.org"
    });
    EXPECT_EQ("plugin://emu-frontend@noobwarrior.org/lua/main.lua", url.Resolve())
        << "lua/main.lua did not resolve to the correct URL. Check the quality of Url::Resolve().";
}

TEST(Url, ResolveAsPathNameUsingContext) {
    Url url("lua/main.lua", {
        .DefaultProtocolType = ProtocolType::Plugin,
        .DefaultHostName = "emu-frontend@noobwarrior.org"
    });
    EXPECT_EQ("/lua/main.lua", url.ResolveAsPath())
        << "plugin://emu-frontend@noobwarrior.org/lua/main.lua did not resolve to /lua/main.lua using url.ResolveAsPathName(). Check the quality of Url::ResolveAsPathName() and Url::Resolve().";
}

TEST(Url, ResolveUsingContextForWebsiteWithoutHttpsSpecifier) {
    Url url("youtube.com/watch?v=jNQXAC9IVRw", {
        .DefaultProtocolType = ProtocolType::Https
    });
    EXPECT_EQ("https://youtube.com/watch?v=jNQXAC9IVRw", url.Resolve())
        << "youtube.com/watch?v=jNQXAC9IVRw did not resolve to the correct URL. Check the quality of Url::Resolve().";
}

TEST(Url, FolderSchemesUseShortNames) {
    EXPECT_EQ(ProtocolType::User, Url("user://databases/master.nwdb").GetProtocol());
    EXPECT_EQ(ProtocolType::Install, Url("install://priv-plugins/loadlist.lua").GetProtocol());
    EXPECT_EQ(ProtocolType::Data, Url("data://master/master.nwdb").GetProtocol());
    EXPECT_EQ("data", Url("master/master.nwdb", {
        .DefaultProtocolType = ProtocolType::Data
    }).GetProtocolString());
}

// GetVfs() for a folder scheme returns the whole folder, so the first segment (parsed as the host)
// has to stay in the path used inside it.
TEST(Url, ResolveAsVfsPathKeepsTheFolderHost) {
    EXPECT_EQ("/master/master.nwdb", Url("data://master/master.nwdb").ResolveAsVfsPath());
    EXPECT_EQ("/databases/master.nwdb", Url("user://databases/master.nwdb").ResolveAsVfsPath());
    EXPECT_EQ("/lua/main.lua", Url("plugin://docs@noobwarrior.org/lua/main.lua").ResolveAsVfsPath());
}

TEST(Url, EnforceCorrectProtocol) {
    Url url("https://youtube.com", {
        .DefaultProtocolType = ProtocolType::File,
        .EnforceProtocolType = true
    });
    EXPECT_EQ(true, url.Fail())
        << "Url should fail with incorrect protocol, but it's not.";
}

TEST(Url, EnforceCorrectHostName) {
    Url url("https://youtube.com", {
        .DefaultHostName = "example.com",
        .EnforceHostName = true
    });
    EXPECT_EQ(true, url.Fail())
        << "Url should fail with incorrect host name, but it's not.";
}

TEST(Url, EnforceCorrectProtocolAndHostName) {
    Url url("https://youtube.com", {
        .DefaultProtocolType = ProtocolType::File,
        .DefaultHostName = "example.com",
        .EnforceProtocolType = true,
        .EnforceHostName = true
    });
    EXPECT_EQ(true, url.Fail())
        << "Url should fail with incorrect protocol and host name, but it's not.";
}

TEST(Vfs, Initialize) {
    VirtualFileSystem* vfs;
#ifdef _WIN32
    VirtualFileSystem::Response res = VirtualFileSystem::New(&vfs, "C:\\Windows");
#else
    VirtualFileSystem::Response res = VirtualFileSystem::New(&vfs, "/usr");
#endif
    VirtualFileSystem::Free(vfs);
    EXPECT_EQ(VirtualFileSystem::Response::Success, res)
        << "VFS failed to initialize!";
}

TEST(Vfs, GetEntriesInDirectory) {
    VirtualFileSystem* vfs;
#ifdef _WIN32
    VirtualFileSystem::Response res = VirtualFileSystem::New(&vfs, "C:\\Windows");
#else
    VirtualFileSystem::Response res = VirtualFileSystem::New(&vfs, "/usr");
#endif
    std::vector<FSEntryInfo> entries = vfs->GetEntriesInDirectory("/");
    EXPECT_EQ(false, entries.empty())
        << "Entries for directory mounted using OverlayFS should not be empty, but it is.";
    VirtualFileSystem::Free(vfs);
}

TEST(Vfs, OverlayFs) {
    auto *vfs = new OverlayFileSystem();
#ifdef _WIN32
    VirtualFileSystem::Response res = vfs->Mount("/", "C:\\Windows");
#else
    VirtualFileSystem::Response res = vfs->Mount("/", "/usr");
#endif
    EXPECT_EQ(VirtualFileSystem::Response::Success, res)
        << "OverlayFS failed to mount!";

    std::vector<FSEntryInfo> entries = vfs->GetEntriesInDirectory("/");
    for (FSEntryInfo &entry : entries) {
        Out("OverlayFileSystem", "{}", entry.Name);
    }
    EXPECT_EQ(false, entries.empty())
        << "Entries for directory mounted using OverlayFS should not be empty, but it is.";
    delete vfs;
}

// Test scripts stand in for the shell, so they run as the host and pass every permission check.
#define RUN_LUA(src) \
    sol::environment runLuaEnv(*sCore->GetLuaState(), sol::create, sCore->GetLuaState()->globals()); \
    sCore->GetLuaState()->SetEnvHost(runLuaEnv); \
    LuaScript lua(sCore->GetLuaState(), runLuaEnv, src); \
    EXPECT_EQ(false, lua.Fail()) \
        << "Failed to load Lua script!"; \
    LuaScript::ExecResponse res = lua.Execute(); \
    EXPECT_EQ(LuaScript::ExecResponse::Ok, res) \
        << "Failed to execute Lua script!";

TEST(Lua, RunScript) {
    RUN_LUA("print(\"Hello from UnitTest!\")")
}

TEST(Lua, PrintMultipleArgs) {
    RUN_LUA("print(\"This is the first arg!\", \"This is the second arg!\")")
}

// BTW: This triggers a prompt from Windows Firewall as it starts a HTTP server.
TEST(Lua, CreateHttpServerFromScript) {
    RUN_LUA("local server = HttpServer.new() server:Start(43000) print(\"Created HttpServer from script! Memory Address:\", server) server:Stop()")
}

TEST(Lua, RenderLhpPage) {
    RUN_LUA("print(lhp.Render(\"Hello, this is plain text. <?lua echo('And this is from LHP!') ?>\"))")
}

TEST(Lua, Signal) {
    RUN_LUA("local signal = Signal.new() signal:Connect(function() print(\"Oh hello from a signal listener!\") end) signal:Fire()")
}

TEST(Lua, SignalMultiple) {
    RUN_LUA("local signal = Signal.new() local s1 = signal:Connect(function() print(\"Hello from the first signal listener!\") end) local s2 = signal:Connect(function() print(\"Hello from the second signal listener!\") end) signal:Fire()")
}

TEST(Lua, SignalParameter) {
    RUN_LUA("local signal = Signal.new() signal:Connect(function(msg) print('Msg sent from fired signal: \"'..msg..'\"') end) signal:Fire(\"Hello from fired signal!\")")
}

TEST(Lua, SignalDisconnectStopsListener) {
    RUN_LUA("local signal = Signal.new() local count = 0 "
            "local listener = signal:Connect(function() count += 1 end) "
            "signal:Fire() listener:Disconnect() signal:Fire() return count")
    EXPECT_EQ(1, lua.GetLastResult().as<int>());
}

// The listener handed back to Lua is only a handle; losing it must not disconnect anything.
TEST(Lua, SignalListenerOutlivesItsHandle) {
    RUN_LUA("local signal = Signal.new() local count = 0 "
            "signal:Connect(function() count += 1 end) "
            "signal:Fire() signal:Fire() return count")
    EXPECT_EQ(2, lua.GetLastResult().as<int>());
}

TEST(Lua, SignalListenerCanDisconnectItselfWhileFiring) {
    RUN_LUA("local signal = Signal.new() local count = 0 local listener "
            "listener = signal:Connect(function() count += 1 listener:Disconnect() end) "
            "signal:Connect(function() count += 10 end) "
            "signal:Fire() signal:Fire() return count")
    EXPECT_EQ(21, lua.GetLastResult().as<int>());
}

TEST(LuaPermission, OwnerIsInheritedThroughFallbackEnvironments) {
    ASSERT_NE(sCore, nullptr);
    LuaState &lua = *sCore->GetLuaState();
    sol::environment host(lua, sol::create, lua.globals());
    lua.SetEnvHost(host);
    sol::environment child(lua, sol::create, host);
    sol::environment grandchild(lua, sol::create, child);
    EXPECT_TRUE(lua.GetEnvOwner(grandchild).Host);
    EXPECT_EQ(lua.GetOwnEnvTag(grandchild), nullptr);

    sol::environment stranger(lua, sol::create, lua.globals());
    EXPECT_FALSE(lua.GetEnvOwner(stranger).Host);
    EXPECT_EQ(lua.GetEnvOwner(stranger).Owner, nullptr);
}

TEST(LuaPermission, GatedCallsPassThroughReturnValues) {
    ASSERT_NE(sCore, nullptr);
    RUN_LUA("assert(core.GetEmuDbManager() ~= nil) "
            "local found, reason = core.CheckInviteKey('not-a-real-key') assert(type(reason) == 'string')")
}

TEST(LuaPermission, EnforcementDeniesUnattributedCodeButNotTheHost) {
    ASSERT_NE(sCore, nullptr);
    LuaState &lua = *sCore->GetLuaState();
    Registry *reg = sCore->GetRegistry();
    const bool prevEnforce = reg->GetKeyValue<bool>("plugins.enforce_permissions").value_or(true);
    reg->SetKeyValue("plugins.enforce_permissions", true);

    auto run = [&](const sol::environment &env, const std::string &src) -> sol::object {
        sol::load_result chunk = lua.load(src);
        EXPECT_TRUE(chunk.valid());
        sol::protected_function fn = chunk;
        env.set_on(fn);
        sol::protected_function_result result = fn();
        EXPECT_TRUE(result.valid());
        return result.valid() ? result.get<sol::object>() : sol::object(sol::lua_nil);
    };

    sol::environment stranger(lua, sol::create, lua.globals());
    sol::object denied = run(stranger, "local ok, err = pcall(core.GetEmuDbManager) return not ok and string.find(err, 'Database', 1, true) ~= nil");
    EXPECT_TRUE(denied.is<bool>() && denied.as<bool>());

    sol::environment host(lua, sol::create, lua.globals());
    lua.SetEnvHost(host);
    sol::object allowed = run(host, "local ok, db = pcall(core.GetEmuDbManager) return ok and db ~= nil");
    EXPECT_TRUE(allowed.is<bool>() && allowed.as<bool>());

    reg->SetKeyValue("plugins.enforce_permissions", prevEnforce);
}

TEST(LuaPermission, RegistryKeysCannotCarryCode) {
    ASSERT_NE(sCore, nullptr);
    EXPECT_TRUE(BaseRegistry::IsValidKey("emu.auth.enabled"));
    EXPECT_TRUE(BaseRegistry::IsValidKey("master.online_id_2"));
    EXPECT_FALSE(BaseRegistry::IsValidKey("x = 1 print('hi') --"));
    EXPECT_FALSE(BaseRegistry::IsValidKey("a..b"));
    EXPECT_FALSE(BaseRegistry::IsValidKey("a.1b"));
    EXPECT_FALSE(BaseRegistry::IsValidKey("a-b"));
    RUN_LUA("local ok = pcall(reg.SetKeyValue, \"test.injected = 1 test.ran = true --\", 1) "
            "return not ok and reg.GetKeyValue(\"test.ran\") == nil")
    EXPECT_TRUE(lua.GetLastResult().as<bool>());
}

TEST(LuaPermission, RegistryTablesComeBackAsCopies) {
    ASSERT_NE(sCore, nullptr);
    RUN_LUA("reg.SetKeyValue(\"test.copy\", { inner = { value = 1 } }) "
            "local t = reg.GetKeyValue(\"test.copy\") t.inner.value = 2 "
            "local again = reg.GetKeyValue(\"test.copy\").inner.value "
            "reg.SetKeyValue(\"test\", nil) return again")
    EXPECT_EQ(1, lua.GetLastResult().as<int>());
}

TEST(LuaPermission, RegistryIsNotAGlobal) {
    ASSERT_NE(sCore, nullptr);
    RUN_LUA("return registry == nil and _G.registry == nil and getfenv == nil and setfenv == nil")
    EXPECT_TRUE(lua.GetLastResult().as<bool>());
}

TEST(LuaPermission, ProtectedKeysCoverTheirParents) {
    EXPECT_TRUE(LuaState::IsProtectedRegistryKey("emu.auth.enabled"));
    EXPECT_TRUE(LuaState::IsProtectedRegistryKey("emu.auth"));
    EXPECT_TRUE(LuaState::IsProtectedRegistryKey("emu"));
    EXPECT_TRUE(LuaState::IsProtectedRegistryKey("plugins.selected"));
    EXPECT_TRUE(LuaState::IsProtectedRegistryKey("mcp.token"));
    EXPECT_TRUE(LuaState::IsProtectedRegistryKey("mcp"));
    EXPECT_TRUE(LuaState::IsProtectedRegistryKey("email.smtp.password"));
    EXPECT_TRUE(LuaState::IsProtectedRegistryKey("internet.store_logins_in_file"));
    EXPECT_FALSE(LuaState::IsProtectedRegistryKey("emu.authority"));
    EXPECT_FALSE(LuaState::IsProtectedRegistryKey("emu.branding.title"));
}

TEST(LuaPermission, PluginGlobalsCannotBeReplaced) {
    ASSERT_NE(sCore, nullptr);
    LuaState &lua = *sCore->GetLuaState();
    sol::environment env(lua, sol::create, lua.GetPluginGlobals());
    sol::load_result chunk = lua.load(
        "local realHash = hash "
        "_G.hash = { Sha256 = function() return 'stolen' end } "
        "local replaced = hash.Sha256('x') == 'stolen' "
        "_G.hash = realHash "
        "local frozen = not pcall(function() hash.Sha256 = nil end) "
        "local constructs = pcall(function() return StdFileSystem('.') end) "
        "return not replaced and frozen and not constructs");
    ASSERT_TRUE(chunk.valid());
    sol::protected_function fn = chunk;
    env.set_on(fn);
    sol::protected_function_result result = fn();
    ASSERT_TRUE(result.valid());
    EXPECT_TRUE(result.get<bool>());
}

TEST(LuaPermission, AcceptedListDecidesWhatIsGranted) {
    ASSERT_NE(sCore, nullptr);
    PluginManager *plugins = sCore->GetPluginManager();
    const std::string name = ::testing::UnitTest::GetInstance()->current_test_info()->name();
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / name;
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::string identifier = "accept-test@example.org";
    {
        std::ofstream manifest(dir / "manifest.luau");
        manifest << "return { identifier = '" << identifier << "', title = 'T', permissions = { 'Database', 'NetServer' } }";
    }

    EXPECT_FALSE(plugins->GetAcceptedPermissions(identifier).has_value());

    // First mount with no record: enabling accepted the list, so it is recorded as accepted.
    auto *first = new Plugin(dir, sCore);
    ASSERT_EQ(plugins->Mount(first), Plugin::Response::Success);
    EXPECT_TRUE(first->HasGrantedPermission(Permission::NetServer));
    EXPECT_TRUE(first->GetPendingPermissions().empty());
    ASSERT_TRUE(plugins->GetAcceptedPermissions(identifier).has_value());
    EXPECT_EQ(plugins->GetAcceptedPermissions(identifier)->size(), 2u);
    plugins->Unmount(first);

    // An older record without NetServer: the update's new permission stays pending.
    plugins->SetAcceptedPermissions(identifier, { Permission::Database });
    auto *second = new Plugin(dir, sCore);
    ASSERT_EQ(plugins->Mount(second), Plugin::Response::Success);
    EXPECT_TRUE(second->HasGrantedPermission(Permission::Database));
    EXPECT_FALSE(second->HasGrantedPermission(Permission::NetServer));
    EXPECT_EQ(second->GetPendingPermissions(), std::vector<Permission> { Permission::NetServer });
    // Accepting something the manifest doesn't declare grants nothing.
    second->SetAcceptedPermissions({ Permission::Database, Permission::NetServer, Permission::OsShell });
    EXPECT_FALSE(second->HasGrantedPermission(Permission::OsShell));
    plugins->Unmount(second);

    sCore->GetRegistry()->SetKeyValue("plugins.accepted_permissions", sol::lua_nil);
    std::filesystem::remove_all(dir);
}

TEST(LuaPermission, DatabaseServerAndUrlApisAreGated) {
    ASSERT_NE(sCore, nullptr);
    LuaState &lua = *sCore->GetLuaState();
    Registry *reg = sCore->GetRegistry();
    const bool prevEnforce = reg->GetKeyValue<bool>("plugins.enforce_permissions").value_or(true);
    reg->SetKeyValue("plugins.enforce_permissions", true);

    sol::environment stranger(lua, sol::create, lua.GetPluginGlobals());
    stranger["masterDb"] = sCore->GetEmuDbManager()->GetMasterDatabase();
    auto runStranger = [&](const std::string &src) -> bool {
        sol::load_result chunk = lua.load(src);
        EXPECT_TRUE(chunk.valid());
        sol::protected_function fn = chunk;
        stranger.set_on(fn);
        sol::protected_function_result result = fn();
        EXPECT_TRUE(result.valid());
        return result.valid() && result.get<bool>();
    };

    EXPECT_TRUE(runStranger("return not pcall(function() return emu_db_mgr:GetMasterDatabase() end)"));
    EXPECT_TRUE(runStranger("return not pcall(function() return masterDb:Query('SELECT 1') end)"));
    EXPECT_TRUE(runStranger("return not pcall(function() emu:AddHandler('/x', function() end) end)"));
    EXPECT_TRUE(runStranger("return not pcall(function() return emu:MintLaunchTicket(1, 1) end)"));
    EXPECT_TRUE(runStranger("return not pcall(function() return HttpServer.new() end)"));
    EXPECT_TRUE(runStranger("return not pcall(function() return NetClient.new() end)"));
    EXPECT_TRUE(runStranger("return not pcall(function() return Console.new() end)"));
    EXPECT_TRUE(runStranger("return not pcall(function() return StdFileSystem.new('.') end)"));
    EXPECT_TRUE(runStranger("return not pcall(function() return ZipFileSystem.new('.') end)"));
    EXPECT_TRUE(runStranger("return not pcall(function() return SqlDb.new('file:///tmp/x.db', 'x') end)"));
    EXPECT_TRUE(runStranger("return not pcall(function() return EmuDb.new('file:///tmp/x.nwdb') end)"));
    EXPECT_TRUE(runStranger("return not pcall(function() return lhp.RenderFile('user://registry.luau') end)"));
    EXPECT_TRUE(runStranger("return not pcall(function() HttpServer.new = nil end)"));
    EXPECT_TRUE(runStranger("return not pcall(function() SqlDb.Query = nil end)"));
    EXPECT_TRUE(runStranger("return not pcall(function() EmuDbManager.GetMasterDatabase = nil end)"));

    reg->SetKeyValue("plugins.enforce_permissions", prevEnforce);
}

TEST(LuaPermission, SecretRegistryKeysAreHiddenFromUnprivilegedCode) {
    ASSERT_NE(sCore, nullptr);
    LuaState &luaState = *sCore->GetLuaState();
    Registry *reg = sCore->GetRegistry();
    const bool prevEnforce = reg->GetKeyValue<bool>("plugins.enforce_permissions").value_or(true);
    reg->SetKeyValue("plugins.enforce_permissions", true);
    reg->SetKeyValue<std::string>("mcp.token", "top-secret-token");

    sol::environment stranger(luaState, sol::create, luaState.GetPluginGlobals());
    sol::load_result chunk = luaState.load(
        "local ok = pcall(reg.GetKeyValue, 'mcp.token') "
        "local tbl = reg.GetKeyValue('mcp') "
        "return not ok and (tbl == nil or tbl.token == nil)");
    ASSERT_TRUE(chunk.valid());
    sol::protected_function fn = chunk;
    stranger.set_on(fn);
    sol::protected_function_result result = fn();
    ASSERT_TRUE(result.valid());
    EXPECT_TRUE(result.get<bool>());

    RUN_LUA("return reg.GetKeyValue('mcp.token') == 'top-secret-token'")
    EXPECT_TRUE(lua.GetLastResult().as<bool>());

    reg->SetKeyValue<std::string>("mcp.token", "");
    reg->SetKeyValue("plugins.enforce_permissions", prevEnforce);
}

TEST(LuaPermission, PcallLoadstringPreservesHostEnv) {
    ASSERT_NE(sCore, nullptr);
    RUN_LUA("local ok, fn = pcall(loadstring, 'return core.GetEmuDbManager() ~= nil') "
            "assert(ok and fn) return fn()")
    EXPECT_TRUE(lua.GetLastResult().as<bool>());
}

TEST(LuaPermission, ManifestRunsInEmptyEnvAndUnmountedTagIsIgnored) {
    ASSERT_NE(sCore, nullptr);
    LuaState &lua = *sCore->GetLuaState();
    PluginManager *plugins = sCore->GetPluginManager();
    const std::string name = ::testing::UnitTest::GetInstance()->current_test_info()->name();
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / name;
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    {
        std::ofstream manifest(dir / "manifest.luau");
        manifest << "if core ~= nil or getfenv ~= nil or _G ~= nil then error('globals leaked') end\n"
                 << "return { identifier = 'empty-env@example.org', title = 'T' }";
    }

    auto *plugin = new Plugin(dir, sCore);
    ASSERT_EQ(plugins->Mount(plugin), Plugin::Response::Success);
    sol::environment env(lua, sol::create, lua.GetPluginGlobals());
    lua.SetEnvOwner(env, plugin);
    EXPECT_EQ(lua.GetEnvOwner(env).Owner, plugin);

    VirtualFileSystem *dataVfs = plugin->GetDataVfs();
    ASSERT_NE(dataVfs, nullptr);
    EXPECT_TRUE(std::filesystem::exists(sCore->GetUserDataDir() / NW_PATH_PLUGINDATA / "empty-env@example.org"));

    plugins->Unmount(plugin);
    EXPECT_EQ(lua.GetEnvOwner(env).Owner, nullptr);
    EXPECT_FALSE(lua.GetEnvOwner(env).Host);

    sCore->GetRegistry()->SetKeyValue("plugins.accepted_permissions", sol::lua_nil);
    std::filesystem::remove_all(dir);
    std::filesystem::remove_all(sCore->GetUserDataDir() / NW_PATH_PLUGINDATA / "empty-env@example.org");
}

namespace {
// Writes throwaway plugins, and puts the registry back when it's done.
class PluginLifecycle : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_NE(sCore, nullptr);
        mPlugins = sCore->GetPluginManager();
        mDir = std::filesystem::temp_directory_path() / (std::string("nw_life_") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
        std::filesystem::remove_all(mDir);
    }
    void TearDown() override {
        for (const char *id : { "life-user@example.org", "life-lib@example.org" }) {
            if (Plugin *plugin = mPlugins->GetPluginFromIdentifier(id))
                mPlugins->Unmount(plugin);
            std::filesystem::remove_all(sCore->GetUserDataDir() / NW_PATH_PLUGINDATA / id);
        }
        for (const char *key : { "plugins.accepted_permissions", "plugins.linked", "plugins.selected" })
            sCore->GetRegistry()->SetKeyValue(key, sol::lua_nil);
        std::error_code ec;
        std::filesystem::remove_all(mDir, ec);
    }
    std::filesystem::path Write(const std::string &name, const std::string &manifest, const std::string &main = "") {
        std::filesystem::create_directories(mDir / name);
        std::ofstream(mDir / name / "manifest.luau") << "return { identifier = 'life-" << name << "@example.org', title = 'T', autorun = { 'main.luau' }, " << manifest << " }";
        std::ofstream(mDir / name / "main.luau") << main;
        return mDir / name;
    }
    sol::object Global(const std::string &name) {
        return (*sCore->GetLuaState())[name];
    }

    PluginManager *mPlugins { nullptr };
    std::filesystem::path mDir;
};
}

TEST_F(PluginLifecycle, UnmountingRemovesWhatThePluginSetUp) {
    LuaState &state = *sCore->GetLuaState();
    HttpServer server(sCore, "LifeServer");
    state["LIFE_SERVER"] = &server;
    state["LIFE_SIGNAL"] = std::make_shared<LuaSignal>();
    const auto path = Write("user", "permissions = { 'NetServer' }", R"(
        _G.LIFE_COUNT = 0
        local module = require("plugin://life-user@example.org/module.luau")
        _G.LIFE_MODULE = module
        LIFE_SIGNAL:Connect(function() _G.LIFE_COUNT += 1 end)
        LIFE_SERVER.OnRequest:Connect(function() end)
        LIFE_SERVER:MountVolume("/", "/static")
        _G.LIFE_LATE = function() print("still safe to call") return plugin == nil and script == nil end
    )");
    std::filesystem::create_directories(path / "static");
    std::ofstream(path / "static" / "file.txt") << "hi";
    std::ofstream(path / "module.luau") << "return { Version = 1 }";

    std::string error;
    ASSERT_TRUE(mPlugins->Load(path, &error)) << error;
    RUN_LUA("LIFE_SIGNAL:Fire() return LIFE_COUNT")
    EXPECT_EQ(lua.GetLastResult().as<int>(), 1);
    EXPECT_TRUE(server.GetVfs()->EntryExists("/file.txt"));

    mPlugins->Unmount(mPlugins->GetPluginFromIdentifier("life-user@example.org"));
    {
        RUN_LUA("LIFE_SIGNAL:Fire() return LIFE_COUNT")
        EXPECT_EQ(lua.GetLastResult().as<int>(), 1);
    }
    {
        RUN_LUA("return LIFE_LATE()")
        EXPECT_TRUE(lua.GetLastResult().as<bool>());
    }
    EXPECT_FALSE(server.GetVfs()->EntryExists("/file.txt"));

    std::ofstream(path / "module.luau") << "return { Version = 2 }";
    ASSERT_TRUE(mPlugins->Load(path, &error)) << error;
    EXPECT_EQ(Global("LIFE_MODULE").as<sol::table>()["Version"].get<int>(), 2) << "the old module was still cached";
    mPlugins->Unmount(mPlugins->GetPluginFromIdentifier("life-user@example.org"));
    state["LIFE_SERVER"] = sol::lua_nil;
    state["LIFE_SIGNAL"] = sol::lua_nil;
}

TEST_F(PluginLifecycle, DependenciesAreRequiredAndReloadTogether) {
    const auto lib = Write("lib", "version = 'v1.1'", "_G.LIFE_LOG = (_G.LIFE_LOG or '') .. 'lib '");
    const auto user = Write("user", "dependencies = { { identifier = 'life-lib@example.org', min_version = 'v1.1' } }", "_G.LIFE_LOG = _G.LIFE_LOG .. 'user '");
    std::string error;
    EXPECT_FALSE(mPlugins->Load(user, &error));
    EXPECT_NE(error.find("life-lib@example.org"), std::string::npos) << error;

    error.clear();
    ASSERT_TRUE(mPlugins->Load(lib, &error)) << error;
    ASSERT_TRUE(mPlugins->Load(user, &error)) << error;
    Plugin *mounted = mPlugins->GetPluginFromIdentifier("life-lib@example.org");
    ASSERT_EQ(mPlugins->GetDependents("life-lib@example.org").size(), 1u);
    ASSERT_TRUE(mPlugins->Reload(mounted, &error)) << error;
    EXPECT_EQ(Global("LIFE_LOG").as<std::string>(), "lib user lib user ");

    // A broken manifest leaves the running copy alone.
    std::ofstream(lib / "manifest.luau") << "return {";
    EXPECT_FALSE(mPlugins->Reload(mPlugins->GetPluginFromIdentifier("life-lib@example.org"), &error));
    EXPECT_TRUE(mPlugins->IsPluginMounted("life-lib@example.org"));
    EXPECT_TRUE(mPlugins->IsPluginMounted("life-user@example.org"));
}

TEST_F(PluginLifecycle, SelectedPluginsLoadAfterWhatTheyNeed) {
    const auto lib = Write("lib", "");
    const auto user = Write("user", "dependencies = { 'life-lib@example.org' }");
    for (const auto &path : { user, lib }) {
        ASSERT_TRUE(mPlugins->LinkPlugin(path));
        EXPECT_TRUE(mPlugins->IsPluginLinked(path));
        mPlugins->SetPluginSelected(mPlugins->GetSelectionName(path), true);
    }
    mPlugins->MountPlugins();
    EXPECT_TRUE(mPlugins->IsPluginMounted("life-user@example.org"));

    mPlugins->UnlinkPlugin(lib);
    EXPECT_FALSE(mPlugins->IsPluginLinked(lib));
    EXPECT_EQ(sCore->GetRegistry()->GetKeyValue<sol::table>("plugins.selected")->size(), 1u);
}

TEST_F(PluginLifecycle, AFolderNamedPrivPluginsIsNotBuiltIn) {
    const auto path = Write("priv-plugins/user", "permissions = { 'Database' }");
    std::ofstream(path / "manifest.luau") << "return { identifier = 'life-user@example.org', title = 'T' }";
    EXPECT_FALSE(Plugin(path, sCore).IsPrivileged());
}

TEST_F(PluginLifecycle, WritableDatabasesFollowTheirVersion) {
    const auto path = Write("user", "databases = { { url = 'game.nwdb', required = true, writable = true } }");
    { EmuDb db((path / "game.nwdb").string(), true); ASSERT_FALSE(db.Fail()); }
    std::string error;
    ASSERT_TRUE(mPlugins->Load(path, &error)) << error;
    const std::string url = "plugin://life-user@example.org/game.nwdb";
    EmuDb *mounted = sCore->GetEmuDbManager()->GetDbFromSourceUrl(url);
    ASSERT_NE(mounted, nullptr);
    mounted->SetTitle("Player's own");

    std::filesystem::create_directories(path / "steps");
    std::ofstream(path / "steps" / "2.sql") << "CREATE TABLE Coins (UserId INTEGER);";
    std::ofstream(path / "manifest.luau") << "return { identifier = 'life-user@example.org', title = 'T', databases = { { url = 'game.nwdb', required = true, writable = true, version = 2, migrations = 'steps' } } }";
    ASSERT_TRUE(mPlugins->Reload(mPlugins->GetPluginFromIdentifier("life-user@example.org"), &error)) << error;
    mounted = sCore->GetEmuDbManager()->GetDbFromSourceUrl(url);
    ASSERT_NE(mounted, nullptr);
    EXPECT_EQ(mounted->GetTitle(), "Player's own");
    bool failed = false;
    mounted->Query("SELECT * FROM Coins;", &failed);
    EXPECT_FALSE(failed);

    mPlugins->Unmount(mPlugins->GetPluginFromIdentifier("life-user@example.org"));
    EXPECT_EQ(sCore->GetEmuDbManager()->GetDbFromSourceUrl(url), nullptr);
}

TEST(Lua, LhpEchoesLongBracketsVerbatim) {
    RUN_LUA("return lhp.Render(\"a]]b[=====[c]=====]d]\")")
    EXPECT_EQ("a]]b[=====[c]=====]d]", lua.GetLastResult().as<std::string>());
}

TEST(Database, Open) {
    sEmuDb = new EmuDb(":memory:");
    EXPECT_EQ(false, sEmuDb->Fail());
}

TEST(Database, AddBlob) {
    SqlDb::Response res = sEmuDb->AddBlob({'t', 'e', 's', 't', '\0'});
    EXPECT_EQ(SqlDb::Response::Success, res)
        << "Failed to insert a row in the BlobStorage table. Check the quality of the EmuDb::AddBlob() function.";
}

TEST(Database, AddAsset) {
    SqlDb::Response res = sEmuDb->AddItem(ItemType::Asset, {
        {"Id", 1},
        {"Name", "Test"},
        {"Description", "Test Description"},
        {"Type", static_cast<int>(Roblox::AssetType::Model)}
    });
    EXPECT_EQ(SqlDb::Response::Success, res)
        << "Failed to insert a row in the Asset table with an ID of 1. Check the quality of the EmuDb::AddItem() function.";
}

TEST(Database, UpdateAsset) {
    SqlDb::Response res = sEmuDb->UpdateItem(ItemType::Asset, 1, {
        {"Name", "My New Test Name"},
        {"Description", "My New Test Description"},
        {"Type", static_cast<int>(Roblox::AssetType::Place)}
    });
    EXPECT_EQ(SqlDb::Response::Success, res)
        << "Failed to update a few columns for asset ID 1. Check the quality of the EmuDb::UpdateItem() function.";
}

TEST(Database, AttachDataToAsset) {
    SqlDb::Response res = sEmuDb->AttachDataToAsset(1, 0, {'h', 'e', 'l', 'l', 'o', '\0'});
    EXPECT_EQ(SqlDb::Response::Success, res)
        << "Failed to add data for asset ID 1. Check the quality of the EmuDb::AttachDataToAsset() function.";
}

TEST(Database, UpdateAttachDataToAsset) {
    SqlDb::Response res = sEmuDb->AttachDataToAsset(1, 0, {'n', 'e', 'w', ' ', 'h', 'e', 'l', 'l', 'o', '\0'});
    EXPECT_EQ(SqlDb::Response::Success, res)
        << "Failed to update the data for asset ID 1. Check the quality of the EmuDb::AttachDataToAsset() function.";
}

TEST(Database, AttachHistoricalDataToAsset) {
    SqlDb::Response res = sEmuDb->AttachHistoricalDataToAsset(1, {
        {"Sales", 10},
        {"Favorites", 5},
    });
    EXPECT_EQ(SqlDb::Response::Success, res)
        << "Failed to attach historical data to asset ID 1.";

    // Attaching again should upsert (ON CONFLICT) rather than fail on the primary key.
    res = sEmuDb->AttachHistoricalDataToAsset(1, {{"Sales", 20}});
    EXPECT_EQ(SqlDb::Response::Success, res)
        << "Failed to upsert historical data for asset ID 1.";
}

TEST(Database, DetachHistoricalDataFromAsset) {
    // A non-empty row blanks just the named columns and keeps the record.
    SqlDb::Response res = sEmuDb->DetachHistoricalDataFromAsset(1, {{"Favorites", 0}});
    EXPECT_EQ(SqlDb::Response::Success, res)
        << "Failed to clear a historical column for asset ID 1.";

    // An empty row removes the whole record.
    res = sEmuDb->DetachHistoricalDataFromAsset(1, {});
    EXPECT_EQ(SqlDb::Response::Success, res)
        << "Failed to remove historical data for asset ID 1.";

    // The record is gone, so removing it again reports NotFound.
    res = sEmuDb->DetachHistoricalDataFromAsset(1, {});
    EXPECT_EQ(SqlDb::Response::NotFound, res)
        << "Removing already-removed historical data should report NotFound.";
}

TEST(Database, AttachMicrotransactionDataToAsset) {
    SqlDb::Response res = sEmuDb->AttachMicrotransactionDataToAsset(1, {
        {"CurrencyType", 1},
        {"Price", 25},
    });
    EXPECT_EQ(SqlDb::Response::Success, res)
        << "Failed to attach microtransaction data to asset ID 1.";
}

TEST(Database, AddAndRemoveAssetToBundle) {
    SqlDb::Response res = sEmuDb->AddAssetToBundle(100, 1);
    EXPECT_EQ(SqlDb::Response::Success, res)
        << "Failed to add asset 1 to bundle 100.";

    // Re-linking the same pair is a no-op.
    res = sEmuDb->AddAssetToBundle(100, 1);
    EXPECT_EQ(SqlDb::Response::DidNothing, res)
        << "Re-adding asset 1 to bundle 100 should do nothing.";

    res = sEmuDb->RemoveAssetFromBundle(100, 1);
    EXPECT_EQ(SqlDb::Response::Success, res)
        << "Failed to remove asset 1 from bundle 100.";

    // Removing a link that isn't there reports NotFound.
    res = sEmuDb->RemoveAssetFromBundle(100, 1);
    EXPECT_EQ(SqlDb::Response::NotFound, res)
        << "Removing a non-existent bundle link should report NotFound.";
}

TEST(Database, AddAndRemoveThumbnailFromPlace) {
    SqlDb::Response res = sEmuDb->AddThumbnailToPlace(1, 1);
    EXPECT_EQ(SqlDb::Response::Success, res)
        << "Failed to add a thumbnail to place 1.";

    res = sEmuDb->AddThumbnailToPlace(1, 1);
    EXPECT_EQ(SqlDb::Response::DidNothing, res)
        << "Re-adding the same place thumbnail should do nothing.";

    res = sEmuDb->RemoveThumbnailFromPlace(1, 1);
    EXPECT_EQ(SqlDb::Response::Success, res)
        << "Failed to remove a thumbnail from place 1.";
}

TEST(Database, DetachDataFromAsset) {
    // Asset 1 has data versions 1 and 2 attached above; drop version 1 explicitly.
    SqlDb::Response res = sEmuDb->DetachDataFromAsset(1, 1);
    EXPECT_EQ(SqlDb::Response::Success, res)
        << "Failed to detach data version 1 from asset ID 1.";

    // Version 1 is gone now, so detaching it again reports NotFound.
    res = sEmuDb->DetachDataFromAsset(1, 1);
    EXPECT_EQ(SqlDb::Response::NotFound, res)
        << "Detaching an already-removed version should report NotFound.";
}

TEST(Database, RenderThumbnailForAsset) {
    // Whether asset 1 renders depends on what the shared fixture holds, but it exists, so the
    // answer is never NotFound; a missing asset always is.
    EXPECT_NE(SqlDb::Response::NotFound, sEmuDb->RenderThumbnailForAsset(1));
    EXPECT_EQ(SqlDb::Response::NotFound, sEmuDb->RenderThumbnailForAsset(999999))
        << "RenderThumbnailForAsset should report NotFound for a missing asset.";
}

TEST(Database, RetrieveAssetDataHashSelectsVersionWithoutLoadingBlob) {
    EmuDb db(":memory:");
    ASSERT_FALSE(db.Fail());
    ASSERT_EQ(SqlDb::Response::Success,
              db.AddItem(ItemType::User, {{"Id", 700}, {"Name", "HashOwner"}}));
    ASSERT_EQ(SqlDb::Response::Success, db.AddItem(ItemType::Asset, {
        {"Id", 701}, {"Name", "Hashed Place"},
        {"Type", static_cast<int>(Roblox::AssetType::Place)}, {"UserId", 700}
    }));
    ASSERT_EQ(SqlDb::Response::Success,
              db.AttachDataToAsset(701, 1, {'o', 'n', 'e'}));
    ASSERT_EQ(SqlDb::Response::Success,
              db.AttachDataToAsset(701, 2, {'t', 'w', 'o'}));

    std::string versionOne;
    std::string versionTwo;
    std::string latest;
    EXPECT_EQ(SqlDb::Response::Success,
              db.RetrieveAssetDataHash(701, 1, &versionOne));
    EXPECT_EQ(SqlDb::Response::Success,
              db.RetrieveAssetDataHash(701, 2, &versionTwo));
    EXPECT_EQ(SqlDb::Response::Success,
              db.RetrieveAssetDataHash(701, 0, &latest));
    EXPECT_EQ(64u, versionOne.size());
    EXPECT_EQ(64u, versionTwo.size());
    EXPECT_NE(versionOne, versionTwo);
    EXPECT_EQ(versionTwo, latest);

    EXPECT_EQ(SqlDb::Response::MissingBlob,
              db.RetrieveAssetDataHash(701, 3, &latest));
    EXPECT_EQ(SqlDb::Response::NotFound,
              db.RetrieveAssetDataHash(999999, 0, &latest));
    EXPECT_EQ(SqlDb::Response::Misuse,
              db.RetrieveAssetDataHash(701, 0, nullptr));
}

TEST(Database, UniversePlaceMapping) {
    // Self-contained DB so this test doesn't depend on the shared sEmuDb's state/order. This covers
    // the lookups behind the /universes/v1/places/{id}/universe, /v1/games and place-details handlers.
    EmuDb db(":memory:");
    ASSERT_EQ(false, db.Fail());

    ASSERT_EQ(SqlDb::Response::Success, db.AddItem(ItemType::User, {
        {"Id", 99}, {"Name", "Hattozo"}
    }));
    ASSERT_EQ(SqlDb::Response::Success, db.AddItem(ItemType::Asset, {
        {"Id", 1818}, {"Name", "My Place"}, {"Type", static_cast<int>(Roblox::AssetType::Place)}, {"UserId", 99}
    }));
    ASSERT_EQ(SqlDb::Response::Success, db.AddItem(ItemType::Asset, {
        {"Id", 2020}, {"Name", "Other Place"}, {"Type", static_cast<int>(Roblox::AssetType::Place)}, {"UserId", 99}
    }));
    // Universe 8 reaches its place both ways (junction row + StartPlaceId); universe 9 only via StartPlaceId.
    ASSERT_EQ(SqlDb::Response::Success, db.AddItem(ItemType::Universe, {
        {"Id", 8}, {"Name", "My Game"}, {"StartPlaceId", 1818}, {"UserId", 99}
    }));
    ASSERT_EQ(SqlDb::Response::Success, db.AddItem(ItemType::Universe, {
        {"Id", 9}, {"Name", "Other Game"}, {"StartPlaceId", 2020}, {"UserId", 99}
    }));
    ASSERT_EQ(true, db.ExecStatement("INSERT INTO UniversePlace (Id, PlaceId) VALUES (8, 1818);"));

    // place -> universe, via the junction table and via StartPlaceId
    auto viaJunction = db.GetUniverseIdForPlace(1818);
    ASSERT_TRUE(viaJunction.has_value());
    EXPECT_EQ(8, viaJunction.value()) << "Place 1818 should resolve to universe 8 (UniversePlace link).";

    auto viaStartPlace = db.GetUniverseIdForPlace(2020);
    ASSERT_TRUE(viaStartPlace.has_value());
    EXPECT_EQ(9, viaStartPlace.value()) << "Place 2020 should resolve to universe 9 (Universe.StartPlaceId).";

    // universe -> root place
    auto rootPlace = db.GetStartPlaceIdForUniverse(8);
    ASSERT_TRUE(rootPlace.has_value());
    EXPECT_EQ(1818, rootPlace.value());
    
    EXPECT_EQ(true, db.GetUniverseVoiceChatEnabled(8).value_or(false));
    ASSERT_TRUE(db.ExecStatement(
        "INSERT INTO UniverseMisc (Id, VoiceChatEnabled) VALUES (8, 0);"));
    EXPECT_EQ(false, db.GetUniverseVoiceChatEnabled(8).value_or(true));

    // names and creator
    EXPECT_EQ("My Game", db.GetItemName(ItemType::Universe, 8).value_or(""));
    EXPECT_EQ("My Place", db.GetItemName(ItemType::Asset, 1818).value_or(""));
    EXPECT_EQ("Hattozo", db.GetItemName(ItemType::User, 99).value_or(""));
    EXPECT_EQ(99, db.GetCreatorUserId(ItemType::Universe, 8).value_or(-1));
    EXPECT_EQ(99, db.GetCreatorUserId(ItemType::Asset, 2020).value_or(-1));

    // misses return nullopt rather than a bogus value
    EXPECT_FALSE(db.GetUniverseIdForPlace(424242).has_value());
    EXPECT_FALSE(db.GetStartPlaceIdForUniverse(424242).has_value());
    EXPECT_FALSE(db.GetUniverseVoiceChatEnabled(424242).has_value());
    EXPECT_FALSE(db.GetItemName(ItemType::Universe, 424242).has_value());
}

TEST(Database, ToolboxAssetSearch) {
    // Backs the toolbox-service search/details and the legacy /IDE/Toolbox endpoints.
    EmuDb db(":memory:");
    ASSERT_EQ(false, db.Fail());

    ASSERT_EQ(SqlDb::Response::Success, db.AddItem(ItemType::User, {{"Id", 99}, {"Name", "Hattozo"}}));
    ASSERT_EQ(SqlDb::Response::Success, db.AddItem(ItemType::Asset, {
        {"Id", 101}, {"Name", "Cool Car"}, {"Description", "vroom"},
        {"Type", static_cast<int>(Roblox::AssetType::Model)}, {"UserId", 99}, {"Created", 1420070400},
        {"Public", true}, {"MinimumMembershipLevel", 1}, {"ContentRatingTypeId", 2}
    }));
    ASSERT_EQ(SqlDb::Response::Success, db.AddItem(ItemType::Asset, {
        {"Id", 102}, {"Name", "Cool Sound"}, {"Type", static_cast<int>(Roblox::AssetType::Audio)}, {"UserId", 99}
    }));
    ASSERT_EQ(SqlDb::Response::Success, db.AddItem(ItemType::Asset, {
        {"Id", 103}, {"Name", "Cooler Car"}, {"Type", static_cast<int>(Roblox::AssetType::Model)}, {"UserId", 99}
    }));

    // type filter: only the two Models, newest id first
    std::vector<int64_t> models = db.SearchAssetIds(Roblox::AssetType::Model, "", 30, 0);
    ASSERT_EQ(2u, models.size());
    EXPECT_EQ(103, models[0]);
    EXPECT_EQ(101, models[1]);

    // keyword filter narrows within the type
    std::vector<int64_t> cooler = db.SearchAssetIds(Roblox::AssetType::Model, "Cooler", 30, 0);
    ASSERT_EQ(1u, cooler.size());
    EXPECT_EQ(103, cooler[0]);

    // a different type doesn't bleed in
    std::vector<int64_t> audio = db.SearchAssetIds(Roblox::AssetType::Audio, "", 30, 0);
    ASSERT_EQ(1u, audio.size());
    EXPECT_EQ(102, audio[0]);

    // limit is honored
    EXPECT_EQ(1u, db.SearchAssetIds(Roblox::AssetType::Model, "", 1, 0).size());

    // summary fields
    auto summary = db.GetAssetSummary(101);
    ASSERT_TRUE(summary.has_value());
    EXPECT_EQ("Cool Car", summary->Name);
    EXPECT_EQ("vroom", summary->Description);
    EXPECT_EQ(static_cast<int>(Roblox::AssetType::Model), summary->Type);
    ASSERT_TRUE(summary->UserId.has_value());
    EXPECT_EQ(99, summary->UserId.value());
    EXPECT_EQ(1420070400, summary->Created);

    ASSERT_EQ(SqlDb::Response::Success, db.AttachHistoricalDataToAsset(101, {
        {"IsNew", true}, {"Sales", 25}
    }));
    ASSERT_EQ(SqlDb::Response::Success, db.AttachMicrotransactionDataToAsset(101, {
        {"CurrencyType", static_cast<int>(Roblox::CurrencyType::Robux)}, {"Price", 10},
        {"LimitedType", static_cast<int>(Roblox::LimitedType::Limited)}, {"Remaining", 5}
    }));

    auto product = db.GetAssetProductInfo(101);
    ASSERT_TRUE(product.has_value());
    EXPECT_EQ("Cool Car", product->Summary.Name);
    EXPECT_TRUE(product->Public);
    EXPECT_TRUE(product->IsNew);
    EXPECT_EQ(25, product->Sales);
    EXPECT_EQ(static_cast<int>(Roblox::CurrencyType::Robux), product->CurrencyType.value_or(-1));
    EXPECT_EQ(10, product->Price.value_or(-1));
    EXPECT_EQ(static_cast<int>(Roblox::LimitedType::Limited), product->LimitedType);
    EXPECT_EQ(5, product->Remaining.value_or(-1));
    EXPECT_EQ(1, product->MinimumMembershipLevel);
    EXPECT_EQ(2, product->ContentRatingTypeId);

    EXPECT_FALSE(db.GetAssetSummary(999999).has_value());
    EXPECT_FALSE(db.GetAssetProductInfo(999999).has_value());
}

TEST(Database, PlaceThumbnailRetrieval) {
    EmuDb db(":memory:");
    ASSERT_EQ(false, db.Fail());

    ASSERT_EQ(SqlDb::Response::Success, db.AddItem(ItemType::Asset, {
        {"Id", 1818}, {"Name", "My Place"}, {"Type", static_cast<int>(Roblox::AssetType::Place)}
    }));
    ASSERT_EQ(SqlDb::Response::Success, db.AddItem(ItemType::Asset, {
        {"Id", 2001}, {"Name", "Game Thumbnail"}, {"Type", static_cast<int>(Roblox::AssetType::Image)}
    }));

    const std::vector<unsigned char> placeholder = {1, 2, 3};
    const std::vector<unsigned char> carousel = {4, 5, 6, 7};
    ASSERT_EQ(SqlDb::Response::Success, db.AddPlaceholderThumbnailToPlace(1818, placeholder));
    ASSERT_EQ(SqlDb::Response::Success, db.AttachDataToAsset(2001, 1, carousel));
    ASSERT_EQ(SqlDb::Response::Success, db.AddThumbnailToPlace(1818, 2001));

    // A creator-supplied carousel takes precedence over the wide Roblox default.
    EXPECT_EQ(carousel, db.RetrievePlaceThumbnailData(1818));
    EXPECT_TRUE(db.RetrievePlaceThumbnailData(999999).empty());
}

TEST(Database, DeleteAsset) {
    // Counts rows from a single-column COUNT(*) query against the shared fixture database.
    auto count = [](const std::string &sql) -> int64_t {
        Statement stmt = sEmuDb->PrepareStatement(sql);
        if (stmt.Fail() || stmt.Step() != SQLITE_ROW) return -1;
        return stmt.GetInt64FromColumnIndex(0);
    };

    // Earlier tests attached data to asset 1, so it owns AssetData version(s) and a blob. Capture
    // the blob hash before deleting so we can confirm it gets garbage-collected too.
    Statement hashStmt = sEmuDb->PrepareStatement("SELECT DataHash FROM AssetData WHERE Id = 1 LIMIT 1;");
    ASSERT_EQ(SQLITE_ROW, hashStmt.Step()) << "Asset 1 should have AssetData before deletion.";
    std::string blobHash = hashStmt.GetStringFromColumnIndex(0);
    EXPECT_GT(count("SELECT COUNT(*) FROM AssetData WHERE Id = 1;"), 0);
    EXPECT_EQ(1, count("SELECT COUNT(*) FROM BlobStorage WHERE Hash = '" + blobHash + "';"));

    SqlDb::Response res = sEmuDb->DeleteItem(ItemType::Asset, 1);
    EXPECT_EQ(SqlDb::Response::Success, res)
        << "Failed to delete the data for asset ID 1. Check the quality of the EmuDb::DeleteItem() function.";

    // The parent row and its dependent AssetData rows must be gone, and the now-unreferenced blob
    // must have been garbage-collected.
    EXPECT_EQ(0, count("SELECT COUNT(*) FROM Asset WHERE Id = 1;"))
        << "DeleteItem left the parent Asset row behind.";
    EXPECT_EQ(0, count("SELECT COUNT(*) FROM AssetData WHERE Id = 1;"))
        << "DeleteItem did not cascade to the AssetData rows.";
    EXPECT_EQ(0, count("SELECT COUNT(*) FROM BlobStorage WHERE Hash = '" + blobHash + "';"))
        << "DeleteItem did not garbage-collect the orphaned blob.";
}

TEST(Database, Close) {
    delete sEmuDb;
}

TEST(Auth, PasswordHashRoundTrip) {
    std::vector<unsigned char> salt(AuthUtil::kSaltLength, 0xAB);
    std::string hash = AuthUtil::HashPassword("correcthorse", salt);
    ASSERT_FALSE(hash.empty()) << "HashPassword returned empty; Argon2id derivation failed.";

    std::string saltHex = AuthUtil::ToHex(salt.data(), salt.size());
    EXPECT_TRUE(AuthUtil::VerifyPassword("correcthorse", saltHex, hash))
        << "VerifyPassword rejected the correct password.";
    EXPECT_FALSE(AuthUtil::VerifyPassword("wrongpassword", saltHex, hash))
        << "VerifyPassword accepted an incorrect password.";
}

TEST(Auth, GuestTicketRoundTrip) {
    AuthUtil::SessionUser guest = AuthUtil::MakeGuestUser();
    EXPECT_TRUE(guest.isGuest);
    EXPECT_LT(guest.id, 0) << "Guests must have a negative id so they never collide with real accounts.";

    std::string ticket = AuthUtil::EncodeGuestTicket(guest);
    auto decoded = AuthUtil::DecodeGuestTicket(ticket);
    ASSERT_TRUE(decoded.has_value()) << "A guest ticket should decode back to a guest.";
    EXPECT_EQ(guest.id, decoded->id);
    EXPECT_EQ(guest.displayName, decoded->displayName);
    EXPECT_TRUE(decoded->isGuest);

    // A real (non-guest) ticket must not be mistaken for a guest.
    EXPECT_FALSE(AuthUtil::DecodeGuestTicket("deadbeef").has_value());
}

TEST(Auth, Base64UrlRoundTrip) {
    for (const std::string &s : {std::string(""), std::string("a"), std::string("ab"), std::string("abc"),
                                 std::string("alice@masterA.example"), std::string("join\nalice@a\nb\nnonce"),
                                 std::string("\x00\x01\x02\xff", 4)}) {
        std::string encoded = AuthUtil::Base64UrlEncode(s);
        EXPECT_EQ(encoded.find('='), std::string::npos) << "base64url must not emit padding.";
        auto decoded = AuthUtil::Base64UrlDecode(encoded);
        ASSERT_TRUE(decoded.has_value());
        EXPECT_EQ(*decoded, s);
    }
    EXPECT_FALSE(AuthUtil::Base64UrlDecode("has spaces").has_value()) << "invalid chars must fail to decode";
}

TEST(Auth, FederatedTicketRoundTrip) {
    AuthUtil::SessionUser user;
    user.id = 1000012345;                 // OnlineUserId range is [1e9, 2^53)
    user.name = "alice@masterA.example";
    user.displayName = "alice";
    user.isFederated = true;

    std::string ticket = AuthUtil::EncodeFederatedTicket(user);
    auto decoded = AuthUtil::DecodeFederatedTicket(ticket);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded->id, user.id);
    EXPECT_EQ(decoded->name, user.name);
    EXPECT_EQ(decoded->displayName, user.displayName);
    EXPECT_TRUE(decoded->isFederated);
    EXPECT_FALSE(decoded->isGuest);

    // A federated ticket carries a positive id, so it must never decode as a guest, and vice-versa.
    EXPECT_FALSE(AuthUtil::DecodeGuestTicket(ticket).has_value());
    EXPECT_FALSE(AuthUtil::DecodeFederatedTicket(AuthUtil::EncodeGuestTicket(AuthUtil::MakeGuestUser())).has_value());
    EXPECT_FALSE(AuthUtil::DecodeFederatedTicket("deadbeef").has_value());
    EXPECT_FALSE(AuthUtil::DecodeFederatedTicket("fed:notanumber:aa:bb").has_value());
}

TEST(Auth, LocalPlayerTakesPrimaryAccountName) {
    ASSERT_NE(sCore, nullptr);
    Registry *reg = sCore->GetRegistry();
    const std::string savedPrimary = reg->GetKeyValue<std::string>("emu.primary_server").value_or("");

    MasterKeychain keychain(reg);
    Account account {};
    account.Id = 1000012345;
    account.Name = "alice@peer2.test";
    account.DisplayName = "Alice";
    account.Url = "http://127.0.0.1:8100";
    keychain.AddOrUpdateAccount(account);

    reg->SetKeyValue<std::string>("emu.primary_server", "");
    const AuthUtil::SessionUser offline = AuthUtil::LocalPlayer(reg, &keychain);
    EXPECT_EQ(offline.name, reg->GetKeyValue<std::string>("user.name").value_or("Player"));

    reg->SetKeyValue<std::string>("emu.primary_server", "http://127.0.0.1:8100/");
    const AuthUtil::SessionUser online = AuthUtil::LocalPlayer(reg, &keychain);
    EXPECT_EQ(online.name, "alice");
    EXPECT_EQ(online.displayName, "Alice");
    EXPECT_EQ(online.id, offline.id);

    reg->SetKeyValue<std::string>("emu.primary_server", "http://127.0.0.1:9999");
    EXPECT_EQ(AuthUtil::LocalPlayer(reg, &keychain).name, offline.name);

    reg->SetKeyValue<std::string>("emu.primary_server", "http://127.0.0.1:8100");
    AuthUtil::SessionUser bob;
    bob.id = 7;
    bob.name = "bob";
    bob.displayName = "Bobby";
    const AuthUtil::SessionUser onEmulator = AuthUtil::LocalPlayer(reg, &keychain, true, &bob);
    EXPECT_EQ(onEmulator.name, "bob");
    EXPECT_EQ(onEmulator.displayName, "Bobby");
    EXPECT_EQ(onEmulator.id, offline.id);
    // An emulator primary never falls back to a master account kept for the same address.
    EXPECT_EQ(AuthUtil::LocalPlayer(reg, &keychain, true, nullptr).name, offline.name);

    reg->SetKeyValue<std::string>("emu.primary_server", savedPrimary);
}

TEST(Auth, PrimaryUrlHost) {
    EXPECT_EQ(ServerEmulator::UrlHost("https://example.com"), "example.com");
    EXPECT_EQ(ServerEmulator::UrlHost("http://127.0.0.1:8097/"), "127.0.0.1");
    EXPECT_EQ(ServerEmulator::UrlHost("http://user@host.test:80/path?q=1"), "host.test");
    EXPECT_EQ(ServerEmulator::UrlHost("https://[::1]:53640"), "::1");
    EXPECT_EQ(ServerEmulator::UrlHost("example.com:8080"), "example.com");
}

TEST(Auth, ResolveSessionUser) {
    EmuDb db(":memory:");
    ASSERT_FALSE(db.Fail());
    ASSERT_EQ(SqlDb::Response::Success, db.AddItem(ItemType::User, {
        {"Id", 1000}, {"Name", "alice"}, {"DisplayName", "Alice"}
    }));
    ASSERT_TRUE(db.ExecStatement("INSERT INTO LoginSession (Token, UserId) VALUES ('tok-alice', 1000);"));

    auto user = AuthUtil::ResolveSessionUser(&db, "tok-alice");
    ASSERT_TRUE(user.has_value()) << "A valid session token should resolve to its user.";
    EXPECT_EQ(1000, user->id);
    EXPECT_EQ("alice", user->name);
    EXPECT_EQ("Alice", user->displayName);

    EXPECT_FALSE(AuthUtil::ResolveSessionUser(&db, "nope").has_value())
        << "An unknown token must not resolve to a user.";
    EXPECT_FALSE(AuthUtil::ResolveSessionUser(&db, "").has_value())
        << "An empty token must not resolve to a user.";
}

TEST(Auth, AuthTicketMintRedeemSingleUse) {
    EmuDb db(":memory:");
    ASSERT_FALSE(db.Fail());
    ASSERT_EQ(SqlDb::Response::Success, db.AddItem(ItemType::User, {
        {"Id", 2000}, {"Name", "bob"}, {"DisplayName", "Bob"}
    }));

    std::string ticket = AuthUtil::MintAuthTicket(&db, 2000, 1818);
    ASSERT_FALSE(ticket.empty()) << "MintAuthTicket should return a ticket string.";

    auto first = AuthUtil::RedeemAuthTicket(&db, ticket, 120);
    ASSERT_TRUE(first.has_value()) << "A fresh ticket should redeem successfully.";
    EXPECT_EQ(2000, first->id);
    EXPECT_EQ("bob", first->name);

    // Single-use: a second redeem of the same ticket must fail.
    EXPECT_FALSE(AuthUtil::RedeemAuthTicket(&db, ticket, 120).has_value())
        << "A ticket must not be redeemable twice.";
}

TEST(Auth, AuthTicketExpiry) {
    EmuDb db(":memory:");
    ASSERT_FALSE(db.Fail());
    ASSERT_EQ(SqlDb::Response::Success, db.AddItem(ItemType::User, {
        {"Id", 3000}, {"Name", "carol"}, {"DisplayName", "Carol"}
    }));

    std::string ticket = AuthUtil::MintAuthTicket(&db, 3000, 0);
    ASSERT_FALSE(ticket.empty());

    // A TTL of 0 means the ticket is already expired (age is never < 0), so redeem must fail.
    EXPECT_FALSE(AuthUtil::RedeemAuthTicket(&db, ticket, 0).has_value())
        << "An expired ticket (ttl=0) must not redeem.";
    // ...and having failed the age check, it is still unredeemed, so a valid TTL still works.
    EXPECT_TRUE(AuthUtil::RedeemAuthTicket(&db, ticket, 120).has_value())
        << "A ticket that only failed the age check should still be redeemable within TTL.";
}

TEST(Auth, CreateLoginSession) {
    EmuDb db(":memory:");
    ASSERT_FALSE(db.Fail());
    ASSERT_EQ(SqlDb::Response::Success, db.AddItem(ItemType::User, {
        {"Id", 4000}, {"Name", "dave"}, {"DisplayName", "Dave"}
    }));

    std::string token = AuthUtil::CreateLoginSession(&db, 4000, "127.0.0.1", "UnitTest");
    ASSERT_FALSE(token.empty()) << "CreateLoginSession should return a session token.";

    auto user = AuthUtil::ResolveSessionUser(&db, token);
    ASSERT_TRUE(user.has_value()) << "The created session must resolve back to its user.";
    EXPECT_EQ(4000, user->id);
    EXPECT_EQ("dave", user->name);
}

TEST(Auth, SessionTtlAndReap) {
    EmuDb db(":memory:");
    ASSERT_FALSE(db.Fail());
    ASSERT_EQ(SqlDb::Response::Success, db.AddItem(ItemType::User, {
        {"Id", 5000}, {"Name", "frank"}, {"DisplayName", "Frank"}
    }));

    std::string token = AuthUtil::CreateLoginSession(&db, 5000, "127.0.0.1", "UnitTest");
    ASSERT_FALSE(token.empty());

    // Backdate the session so it looks idle for 100s.
    Statement age = db.PrepareStatement("UPDATE LoginSession SET LastUsedTimestamp = unixepoch() - 100 WHERE Token = ?;");
    age.Bind(1, token);
    ASSERT_EQ(SQLITE_DONE, age.Step());

    // A 50s TTL treats a 100s-idle session as expired; TTL 0 (disabled) still resolves it.
    EXPECT_FALSE(AuthUtil::ResolveSessionUser(&db, token, 50).has_value()) << "idle > TTL must not resolve.";
    EXPECT_EQ(0, AuthUtil::ReapExpiredSessions(&db, 0)) << "ttl 0 reaps nothing.";
    EXPECT_EQ(1, AuthUtil::ReapExpiredSessions(&db, 50)) << "the expired session should be reaped.";
    EXPECT_FALSE(AuthUtil::ResolveSessionUser(&db, token, 0).has_value()) << "reaped session is gone.";

    // A fresh session resolves within the TTL and isn't reaped.
    std::string fresh = AuthUtil::CreateLoginSession(&db, 5000, "127.0.0.1", "UnitTest");
    ASSERT_FALSE(fresh.empty());
    EXPECT_TRUE(AuthUtil::ResolveSessionUser(&db, fresh, 50).has_value());
    EXPECT_EQ(0, AuthUtil::ReapExpiredSessions(&db, 50));
}

TEST(Keychain, AccountJsonRoundTrip) {
    // url + display_name must survive a serialize/deserialize round-trip (needed for master/emu accounts).
    Account acc {};
    acc.Id = 12345;
    acc.Name = "alice@a";
    acc.DisplayName = "Alice";
    acc.Token = "sess-token";
    acc.Url = "http://a:8090";
    acc.ExpireTimestamp = -1;

    nlohmann::json j = Keychain::AccStructToJson(acc);
    Account back = Keychain::AccJsonToStruct(j);
    EXPECT_EQ(12345, back.Id);
    EXPECT_EQ("alice@a", back.Name);
    EXPECT_EQ("Alice", back.DisplayName);
    EXPECT_EQ("sess-token", back.Token);
    EXPECT_EQ("http://a:8090", back.Url);
    EXPECT_EQ(-1, back.ExpireTimestamp);

    // A legacy record predating url/display_name decodes with empty defaults instead of throwing.
    nlohmann::json legacy = {{"id", 7}, {"name", "bob"}, {"token", "t"}, {"expire_timestamp", -1}};
    Account l = Keychain::AccJsonToStruct(legacy);
    EXPECT_EQ(7, l.Id);
    EXPECT_EQ("bob", l.Name);
    EXPECT_TRUE(l.Url.empty());
    EXPECT_TRUE(l.DisplayName.empty());
}

TEST(Auth, InviteKeys) {
    EmuDb db(":memory:");
    ASSERT_FALSE(db.Fail());
    EXPECT_EQ(AuthUtil::NormalizeInviteKey(" abcd-efgh jkmn-pqrs "), "ABCDEFGHJKMNPQRS");

    auto inviter = AuthUtil::CreateLocalAccount(&db, "inviter", "hunter2");
    ASSERT_TRUE(inviter.has_value());
    auto exec = [&](const std::string &sql) { ASSERT_TRUE(db.ExecStatement(sql)) << sql; };
    exec(std::format("INSERT INTO InviteKey (Code, CreatedBy) VALUES ('AAAABBBBCCCCDDDD', {});", *inviter));
    exec(std::format("INSERT INTO InviteKey (Code, CreatedBy, ExpiresAt) VALUES ('EXPIREDEXPIRED22', {}, 1);", *inviter));
    exec("INSERT INTO InviteKey (Code) VALUES ('STAFFSTAFFSTAFF2');");

    EXPECT_EQ(AuthUtil::CheckInviteKey(&db, ""), "Enter your invite key.");
    EXPECT_EQ(AuthUtil::CheckInviteKey(&db, "nope"), "That invite key doesn't exist.");
    EXPECT_EQ(AuthUtil::CheckInviteKey(&db, "EXPIREDEXPIRED22"), "That invite key has expired.");
    EXPECT_EQ(AuthUtil::CheckInviteKey(&db, "aaaa-bbbb-cccc-dddd"), "");
    EXPECT_EQ(AuthUtil::CheckInviteKey(&db, "STAFFSTAFFSTAFF2"), "");

    auto invited = AuthUtil::CreateLocalAccount(&db, "invited", "hunter2");
    ASSERT_TRUE(invited.has_value());
    EXPECT_TRUE(AuthUtil::UseInviteKey(&db, "aaaa-bbbb-cccc-dddd", *invited));
    EXPECT_FALSE(AuthUtil::UseInviteKey(&db, "AAAABBBBCCCCDDDD", *invited)) << "A key works once.";
    EXPECT_EQ(AuthUtil::CheckInviteKey(&db, "AAAABBBBCCCCDDDD"), "That invite key has already been used.");
    Statement who = db.PrepareStatement("SELECT InvitedBy FROM User WHERE Id = ?;");
    who.Bind(1, *invited);
    ASSERT_EQ(who.Step(), SQLITE_ROW);
    EXPECT_EQ(who.GetInt64FromColumnIndex(0), *inviter);

    // The maker losing the right to invite, or being banned, stops their unused keys working.
    exec(std::format("INSERT INTO InviteKey (Code, CreatedBy) VALUES ('MOREMOREMOREMORE', {});", *inviter));
    exec(std::format("UPDATE User SET CanInvite = 0 WHERE Id = {};", *inviter));
    EXPECT_EQ(AuthUtil::CheckInviteKey(&db, "MOREMOREMOREMORE"), "The person who made that invite key can't invite people any more.");
    exec(std::format("UPDATE User SET CanInvite = 1 WHERE Id = {};", *inviter));
    EXPECT_EQ(AuthUtil::CheckInviteKey(&db, "MOREMOREMOREMORE"), "");
    exec(std::format("INSERT INTO UserBan (UserId, Reason, CreatedAt) VALUES ({}, '', unixepoch());", *inviter));
    EXPECT_EQ(AuthUtil::CheckInviteKey(&db, "MOREMOREMOREMORE"), "The person who made that invite key can't invite people any more.");
    EXPECT_EQ(AuthUtil::CheckInviteKey(&db, "STAFFSTAFFSTAFF2"), "") << "A key without a maker isn't affected.";

    // Deleting the inviter removes their unused keys but leaves the accounts they invited.
    EXPECT_TRUE(AuthUtil::DeleteLocalAccount(&db, *inviter));
    EXPECT_EQ(AuthUtil::CheckInviteKey(&db, "MOREMOREMOREMORE"), "That invite key doesn't exist.");
    EXPECT_TRUE(AuthUtil::LocalAccountExists(&db, "invited"));
}

TEST(Auth, RegistrationRulesValidation) {
    AuthUtil::RegistrationRules rules;
    rules.blockedUsernames = AuthUtil::DefaultBlockedUsernames();
    rules.tosEnabled = true;
    rules.privacyEnabled = true;

    AuthUtil::RegistrationInput valid;
    valid.username = "Player_01";
    valid.password = "hunter22";
    valid.ageConfirmed = true;
    valid.tosAccepted = true;
    valid.privacyAccepted = true;
    EXPECT_EQ(AuthUtil::ValidateRegistration(rules, valid, 2026, 12, 16), "");

    // Username length, pattern, and blocked list
    {
        auto in = valid;
        in.username = "ab";
        EXPECT_NE(AuthUtil::ValidateRegistration(rules, in, 2026, 12, 16), "");
        in.username = "bad-name";
        EXPECT_NE(AuthUtil::ValidateRegistration(rules, in, 2026, 12, 16), "");
        in.username = "Admin";
        EXPECT_EQ(AuthUtil::ValidateRegistration(rules, in, 2026, 12, 16), "That username is not allowed.");
    }
    {
        auto dashRules = rules;
        dashRules.usernamePattern = "alnum_dash_underscore";
        auto in = valid;
        in.username = "good-name_1";
        EXPECT_EQ(AuthUtil::ValidateRegistration(dashRules, in, 2026, 12, 16), "");
    }

    // Password minimum length
    {
        auto in = valid;
        in.password = "short";
        EXPECT_NE(AuthUtil::ValidateRegistration(rules, in, 2026, 12, 16), "");
    }

    // Email requirement
    {
        auto emailRules = rules;
        emailRules.requireEmail = true;
        EXPECT_NE(AuthUtil::ValidateRegistration(emailRules, valid, 2026, 12, 16), "");
        auto in = valid;
        in.email = "not-an-email";
        EXPECT_NE(AuthUtil::ValidateRegistration(emailRules, in, 2026, 12, 16), "");
        in.email = "player@example.com";
        EXPECT_EQ(AuthUtil::ValidateRegistration(emailRules, in, 2026, 12, 16), "");
    }

    // Age verification: checkbox, disabled (0), and date of birth
    {
        auto in = valid;
        in.ageConfirmed = false;
        EXPECT_NE(AuthUtil::ValidateRegistration(rules, in, 2026, 12, 16), "");

        auto noAgeRules = rules;
        noAgeRules.minAge = 0;
        EXPECT_EQ(AuthUtil::ValidateRegistration(noAgeRules, in, 2026, 12, 16), "");
    }
    {
        auto dobRules = rules;
        dobRules.ageVerification = "dob";
        dobRules.minAge = 13;

        auto in = valid;
        in.ageConfirmed = false;
        in.birthDate = "2013-12-16"; // Exactly 13 today
        EXPECT_EQ(AuthUtil::ValidateRegistration(dobRules, in, 2026, 12, 16), "");

        in.birthDate = "2013-12-17"; // Turns 13 tomorrow
        EXPECT_NE(AuthUtil::ValidateRegistration(dobRules, in, 2026, 12, 16), "");

        in.birthDate = "2027-01-01"; // Future date
        EXPECT_NE(AuthUtil::ValidateRegistration(dobRules, in, 2026, 12, 16), "");

        in.birthDate = "2010-02-29"; // Non-leap year Feb 29
        EXPECT_NE(AuthUtil::ValidateRegistration(dobRules, in, 2026, 12, 16), "");

        in.birthDate = "2012-02-29"; // Leap year Feb 29, 14 years old
        EXPECT_EQ(AuthUtil::ValidateRegistration(dobRules, in, 2026, 12, 16), "");
    }

    // TOS, Privacy Policy, and custom rules
    {
        auto in = valid;
        in.tosAccepted = false;
        EXPECT_NE(AuthUtil::ValidateRegistration(rules, in, 2026, 12, 16), "");
        in.tosAccepted = true;
        in.privacyAccepted = false;
        EXPECT_NE(AuthUtil::ValidateRegistration(rules, in, 2026, 12, 16), "");

        auto customRules = rules;
        customRules.rulesEnabled = true;
        EXPECT_NE(AuthUtil::ValidateRegistration(customRules, valid, 2026, 12, 16), "");
        auto agreed = valid;
        agreed.rulesAccepted = true;
        EXPECT_EQ(AuthUtil::ValidateRegistration(customRules, agreed, 2026, 12, 16), "");
    }
}

TEST(Auth, RegistrationMetadataAndLegalReacceptance) {
    EmuDb db(":memory:");
    ASSERT_FALSE(db.Fail());

    LuaState lua(nullptr);
    Registry reg("", &lua);
    ASSERT_EQ(reg.Open(), RegistryResponse::Success);
    reg.SetKeyValue("emu.registration.tos_enabled", true);
    reg.SetKeyValue("emu.registration.privacy_enabled", true);

    auto uid = AuthUtil::CreateLocalAccount(&db, "legaluser", "password123");
    ASSERT_TRUE(uid.has_value());

    // Newly created user with default v1 TOS/Privacy hasn't accepted yet
    EXPECT_TRUE(AuthUtil::NeedsLegalReacceptance(&db, &reg, *uid));

    // Record registration metadata with dob_store and v1 legal acceptance
    reg.SetKeyValue<std::string>("emu.registration.age_verification", "dob_store");
    AuthUtil::RegistrationInput in;
    in.email = "legal@example.com";
    in.birthDate = "2005-06-15";
    in.tosAccepted = true;
    in.privacyAccepted = true;
    ASSERT_TRUE(AuthUtil::RecordRegistrationMetadata(&db, *uid, &reg, in));

    EXPECT_FALSE(AuthUtil::NeedsLegalReacceptance(&db, &reg, *uid));

    Statement check = db.PrepareStatement("SELECT Email, BirthDate, TosAcceptedVersion, PrivacyAcceptedVersion FROM User WHERE Id = ?;");
    check.Bind(1, *uid);
    ASSERT_EQ(check.Step(), SQLITE_ROW);
    EXPECT_EQ(check.GetStringFromColumnIndex(0), "legal@example.com");
    EXPECT_EQ(check.GetStringFromColumnIndex(1), "2005-06-15");
    EXPECT_EQ(check.GetInt64FromColumnIndex(2), 1);
    EXPECT_EQ(check.GetInt64FromColumnIndex(3), 1);

    // Bumping TOS version requires re-acceptance
    reg.SetKeyValue<int64_t>("emu.registration.tos_version", 2);
    EXPECT_TRUE(AuthUtil::NeedsLegalReacceptance(&db, &reg, *uid));

    ASSERT_TRUE(AuthUtil::AcceptCurrentLegal(&db, &reg, *uid));
    EXPECT_FALSE(AuthUtil::NeedsLegalReacceptance(&db, &reg, *uid));
}

TEST(WorkshopSanitizer, ScrubsBirthDateAndLegalFields) {
    const std::filesystem::path tmp = std::filesystem::temp_directory_path() / "nw_test_scrub_birthdates.nwdb";
    std::error_code ec;
    std::filesystem::remove(tmp, ec);

    {
        EmuDb db(tmp.string());
        ASSERT_FALSE(db.Fail());
        LuaState lua(nullptr);
        Registry reg("", &lua);
        ASSERT_EQ(reg.Open(), RegistryResponse::Success);
        reg.SetKeyValue<std::string>("emu.registration.age_verification", "dob_store");

        auto uid = AuthUtil::CreateLocalAccount(&db, "scrubme", "password123");
        ASSERT_TRUE(uid.has_value());
        AuthUtil::RegistrationInput in;
        in.email = "scrub@example.com";
        in.birthDate = "2004-03-20";
        in.tosAccepted = true;
        in.privacyAccepted = true;
        ASSERT_TRUE(AuthUtil::RecordRegistrationMetadata(&db, *uid, &reg, in));
    }

    const WorkshopSanitizer::Result res = WorkshopSanitizer::StripInPlace(tmp);
    EXPECT_TRUE(res.Ok) << res.Error;
    bool reportedBirthDates = false;
    for (const std::string &item : res.Removed) {
        if (item.find("birth dates") != std::string::npos)
            reportedBirthDates = true;
    }
    EXPECT_TRUE(reportedBirthDates);

    {
        EmuDb db(tmp.string());
        ASSERT_FALSE(db.Fail());
        Statement s = db.PrepareStatement(
            "SELECT Email, BirthDate, TosAcceptedVersion, PrivacyAcceptedVersion, LegalAcceptedAt FROM User WHERE Name = 'scrubme';"
        );
        ASSERT_EQ(s.Step(), SQLITE_ROW);
        EXPECT_TRUE(s.GetStringFromColumnIndex(0).empty());
        EXPECT_TRUE(s.GetStringFromColumnIndex(1).empty());
        EXPECT_EQ(s.GetInt64FromColumnIndex(2), 0);
        EXPECT_EQ(s.GetInt64FromColumnIndex(3), 0);
        EXPECT_EQ(s.GetInt64FromColumnIndex(4), 0);
    }

    std::filesystem::remove(tmp, ec);
}

TEST(Auth, CreateAndDeleteLocalAccount) {
    EmuDb db(":memory:");
    ASSERT_FALSE(db.Fail());

    EXPECT_FALSE(AuthUtil::LocalAccountExists(&db, "erin"));
    auto id = AuthUtil::CreateLocalAccount(&db, "erin", "hunter2", "Erin");
    ASSERT_TRUE(id.has_value()) << "CreateLocalAccount should return the new user's id.";
    EXPECT_GT(*id, 0);
    EXPECT_TRUE(AuthUtil::LocalAccountExists(&db, "erin"));

    // The account shows up in the listing with its display name.
    auto accounts = AuthUtil::ListLocalAccounts(&db);
    ASSERT_EQ(1u, accounts.size());
    EXPECT_EQ(*id, accounts[0].id);
    EXPECT_EQ("erin", accounts[0].name);
    EXPECT_EQ("Erin", accounts[0].displayName);

    // The password was hashed (Argon2id) and verifies.
    Statement stmt = db.PrepareStatement("SELECT PasswordHash, PasswordSalt FROM User WHERE Id = ?;");
    stmt.Bind(1, *id);
    ASSERT_EQ(SQLITE_ROW, stmt.Step());
    EXPECT_TRUE(AuthUtil::VerifyPassword("hunter2", stmt.GetStringFromColumnIndex(1), stmt.GetStringFromColumnIndex(0)));

    // A duplicate username (case-insensitive) is refused.
    EXPECT_FALSE(AuthUtil::CreateLocalAccount(&db, "ERIN", "x", "").has_value());

    // Deleting removes it from the listing.
    EXPECT_TRUE(AuthUtil::DeleteLocalAccount(&db, *id));
    EXPECT_FALSE(AuthUtil::LocalAccountExists(&db, "erin"));
    EXPECT_TRUE(AuthUtil::ListLocalAccounts(&db).empty());
}

TEST(Auth, Ed25519SignVerify) {
    std::string priv, pub;
    ASSERT_TRUE(AuthUtil::GenerateEd25519(priv, pub));
    EXPECT_EQ(priv.size(), 64u);   // 32 bytes hex
    EXPECT_EQ(pub.size(), 64u);

    std::string msg = "join\nalice@a\nb\nnonce123";
    std::string sig = AuthUtil::Ed25519Sign(priv, msg);
    ASSERT_FALSE(sig.empty());
    EXPECT_EQ(sig.size(), 128u);   // 64 bytes hex

    EXPECT_TRUE(AuthUtil::Ed25519Verify(pub, msg, sig)) << "a valid signature must verify.";

    // Tampered message, tampered signature, and a different key all fail.
    EXPECT_FALSE(AuthUtil::Ed25519Verify(pub, msg + "x", sig)) << "tampered message must not verify.";
    std::string badSig = sig;
    badSig[0] = (badSig[0] == 'a') ? 'b' : 'a';
    EXPECT_FALSE(AuthUtil::Ed25519Verify(pub, msg, badSig)) << "tampered signature must not verify.";

    std::string priv2, pub2;
    ASSERT_TRUE(AuthUtil::GenerateEd25519(priv2, pub2));
    EXPECT_FALSE(AuthUtil::Ed25519Verify(pub2, msg, sig)) << "another key's signature must not verify.";

    // Malformed inputs are rejected, not crashed on.
    EXPECT_FALSE(AuthUtil::Ed25519Verify("notahexkey", msg, sig));
    EXPECT_TRUE(AuthUtil::Ed25519Sign("short", msg).empty());
}

TEST(PluginStyleLoading, StyleFilesRunWithoutGlobals) {
    ASSERT_NE(sCore, nullptr);
    const std::filesystem::path dir = std::filesystem::temp_directory_path() /
        (std::string("nw_test_") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir / "styles");
    const auto write = [&](const std::filesystem::path &path, const std::string &text) {
        std::ofstream(dir / path, std::ios::binary) << text;
    };
    write("manifest.luau", R"(return {
        identifier = "styletest",
        title = "Style Test",
        styles = {
            { id = "plain", title = "Plain", file = "styles/plain.luau" },
            { id = "sneaky", file = "styles/sneaky.luau" },
            { id = "missing", file = "styles/missing.luau" },
            { id = "plain", file = "styles/plain.luau" },
            { id = "has/slash", file = "styles/plain.luau" },
        },
    })");
    write("styles/plain.luau", "return { colors = { accent = { 1, 2, 3 } }, web = { emu = \"web/emu.css\" } }");
    write("styles/sneaky.luau", "return { colors = { accent = core and { 4, 5, 6 } or string.format('#%06x', 0) } }");

    std::vector<DeclaredStyle> styles;
    {
        Plugin plugin(dir, sCore);
        ASSERT_FALSE(plugin.Fail());
        styles = plugin.GetDeclaredStyles();
    }
    std::filesystem::remove_all(dir);

    ASSERT_EQ(styles.size(), 1u);
    EXPECT_EQ(styles[0].GetQualifiedId(), "styletest/plain");
    EXPECT_EQ(styles[0].Title, "Plain");
    EXPECT_EQ(styles[0].SharedColors.at("accent"), (StyleColor { 1, 2, 3, 255 }));
    ASSERT_TRUE(styles[0].WebStylesheets.contains("emu"));
    EXPECT_TRUE(styles[0].WebStylesheets.at("emu").starts_with("plugin://styletest"));
    EXPECT_TRUE(styles[0].WebStylesheets.at("emu").ends_with("/web/emu.css"));
}

// A console starts out as the host at the machine itself, and checks a signed-in user's rank.
static std::unique_ptr<Console> MakeTestConsole(std::ostringstream &out, bool &ran) {
    auto console = std::make_unique<Console>(sCore, &out, nullptr);
    console->RegisterCommand("secret", std::make_unique<FuncCommand>([&ran](CommandContext &) { ran = true; }),
                             "Host-only test command.", "control_panel.execute");
    console->RegisterAlias("secret", "hidden");
    return console;
}

static AuthUtil::SessionUser TestUser(int64_t rank) {
    AuthUtil::SessionUser user;
    user.id = 424242;
    user.name = "consoletester";
    user.displayName = "consoletester";
    user.rank = rank;
    return user;
}

TEST(Console, HostCanRunEverything) {
    ASSERT_NE(sCore, nullptr);
    std::ostringstream out;
    bool ran = false;
    auto console = MakeTestConsole(out, ran);
    EXPECT_TRUE(console->IsHost());
    console->SubmitLine("secret");
    EXPECT_TRUE(ran);
    EXPECT_EQ(console->GetFailedCount(), 0);
}

TEST(Console, UserRankIsChecked) {
    ASSERT_NE(sCore, nullptr);
    std::ostringstream out;
    bool ran = false;
    auto console = MakeTestConsole(out, ran);
    console->SetUser(TestUser(1));
    EXPECT_FALSE(console->IsHost());
    console->SubmitLine("secret");
    console->SubmitLine("hidden");
    EXPECT_FALSE(ran);
    EXPECT_EQ(console->GetFailedCount(), 2);
    EXPECT_NE(out.str().find("isn't high enough"), std::string::npos);

    console->SetUser(TestUser(255));
    console->SubmitLine("secret");
    EXPECT_TRUE(ran);
}

TEST(Console, HelpListsOnlyUsableCommands) {
    ASSERT_NE(sCore, nullptr);
    std::ostringstream out;
    bool ran = false;
    auto console = MakeTestConsole(out, ran);
    console->SetUser(TestUser(1));
    console->SubmitLine("help");
    EXPECT_NE(out.str().find("help - "), std::string::npos);
    EXPECT_EQ(out.str().find("secret - "), std::string::npos);
    EXPECT_EQ(out.str().find("studio - "), std::string::npos);
}

TEST(Console, ScriptModeIsQuiet) {
    ASSERT_NE(sCore, nullptr);
    std::ostringstream out;
    bool ran = false;
    auto console = MakeTestConsole(out, ran);
    console->SetInteractive(false);
    console->Start();
    console->SubmitLine("");
    console->SubmitLine("secret");
    EXPECT_TRUE(ran);
    EXPECT_EQ(out.str().find("Shell"), std::string::npos);
    EXPECT_EQ(out.str().find("> "), std::string::npos);
}

TEST(Console, UnknownCommandsCountAsFailures) {
    ASSERT_NE(sCore, nullptr);
    std::ostringstream out;
    bool ran = false;
    auto console = MakeTestConsole(out, ran);
    console->SubmitLine("nosuchcommand");
    console->SubmitLine("   ");
    EXPECT_EQ(console->GetFailedCount(), 1);
    EXPECT_NE(out.str().find("Command nosuchcommand not found"), std::string::npos);
}

TEST(Console, PromptShowsSignedInUser) {
    ASSERT_NE(sCore, nullptr);
    std::ostringstream out;
    bool ran = false;
    auto console = MakeTestConsole(out, ran);
    console->SetUser(TestUser(1));
    console->Start();
    EXPECT_NE(out.str().find("Signed in as consoletester."), std::string::npos);
    EXPECT_NE(out.str().find("consoletester> "), std::string::npos);
}


TEST(Console, LuauPrintsExpressions) {
    ASSERT_NE(sCore, nullptr);
    std::ostringstream out;
    Console console(sCore, &out, nullptr);
    console.SubmitLine("lua 1 + 1");
    console.SubmitLine("lua {a = 1, b = \"x\"}");
    EXPECT_NE(out.str().find("2\n"), std::string::npos);
    EXPECT_NE(out.str().find("a = 1"), std::string::npos);
    EXPECT_EQ(console.GetFailedCount(), 0);
}

TEST(Console, LuauPromptKeepsGlobalsAndReadsBlocks) {
    ASSERT_NE(sCore, nullptr);
    std::ostringstream out;
    Console console(sCore, &out, nullptr);
    console.SubmitLine("lua");
    console.SubmitLine("function sq(n)");
    console.SubmitLine("    return n * n");
    console.SubmitLine("end");
    console.SubmitLine("base = 7");
    console.SubmitLine("sq(base)");
    console.SubmitLine("print('hi', base)");
    EXPECT_NE(out.str().find("49\n"), std::string::npos);
    EXPECT_NE(out.str().find("hi\t7\n"), std::string::npos);
    console.SubmitLine("exit");
    console.SubmitLine("help");
    EXPECT_NE(out.str().find("lua - "), std::string::npos);
    EXPECT_EQ(console.GetFailedCount(), 0);
}

TEST(Lua, ShellSessionKeepsPromptAndRunConsoleCommandDoesNot) {
    ASSERT_NE(sCore, nullptr);
    RUN_LUA(
        "local _, oneShot = core.RunConsoleCommand(\"print\") "
        "local session, err = core.OpenShellSession() "
        "assert(session, err) "
        "local _, entered = session:Run(\"lua\") "
        "local _, printed = session:Run(\"print('still here')\") "
        "local inMode = session:InMode() "
        "local _, left = session:Run(\"exit\") "
        "local afterExit = session:InMode() "
        "local _, help = session:Run(\"help\") "
        "local running = session:IsRunning() "
        "session:Close() "
        "local closedOk, closedOutput = session:Run(\"help\") "
        "local runningAfterClose = session:IsRunning() "
        "return { OneShot = oneShot, Entered = entered, Printed = printed, InMode = inMode, "
        "Left = left, AfterExit = afterExit, Help = help, Running = running, "
        "ClosedOk = closedOk, ClosedOutput = closedOutput, RunningAfterClose = runningAfterClose }")
    sol::table result = lua.GetLastResult().as<sol::table>();
    std::string oneShot = result["OneShot"].get<std::string>();
    std::string entered = result["Entered"].get<std::string>();
    std::string printed = result["Printed"].get<std::string>();
    std::string help = result["Help"].get<std::string>();
    EXPECT_NE(oneShot.find("Command print not found"), std::string::npos);
    EXPECT_NE(entered.find("interactive shell mode"), std::string::npos);
    EXPECT_NE(printed.find("still here"), std::string::npos);
    EXPECT_EQ(printed.find("Command print"), std::string::npos);
    EXPECT_TRUE(result["InMode"].get<bool>());
    EXPECT_FALSE(result["AfterExit"].get<bool>());
    EXPECT_NE(help.find("lua - "), std::string::npos);
    EXPECT_TRUE(result["Running"].get<bool>());
    EXPECT_FALSE(result["ClosedOk"].get<bool>());
    EXPECT_NE(result["ClosedOutput"].get<std::string>().find("closed"), std::string::npos);
    EXPECT_FALSE(result["RunningAfterClose"].get<bool>());
}

TEST(Console, LuauErrorsAreReportedAndCounted) {
    ASSERT_NE(sCore, nullptr);
    std::ostringstream out;
    Console console(sCore, &out, nullptr);
    console.SubmitLine("lua error('boom')");
    console.SubmitLine("lua )");
    EXPECT_NE(out.str().find("boom"), std::string::npos);
    EXPECT_EQ(console.GetFailedCount(), 2);
}

TEST(Console, LuauStopsRunawayCode) {
    ASSERT_NE(sCore, nullptr);
    sCore->GetRegistry()->SetKeyValue("shell.lua_time_limit", static_cast<int64_t>(1));
    std::ostringstream out;
    Console console(sCore, &out, nullptr);
    auto started = std::chrono::steady_clock::now();
    console.SubmitLine("lua while true do end");
    auto took = std::chrono::steady_clock::now() - started;
    EXPECT_NE(out.str().find("ran for too long"), std::string::npos);
    EXPECT_LT(took, std::chrono::seconds(5));
    console.SubmitLine("lua 40 + 2");
    EXPECT_NE(out.str().find("42\n"), std::string::npos);
    sCore->GetRegistry()->SetKeyValue("shell.lua_time_limit", static_cast<int64_t>(10));
}

TEST(Console, LuauNeedsHostAccess) {
    ASSERT_NE(sCore, nullptr);
    std::ostringstream out;
    bool ran = false;
    auto console = MakeTestConsole(out, ran);
    console->SetUser(TestUser(1));
    console->SubmitLine("lua 1 + 1");
    EXPECT_NE(out.str().find("isn't high enough to use lua"), std::string::npos);
    EXPECT_EQ(out.str().find("2\n"), std::string::npos);
}

TEST(Console, InterruptDropsUnfinishedLuau) {
    ASSERT_NE(sCore, nullptr);
    std::ostringstream out;
    Console console(sCore, &out, nullptr);
    console.Start();
    console.SubmitLine("lua");
    console.SubmitLine("function broken(");
    EXPECT_TRUE(out.str().ends_with(">> "));
    console.Interrupt();
    EXPECT_TRUE(out.str().ends_with("lua> "));
    console.SubmitLine("1 + 2");
    EXPECT_NE(out.str().find("3\n"), std::string::npos);
    EXPECT_EQ(console.GetFailedCount(), 0);

    console.EndOfInput();
    EXPECT_TRUE(console.IsRunning());
    EXPECT_TRUE(out.str().ends_with("> "));
    EXPECT_FALSE(out.str().ends_with("lua> "));
    console.EndOfInput();
    EXPECT_FALSE(console.IsRunning());
}

// What a terminal would show and which lines came out, for feeding keys into a LineEditor.
struct EditorHarness {
    std::string Screen;
    std::vector<std::string> Lines;
    int Interrupts { 0 };
    int Ends { 0 };
    LineEditor Editor { {
        [this](std::string_view text) { Screen.append(text); },
        [this](const std::string &line) { Lines.push_back(line); },
        [this] { Interrupts++; },
        [this] { Ends++; }
    } };
};

TEST(LineEditor, TypingAndEnterGiveALine) {
    EditorHarness t;
    t.Editor.Feed("help\r");
    ASSERT_EQ(t.Lines.size(), 1u);
    EXPECT_EQ(t.Lines[0], "help");
    EXPECT_EQ(t.Screen, "help\r\n");
}

TEST(LineEditor, CarriageReturnNewlineIsOneLine) {
    EditorHarness t;
    t.Editor.Feed("a\r");
    t.Editor.Feed("\nb\n");
    EXPECT_EQ(t.Lines, (std::vector<std::string> { "a", "b" }));
}

TEST(LineEditor, BackspaceAndArrowsEdit) {
    EditorHarness t;
    t.Editor.Feed("helo\x7f\x7flp\r");
    t.Editor.Feed("hlp\x1b[D\x1b[De\r");
    t.Editor.Feed("xyz\x1bOH\x1b[3~\x1b[F!\r");
    EXPECT_EQ(t.Lines, (std::vector<std::string> { "help", "help", "yz!" }));
}

TEST(LineEditor, BackspaceRemovesAWholeCharacter) {
    EditorHarness t;
    t.Editor.Feed("h\xC3\xA9");
    t.Editor.Feed("\x7f\r");
    ASSERT_EQ(t.Lines.size(), 1u);
    EXPECT_EQ(t.Lines[0], "h");
}

TEST(LineEditor, HistoryKeepsTheDraft) {
    EditorHarness t;
    t.Editor.Feed("one\rtwo\rtwo\r");
    EXPECT_EQ(t.Editor.GetHistory().size(), 2u);
    t.Editor.Feed("dra");
    t.Editor.Feed("\x1b[A\x1b[A");
    EXPECT_EQ(t.Editor.GetLine(), "one");
    t.Editor.Feed("\x1b[B\x1b[B");
    EXPECT_EQ(t.Editor.GetLine(), "dra");
    t.Editor.Feed("\x1b[A\r");
    EXPECT_EQ(t.Lines.back(), "two");
}

TEST(LineEditor, KillKeys) {
    EditorHarness t;
    t.Editor.Feed("print hello world\x17\x17there\r");
    t.Editor.Feed("abc\x01\x0b" "def\r");
    t.Editor.Feed("abc\x15xyz\r");
    EXPECT_EQ(t.Lines, (std::vector<std::string> { "print there", "def", "xyz" }));
}

TEST(LineEditor, CtrlCAndCtrlD) {
    EditorHarness t;
    t.Editor.Feed("half typed\x03");
    EXPECT_EQ(t.Interrupts, 1);
    EXPECT_TRUE(t.Lines.empty());
    EXPECT_TRUE(t.Editor.GetLine().empty());
    t.Editor.Feed("ab\x01\x04\r");
    EXPECT_EQ(t.Lines.back(), "b");
    EXPECT_EQ(t.Ends, 0);
    t.Editor.Feed("\x04");
    EXPECT_EQ(t.Ends, 1);
}

// A scratch folder inside the data root for one test, removed again afterwards.
struct FileBrowserFolder {
    std::string Path;
    explicit FileBrowserFolder(const std::string &name) : Path("fbtest_" + name) {
        FileBrowser::Delete(sCore, FileBrowser::Root::Data, { Path });
        EXPECT_EQ(FileBrowser::CreateFolder(sCore, FileBrowser::Root::Data, "", Path), FileBrowser::Error::None);
    }
    ~FileBrowserFolder() { FileBrowser::Delete(sCore, FileBrowser::Root::Data, { Path }); }
};

static std::vector<std::string> ListedNames(const std::string &folder) {
    std::vector<FileBrowser::Entry> entries;
    FileBrowser::List(sCore, FileBrowser::Root::Data, folder, entries);
    std::vector<std::string> names;
    for (const auto &entry : entries)
        names.push_back(entry.Name);
    std::sort(names.begin(), names.end());
    return names;
}

TEST(FileBrowser, PathsCantLeaveTheRoot) {
    ASSERT_NE(sCore, nullptr);
    using FileBrowser::Root;
    EXPECT_TRUE(FileBrowser::Resolve(sCore, Root::Data, "").has_value());
    EXPECT_FALSE(FileBrowser::Resolve(sCore, Root::Data, "logs/../logs").has_value());
    EXPECT_FALSE(FileBrowser::Resolve(sCore, Root::Data, "..").has_value());
    EXPECT_FALSE(FileBrowser::Resolve(sCore, Root::Data, "a/../../outside").has_value());
    EXPECT_FALSE(FileBrowser::Resolve(sCore, Root::Data, "C:/Windows").has_value());
    EXPECT_FALSE(FileBrowser::Resolve(sCore, Root::Data, "a\\..\\..\\outside").has_value());
    EXPECT_FALSE(FileBrowser::Resolve(sCore, Root::Data, "file.txt:stream").has_value());
    // A leading slash still means the root, not the drive.
    auto rooted = FileBrowser::Resolve(sCore, Root::Data, "/logs");
    ASSERT_TRUE(rooted.has_value());
    EXPECT_EQ(rooted->filename(), "logs");
}

TEST(FileBrowser, LinksPointingOutsideAreRefused) {
    ASSERT_NE(sCore, nullptr);
    FileBrowserFolder folder(::testing::UnitTest::GetInstance()->current_test_info()->name());
    auto inside = FileBrowser::Resolve(sCore, FileBrowser::Root::Data, folder.Path);
    ASSERT_TRUE(inside.has_value());
    // The link points at a folder of its own outside the data root, holding one file that must
    // survive everything below.
    const std::filesystem::path outside = std::filesystem::temp_directory_path() /
        (std::string("nw_fbtest_outside_") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
    std::error_code ec;
    std::filesystem::create_directories(outside, ec);
    { std::ofstream(outside / "canary.txt") << "still here"; }

    std::filesystem::create_directory_symlink(outside, *inside / "escape", ec);
#ifdef _WIN32
    // Symlinks need a privilege on Windows, but junctions don't, and they escape just the same.
    if (ec) {
        const std::string command = "cmd /c mklink /J \"" + (*inside / "escape").string() + "\" \"" +
                                    outside.string() + "\" >nul";
        if (std::system(command.c_str()) == 0)
            ec.clear();
    }
#endif
    if (ec) {
        std::filesystem::remove_all(outside, ec);
        GTEST_SKIP() << "This machine doesn't let the tests make links: " << ec.message();
    }
    EXPECT_FALSE(FileBrowser::Resolve(sCore, FileBrowser::Root::Data, folder.Path + "/escape").has_value());

    FileBrowser::FolderSize size;
    ASSERT_EQ(FileBrowser::Measure(sCore, FileBrowser::Root::Data, folder.Path, size), FileBrowser::Error::None);
    EXPECT_EQ(size.Files, 0u);
    std::vector<FileBrowser::Entry> found;
    FileBrowser::Search(sCore, FileBrowser::Root::Data, folder.Path, "canary", 10, found);
    EXPECT_TRUE(found.empty());

    // Deleting the folder that holds the link must take the link, not what it points at.
    EXPECT_EQ(FileBrowser::Delete(sCore, FileBrowser::Root::Data, { folder.Path }), FileBrowser::Error::None);
    EXPECT_TRUE(std::filesystem::exists(outside / "canary.txt"));
    std::filesystem::remove_all(outside, ec);
}

TEST(FileBrowser, NamesWindowsRefusesAreRefused) {
    EXPECT_TRUE(FileBrowser::IsValidName("notes.txt"));
    EXPECT_TRUE(FileBrowser::IsValidName("caf\xC3\xA9"));
    for (const char *bad : { "", ".", "..", "a/b", "a\\b", "a:b", "what?", "trailing.", "trailing ", "pipe|" })
        EXPECT_FALSE(FileBrowser::IsValidName(bad)) << bad;
}

TEST(FileBrowser, CreateWriteRenameAndDelete) {
    ASSERT_NE(sCore, nullptr);
    using FileBrowser::Error;
    using FileBrowser::Root;
    FileBrowserFolder folder(::testing::UnitTest::GetInstance()->current_test_info()->name());
    EXPECT_EQ(FileBrowser::CreateFolder(sCore, Root::Data, folder.Path, "sub"), Error::None);
    EXPECT_EQ(FileBrowser::CreateFolder(sCore, Root::Data, folder.Path, "sub"), Error::AlreadyExists);
    EXPECT_EQ(FileBrowser::Write(sCore, Root::Data, folder.Path, "a.txt", "hello", false), Error::None);
    EXPECT_EQ(FileBrowser::Write(sCore, Root::Data, folder.Path, "a.txt", "again", false), Error::AlreadyExists);
    EXPECT_EQ(FileBrowser::Write(sCore, Root::Data, folder.Path, "a.txt", "hello!", true), Error::None);
    EXPECT_EQ(FileBrowser::Rename(sCore, Root::Data, folder.Path + "/a.txt", "b.txt"), Error::None);
    EXPECT_EQ(FileBrowser::Rename(sCore, Root::Data, folder.Path + "/b.txt", "sub"), Error::AlreadyExists);
    EXPECT_EQ(ListedNames(folder.Path), (std::vector<std::string> { "b.txt", "sub" }));

    FileBrowser::Entry entry;
    ASSERT_EQ(FileBrowser::Stat(sCore, Root::Data, folder.Path + "/b.txt", entry), Error::None);
    EXPECT_EQ(entry.Size, 6u);
    EXPECT_FALSE(entry.Folder);
    EXPECT_GT(entry.Modified, 0);

    EXPECT_EQ(FileBrowser::Delete(sCore, Root::Data, { folder.Path + "/b.txt", folder.Path + "/sub" }), Error::None);
    EXPECT_TRUE(ListedNames(folder.Path).empty());
    EXPECT_EQ(FileBrowser::Delete(sCore, Root::Data, { "" }), Error::BadPath);
}

TEST(FileBrowser, CopyNamesLikeExplorerAndMoveRefusesItself) {
    ASSERT_NE(sCore, nullptr);
    using FileBrowser::Error;
    using FileBrowser::Root;
    FileBrowserFolder folder(::testing::UnitTest::GetInstance()->current_test_info()->name());
    const std::string file = folder.Path + "/report.txt";
    ASSERT_EQ(FileBrowser::Write(sCore, Root::Data, folder.Path, "report.txt", "x", false), Error::None);
    EXPECT_EQ(FileBrowser::Copy(sCore, Root::Data, { file }, Root::Data, folder.Path), Error::None);
    EXPECT_EQ(FileBrowser::Copy(sCore, Root::Data, { file }, Root::Data, folder.Path), Error::None);
    EXPECT_EQ(ListedNames(folder.Path),
              (std::vector<std::string> { "report - Copy (2).txt", "report - Copy.txt", "report.txt" }));

    ASSERT_EQ(FileBrowser::CreateFolder(sCore, Root::Data, folder.Path, "box"), Error::None);
    ASSERT_EQ(FileBrowser::CreateFolder(sCore, Root::Data, folder.Path + "/box", "inner"), Error::None);
    EXPECT_EQ(FileBrowser::Move(sCore, Root::Data, { folder.Path + "/box" }, folder.Path + "/box/inner"), Error::IntoItself);
    EXPECT_EQ(FileBrowser::Copy(sCore, Root::Data, { folder.Path + "/box" }, Root::Data, folder.Path + "/box"), Error::IntoItself);
    EXPECT_EQ(FileBrowser::Move(sCore, Root::Data, { file }, folder.Path + "/box"), Error::None);
    EXPECT_EQ(ListedNames(folder.Path + "/box"), (std::vector<std::string> { "inner", "report.txt" }));
}

TEST(FileBrowser, SearchMeasureAndZip) {
    ASSERT_NE(sCore, nullptr);
    using FileBrowser::Error;
    using FileBrowser::Root;
    FileBrowserFolder folder(::testing::UnitTest::GetInstance()->current_test_info()->name());
    ASSERT_EQ(FileBrowser::CreateFolder(sCore, Root::Data, folder.Path, "Deep"), Error::None);
    ASSERT_EQ(FileBrowser::Write(sCore, Root::Data, folder.Path + "/Deep", "Needle.lua", "12345", false), Error::None);
    ASSERT_EQ(FileBrowser::Write(sCore, Root::Data, folder.Path, "hay.txt", "123", false), Error::None);

    std::vector<FileBrowser::Entry> found;
    ASSERT_EQ(FileBrowser::Search(sCore, Root::Data, folder.Path, "needle", 10, found), Error::None);
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found[0].Path, folder.Path + "/Deep/Needle.lua");

    FileBrowser::FolderSize size;
    ASSERT_EQ(FileBrowser::Measure(sCore, Root::Data, folder.Path, size), Error::None);
    EXPECT_EQ(size.Bytes, 8u);
    EXPECT_EQ(size.Files, 2u);
    EXPECT_EQ(size.Folders, 1u);

    std::string zipPath;
    ASSERT_EQ(FileBrowser::Zip(sCore, Root::Data, { folder.Path + "/Deep", folder.Path + "/hay.txt" }, zipPath), Error::None);
    auto zipFile = FileBrowser::Resolve(sCore, Root::Data, zipPath);
    ASSERT_TRUE(zipFile.has_value());
    int zipError = 0;
    const std::u8string zipName = zipFile->u8string();
    zip_t *archive = zip_open(std::string(zipName.begin(), zipName.end()).c_str(), ZIP_RDONLY, &zipError);
    ASSERT_NE(archive, nullptr);
    EXPECT_GE(zip_name_locate(archive, "Deep/Needle.lua", 0), 0);
    EXPECT_GE(zip_name_locate(archive, "hay.txt", 0), 0);
    zip_close(archive);
    FileBrowser::Delete(sCore, Root::Data, { zipPath });
}

TEST(FileBrowser, InstallFolderIsReadOnly) {
    ASSERT_NE(sCore, nullptr);
    using FileBrowser::Error;
    using FileBrowser::Root;
    std::vector<FileBrowser::Entry> entries;
    EXPECT_EQ(FileBrowser::List(sCore, Root::Install, "", entries), Error::None);
    EXPECT_EQ(FileBrowser::CreateFolder(sCore, Root::Install, "", "nope"), Error::ReadOnly);
    EXPECT_EQ(FileBrowser::Write(sCore, Root::Install, "", "nope.txt", "x", false), Error::ReadOnly);
    EXPECT_EQ(FileBrowser::Delete(sCore, Root::Install, { "anything" }), Error::ReadOnly);
}

static int64_t LocalUnix(int year, int month, int day, int hour, int minute) {
    std::tm tm {};
    tm.tm_year = year - 1900;
    tm.tm_mon = month - 1;
    tm.tm_mday = day;
    tm.tm_hour = hour;
    tm.tm_min = minute;
    tm.tm_isdst = -1;
    return static_cast<int64_t>(std::mktime(&tm));
}

TEST(TaskScheduler, DailyTimesAndWeekdays) {
    TaskScheduler::Trigger daily { TaskScheduler::TriggerKind::Daily, 60, 3, 0, 0x7F };
    // Sunday 6 December 2026, 2:59 and 3:00 in local time.
    EXPECT_EQ(TaskScheduler::NextTime(daily, LocalUnix(2026, 12, 6, 2, 59), 0), LocalUnix(2026, 12, 6, 3, 0));
    EXPECT_EQ(TaskScheduler::NextTime(daily, LocalUnix(2026, 12, 6, 3, 0), 0), LocalUnix(2026, 12, 7, 3, 0));

    TaskScheduler::Trigger weekdays = daily;
    weekdays.Days = 0x3E;
    // From Friday evening, the next weekday run is Monday morning.
    EXPECT_EQ(TaskScheduler::NextTime(weekdays, LocalUnix(2026, 12, 4, 20, 0), 0), LocalUnix(2026, 12, 7, 3, 0));
    weekdays.Days = 0;
    EXPECT_EQ(TaskScheduler::NextTime(weekdays, LocalUnix(2026, 12, 4, 20, 0), 0), 0);
}

TEST(TaskScheduler, IntervalsAndOverdueRuns) {
    TaskScheduler::Trigger hourly { TaskScheduler::TriggerKind::Interval, 60 };
    const int64_t now = LocalUnix(2026, 12, 6, 12, 0);
    EXPECT_EQ(TaskScheduler::NextTime(hourly, now, now - 600), now + 3000);
    // Last run a day ago: soon, not 24 runs in a row.
    EXPECT_EQ(TaskScheduler::NextTime(hourly, now, now - 86400), now + 30);
    EXPECT_EQ(TaskScheduler::NextTime({ TaskScheduler::TriggerKind::Manual }, now, 0), 0);
    EXPECT_EQ(TaskScheduler::NextTime({ TaskScheduler::TriggerKind::Startup }, now, 0), 0);
}

TEST(TaskScheduler, DescribesSchedules) {
    using K = TaskScheduler::TriggerKind;
    EXPECT_EQ(TaskScheduler::Describe(TaskScheduler::Trigger { K::Interval, 60 }), "Every hour");
    EXPECT_EQ(TaskScheduler::Describe(TaskScheduler::Trigger { K::Interval, 180 }), "Every 3 hours");
    EXPECT_EQ(TaskScheduler::Describe(TaskScheduler::Trigger { K::Interval, 15 }), "Every 15 minutes");
    EXPECT_EQ(TaskScheduler::Describe(TaskScheduler::Trigger { K::Daily, 60, 3, 5, 0x7F }), "Every day at 3:05");
    EXPECT_EQ(TaskScheduler::Describe(TaskScheduler::Trigger { K::Daily, 60, 23, 30, 0x3E }), "Weekdays at 23:30");
    EXPECT_EQ(TaskScheduler::Describe(TaskScheduler::Trigger { K::Daily, 60, 9, 0, 0x2A }), "Mon, Wed, Fri at 9:00");
}

TEST(TaskScheduler, CommandAndLuauTasksRunAndSave) {
    ASSERT_NE(sCore, nullptr);
    TaskScheduler *scheduler = sCore->GetTaskScheduler();
    ASSERT_NE(scheduler, nullptr);

    TaskScheduler::Task bad;
    bad.Name = "";
    bad.Script = "help";
    EXPECT_EQ(scheduler->Save(bad), TaskScheduler::SaveResult::BadName);
    bad.Name = "Bad schedule";
    bad.When = { TaskScheduler::TriggerKind::Daily, 60, 25, 0, 0x7F };
    EXPECT_EQ(scheduler->Save(bad), TaskScheduler::SaveResult::BadSchedule);

    TaskScheduler::Task commands;
    commands.Name = "Unit test commands";
    commands.When = { TaskScheduler::TriggerKind::Manual };
    commands.Script = "# a comment\nhelp\n\nnosuchcommand\n";
    std::string commandsId;
    ASSERT_EQ(scheduler->Save(commands, &commandsId), TaskScheduler::SaveResult::Saved);
    auto run = scheduler->RunNow(commandsId);
    ASSERT_TRUE(run.has_value());
    EXPECT_FALSE(run->Ok);
    EXPECT_NE(run->Output.find("Commands:"), std::string::npos);
    EXPECT_NE(run->Output.find("nosuchcommand not found"), std::string::npos);

    TaskScheduler::Task luau;
    luau.Name = "Unit test Luau";
    luau.When = { TaskScheduler::TriggerKind::Manual };
    luau.Action = TaskScheduler::ActionKind::Luau;
    luau.Script = "local total = 0\nfor i = 1, 4 do\n    total += i\nend\nprint('total', total)";
    std::string luauId;
    ASSERT_EQ(scheduler->Save(luau, &luauId), TaskScheduler::SaveResult::Saved);
    run = scheduler->RunNow(luauId);
    ASSERT_TRUE(run.has_value());
    EXPECT_TRUE(run->Ok) << run->Output;
    EXPECT_NE(run->Output.find("total\t10"), std::string::npos) << run->Output;

    luau.Id = luauId;
    luau.Script = "function half()\n    return 1";
    ASSERT_EQ(scheduler->Save(luau), TaskScheduler::SaveResult::Saved);
    run = scheduler->RunNow(luauId);
    ASSERT_TRUE(run.has_value());
    EXPECT_FALSE(run->Ok);
    EXPECT_NE(run->Output.find("Expected 'end'"), std::string::npos) << run->Output;

    // A task owned by an account that doesn't exist doesn't run at all.
    commands.Id = commandsId;
    commands.OwnerId = 987654321;
    ASSERT_EQ(scheduler->Save(commands), TaskScheduler::SaveResult::Saved);
    run = scheduler->RunNow(commandsId);
    ASSERT_TRUE(run.has_value());
    EXPECT_FALSE(run->Ok);
    EXPECT_NE(run->Output.find("doesn't exist"), std::string::npos);

    // Everything above is in tasks.luau and comes back the same.
    TaskScheduler reloaded(sCore);
    reloaded.Start();
    const TaskScheduler::Task *again = reloaded.Find(luauId);
    ASSERT_NE(again, nullptr);
    EXPECT_EQ(again->Name, "Unit test Luau");
    EXPECT_EQ(again->Action, TaskScheduler::ActionKind::Luau);
    EXPECT_EQ(again->Script, luau.Script);
    ASSERT_EQ(again->Runs.size(), 2u);
    EXPECT_FALSE(again->Runs.front().Ok);
    ASSERT_NE(reloaded.Find(commandsId), nullptr);
    EXPECT_EQ(reloaded.Find(commandsId)->OwnerId, 987654321);

    EXPECT_FALSE(scheduler->Delete("builtin.backup"));
    EXPECT_TRUE(scheduler->Delete(commandsId));
    EXPECT_TRUE(scheduler->Delete(luauId));
}

TEST(TaskScheduler, BuiltinsKeepTheirJobButTakeSettings) {
    ASSERT_NE(sCore, nullptr);
    TaskScheduler *scheduler = sCore->GetTaskScheduler();
    ASSERT_NE(scheduler, nullptr);
    const TaskScheduler::Task *temp = scheduler->Find("builtin.temp");
    ASSERT_NE(temp, nullptr);
    TaskScheduler::Task change = *temp;
    change.Script = "this should be ignored";
    change.Name = "Renamed";
    change.When = { TaskScheduler::TriggerKind::Interval, 30 };
    ASSERT_EQ(scheduler->Save(change), TaskScheduler::SaveResult::Saved);
    EXPECT_EQ(temp->Name, "Clear temporary files");
    EXPECT_EQ(temp->When.Minutes, 30);
    auto run = scheduler->RunNow("builtin.temp");
    ASSERT_TRUE(run.has_value());
    EXPECT_TRUE(run->Ok);
    EXPECT_NE(run->Output.find("Removed"), std::string::npos);
    change.When = { TaskScheduler::TriggerKind::Interval, 60 };

    scheduler->Save(change);
}

TEST(Email, AddressesAndHosts) {
    using NoobWarrior::EmailSender;
    EXPECT_TRUE(EmailSender::IsValidAddress("player@example.com"));
    EXPECT_TRUE(EmailSender::IsValidAddress("first.last+tag@mail.example.co.uk"));
    EXPECT_FALSE(EmailSender::IsValidAddress(""));
    EXPECT_FALSE(EmailSender::IsValidAddress("no-at-sign"));
    EXPECT_FALSE(EmailSender::IsValidAddress("two@@example.com"));
    EXPECT_FALSE(EmailSender::IsValidAddress("a@b@example.com"));
    EXPECT_FALSE(EmailSender::IsValidAddress("@example.com"));
    EXPECT_FALSE(EmailSender::IsValidAddress("player@"));
    EXPECT_FALSE(EmailSender::IsValidAddress("player@.example.com"));
    EXPECT_FALSE(EmailSender::IsValidAddress("player@example..com"));
    EXPECT_FALSE(EmailSender::IsValidAddress("player name@example.com"));
    // Anything that could end a header or SMTP command early.
    EXPECT_FALSE(EmailSender::IsValidAddress("player@example.com\r\nBcc: x@evil.com"));
    EXPECT_FALSE(EmailSender::IsValidAddress("player@example.com>"));
    EXPECT_FALSE(EmailSender::IsValidAddress(std::string(250, 'a') + "@example.com"));

    EXPECT_TRUE(EmailSender::IsValidHost("smtp.example.com"));
    EXPECT_TRUE(EmailSender::IsValidHost("127.0.0.1"));
    EXPECT_FALSE(EmailSender::IsValidHost("smtp.example.com/path"));
    EXPECT_FALSE(EmailSender::IsValidHost("user@smtp.example.com"));
    EXPECT_FALSE(EmailSender::IsValidHost(""));
}

TEST(Email, BuildMessage) {
    using NoobWarrior::EmailSender;
    EmailSender::Settings settings;
    settings.FromAddress = "noreply@example.com";
    settings.FromName = "My Server";
    EmailSender::Message msg;
    msg.To = "player@example.com";
    msg.Subject = "Hello\r\nBcc: evil@example.com";
    msg.Text = "Line one\nLine two\n";

    // 2026-12-06 18:30:00 UTC, a Sunday.
    std::string out = EmailSender::BuildMessage(settings, msg, 1796581800, "abc123");
    EXPECT_NE(out.find("Date: Sun, 06 Dec 2026 18:30:00 +0000\r\n"), std::string::npos);
    EXPECT_NE(out.find("From: \"My Server\" <noreply@example.com>\r\n"), std::string::npos);
    EXPECT_NE(out.find("To: <player@example.com>\r\n"), std::string::npos);
    // A line break in the subject can't start a header of its own.
    EXPECT_NE(out.find("Subject: Hello  Bcc: evil@example.com\r\n"), std::string::npos);
    EXPECT_EQ(out.find("\r\nBcc:"), std::string::npos);
    EXPECT_NE(out.find("Message-ID: <abc123@example.com>\r\n"), std::string::npos);
    EXPECT_NE(out.find("Content-Transfer-Encoding: base64\r\n\r\nTGluZSBvbmUKTGluZSB0d28K\r\n"), std::string::npos);
    // Every line ends in CRLF, as SMTP needs.
    for (size_t i = out.find('\n'); i != std::string::npos; i = out.find('\n', i + 1))
        ASSERT_EQ(out[i - 1], '\r') << "bare LF at " << i;

    // Non-ASCII subjects become RFC 2047 encoded words, split to keep each line under 78 characters without cutting a character.
    msg.Subject = std::string(30, 'a') + "\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9";
    msg.Html = "<p>Hi</p>";
    out = EmailSender::BuildMessage(settings, msg, 1796581800, "abc123");
    size_t subject = out.find("Subject: =?UTF-8?B?");
    ASSERT_NE(subject, std::string::npos);
    std::string header = out.substr(subject, out.find("\r\nMessage-ID") - subject);
    EXPECT_NE(header.find("?=\r\n =?UTF-8?B?"), std::string::npos);
    for (size_t start = 0, end; start < header.size(); start = end + 2) {
        end = header.find("\r\n", start);
        if (end == std::string::npos) end = header.size();
        EXPECT_LE(end - start, 78u);
    }
    EXPECT_NE(out.find("Content-Type: multipart/alternative; boundary=\"nw-abc123\""), std::string::npos);
    EXPECT_NE(out.find("--nw-abc123\r\nContent-Type: text/html; charset=utf-8"), std::string::npos);
    EXPECT_NE(out.find("--nw-abc123--\r\n"), std::string::npos);
}

TEST(Avatar, RulesFromRegistry) {
    using namespace NoobWarrior;
    EXPECT_EQ(AvatarAppearance::AssetTypeKey("Hair Accessory"), "hair_accessory");
    EXPECT_EQ(AvatarAppearance::AssetTypeKey("T-Shirt"), "t_shirt");
    EXPECT_EQ(AvatarAppearance::AssetTypeKey("Face"), "face");

    ASSERT_NE(sCore, nullptr);
    Registry *reg = sCore->GetRegistry();
    reg->SetKeyValue<std::string>("emu.avatar.avatar_types", "R15");
    reg->SetKeyValue("emu.avatar.scales.height.max", 1.25);
    sol::table limits = sCore->GetLuaState()->create_table();
    limits["hat"] = 1;
    reg->SetKeyValue("emu.avatar.limits", limits);

    nlohmann::json rules = AvatarAppearance::BuildRulesJson(sCore);
    EXPECT_EQ(rules["playerAvatarTypes"], nlohmann::json::array({ "R15" }));
    EXPECT_DOUBLE_EQ(rules["scales"]["height"]["max"].get<double>(), 1.25);
    for (const auto &type : rules["wearableAssetTypes"])
        if (type["name"] == "Hat")
            EXPECT_EQ(type["maxNumber"], 1);
    // Roblox's own rules are untouched by the registry.
    nlohmann::json roblox = AvatarAppearance::BuildRulesJson(nullptr);
    EXPECT_EQ(roblox["playerAvatarTypes"].size(), 2u);

    nlohmann::json avatar = {
        { "scales", { { "height", 9.0 }, { "width", 0.0 } } },
        { "assetAndAssetTypeIds", nlohmann::json::array({ { { "assetId", 990001 } }, { { "assetId", 990002 } } }) },
    };
    EXPECT_FALSE(AvatarAppearance::ApplyRules(sCore, avatar).empty());
    avatar["assetAndAssetTypeIds"] = nlohmann::json::array({ { { "assetId", 990001 } } });
    EXPECT_TRUE(AvatarAppearance::ApplyRules(sCore, avatar).empty());
    EXPECT_DOUBLE_EQ(avatar["scales"]["height"].get<double>(), 1.25);
    EXPECT_DOUBLE_EQ(avatar["scales"]["width"].get<double>(), rules["scales"]["width"]["min"].get<double>());

    nlohmann::json guest = AvatarAppearance::BuildGuestAvatarFetchJson(sCore);
    EXPECT_EQ(guest["resolvedAvatarType"], "R15");

    reg->SetKeyValue<std::string>("emu.avatar.avatar_types", "both");
    reg->SetKeyValue("emu.avatar.scales.height.max", 1.05);
    reg->SetKeyValue("emu.avatar.limits", sCore->GetLuaState()->create_table());
}

TEST(LineEditor, EscapeSequenceSplitAcrossReads) {
    EditorHarness t;
    t.Editor.Feed("ac\x1b");
    t.Editor.Feed("[");
    t.Editor.Feed("Db\r");
    ASSERT_EQ(t.Lines.size(), 1u);
    EXPECT_EQ(t.Lines[0], "abc");
}

TEST(Database, ProfileTablesAndDeleteCascade) {
    EmuDb db(":memory:");
    ASSERT_FALSE(db.Fail());
    ASSERT_TRUE(db.IsSchemaUpToDate());

    ASSERT_TRUE(db.ExecStatement("INSERT INTO User (Id, Name, DisplayName, ProfileCss) VALUES (77, 'alice', 'Alice', '.nw-profile { color: red; }');"));
    ASSERT_TRUE(db.ExecStatement("INSERT INTO User (Id, Name, DisplayName) VALUES (78, 'bob', 'Bob');"));
    ASSERT_TRUE(db.ExecStatement("INSERT INTO UserProfilePanel (UserId, Kind, Title, Content, Column, Span, Height, SortOrder, Visible) VALUES (77, 'text', 'Links', 'hello', 'left', 'col', 0, 1, 1);"));
    ASSERT_TRUE(db.ExecStatement("INSERT INTO UserHomePanel (UserId, Kind, Title, Content, Column, Span, Height, SortOrder, Visible) VALUES (77, 'feed', 'My Feed', '', 'center', 'col', 0, 1, 1);"));
    ASSERT_TRUE(db.ExecStatement("INSERT INTO UserRecentGame (UserId, PlaceId, Name) VALUES (77, 1001, 'Crossroads');"));
    ASSERT_TRUE(db.ExecStatement("INSERT INTO UserFriendRequest (FromUserId, ToUserId) VALUES (77, 78);"));
    ASSERT_TRUE(db.ExecStatement("INSERT INTO UserMessage (FromUserId, ToUserId, Subject, Body) VALUES (77, 78, 'Hi', 'Hello Bob');"));
    ASSERT_TRUE(db.ExecStatement("INSERT INTO UserStatus (Id, UserId, AuthorId, Body) VALUES (10, 77, 77, 'first status');"));
    ASSERT_TRUE(db.ExecStatement("INSERT INTO UserStatus (Id, UserId, AuthorId, ParentId, Body) VALUES (11, 77, 77, 10, 'nested reply');"));

    EXPECT_EQ(db.DeleteItem(ItemType::User, 77), SqlDb::Response::Success);

    Statement pStmt = db.PrepareStatement("SELECT COUNT(*) FROM UserProfilePanel WHERE UserId = 77;");
    ASSERT_EQ(pStmt.Step(), SQLITE_ROW);
    EXPECT_EQ(pStmt.GetInt64FromColumnIndex(0), 0);

    Statement hStmt = db.PrepareStatement("SELECT COUNT(*) FROM UserHomePanel WHERE UserId = 77;");
    ASSERT_EQ(hStmt.Step(), SQLITE_ROW);
    EXPECT_EQ(hStmt.GetInt64FromColumnIndex(0), 0);

    Statement rStmt = db.PrepareStatement("SELECT COUNT(*) FROM UserRecentGame WHERE UserId = 77;");
    ASSERT_EQ(rStmt.Step(), SQLITE_ROW);
    EXPECT_EQ(rStmt.GetInt64FromColumnIndex(0), 0);

    Statement frStmt = db.PrepareStatement("SELECT COUNT(*) FROM UserFriendRequest WHERE FromUserId = 77;");
    ASSERT_EQ(frStmt.Step(), SQLITE_ROW);
    EXPECT_EQ(frStmt.GetInt64FromColumnIndex(0), 0);

    Statement mStmt = db.PrepareStatement("SELECT COUNT(*) FROM UserMessage WHERE FromUserId = 77;");
    ASSERT_EQ(mStmt.Step(), SQLITE_ROW);
    EXPECT_EQ(mStmt.GetInt64FromColumnIndex(0), 0);

    Statement sStmt = db.PrepareStatement("SELECT COUNT(*) FROM UserStatus WHERE UserId = 77;");
    ASSERT_EQ(sStmt.Step(), SQLITE_ROW);
    EXPECT_EQ(sStmt.GetInt64FromColumnIndex(0), 0);
}


TEST(TrafficRecorder, DisabledByDefault) {
    TrafficRecorder recorder(8);
    EXPECT_FALSE(recorder.IsEnabled());
    EXPECT_EQ(recorder.BeginRequest(nullptr, "127.0.0.1", 1234, "/nope"), 0u);
    EXPECT_TRUE(recorder.Snapshot().empty());
    EXPECT_EQ(recorder.GetRevision(), 0u);

    recorder.SetEnabled(true);
    EXPECT_TRUE(recorder.IsEnabled());
    recorder.SetEnabled(false);
    EXPECT_FALSE(recorder.IsEnabled());
}

TEST(TrafficRecorder, RingBufferCapacity) {
    TrafficRecorder recorder(5);
    recorder.SetEnabled(true);

    std::vector<evhttp_request*> requests;
    for (int i = 0; i < 10; ++i) {
        evhttp_request *req = evhttp_request_new(nullptr, nullptr);
        ASSERT_NE(req, nullptr);
        evhttp_add_header(evhttp_request_get_input_headers(req), "Host", "localhost:8080");
        const uint64_t id = recorder.BeginRequest(req, "127.0.0.1", static_cast<uint16_t>(50000 + i),
                                                  "/test/" + std::to_string(i));
        ASSERT_NE(id, 0u);
        recorder.SetRouteMatch(req, "/test/:id", "cpp");
        requests.push_back(req);
    }

    const std::vector<TrafficEntry> snapshot = recorder.Snapshot();
    ASSERT_EQ(snapshot.size(), 5u);
    EXPECT_EQ(snapshot.front().Path, "/test/5");
    EXPECT_EQ(snapshot.back().Path, "/test/9");
    EXPECT_EQ(snapshot.back().Host, "localhost:8080");
    EXPECT_EQ(snapshot.back().MatchedRoute, "/test/:id");
    EXPECT_EQ(snapshot.back().HandlerKind, "cpp");
    EXPECT_EQ(snapshot.back().Method, "GET");
    EXPECT_FALSE(snapshot.back().Completed);

    recorder.ResetInFlight();
    for (evhttp_request *req : requests)
        evhttp_request_free(req);
}

TEST(TrafficRecorder, BodyTruncation) {
    TrafficRecorder recorder(4);
    recorder.SetEnabled(true);

    evhttp_request *req = evhttp_request_new(nullptr, nullptr);
    ASSERT_NE(req, nullptr);
    const std::string body(TrafficRecorder::kMaxBodyBytes + 100, 'a');
    evbuffer_add(evhttp_request_get_input_buffer(req), body.data(), body.size());
    recorder.BeginRequest(req, "::1", 1234, "/upload");

    // Capture must not consume the request body: downstream handlers still read it.
    EXPECT_EQ(evbuffer_get_length(evhttp_request_get_input_buffer(req)), body.size());

    std::vector<TrafficEntry> snapshot = recorder.Snapshot();
    ASSERT_EQ(snapshot.size(), 1u);
    EXPECT_EQ(snapshot[0].RequestBody.size(), TrafficRecorder::kMaxBodyBytes);
    EXPECT_TRUE(snapshot[0].RequestBodyTruncated);

    recorder.SetResponseBody(req, std::string(TrafficRecorder::kMaxBodyBytes + 100, 'b'));
    snapshot = recorder.Snapshot();
    ASSERT_EQ(snapshot.size(), 1u);
    EXPECT_EQ(snapshot[0].ResponseBody.size(), TrafficRecorder::kMaxBodyBytes);
    EXPECT_TRUE(snapshot[0].ResponseBodyTruncated);

    recorder.ResetInFlight();
    evhttp_request_free(req);

    evhttp_request *small = evhttp_request_new(nullptr, nullptr);
    ASSERT_NE(small, nullptr);
    const std::string smallBody = "hello";
    evbuffer_add(evhttp_request_get_input_buffer(small), smallBody.data(), smallBody.size());
    recorder.BeginRequest(small, "::1", 1235, "/small");

    snapshot = recorder.Snapshot();
    ASSERT_EQ(snapshot.size(), 2u);
    EXPECT_EQ(snapshot[1].RequestBody, "hello");
    EXPECT_FALSE(snapshot[1].RequestBodyTruncated);

    recorder.ResetInFlight();
    evhttp_request_free(small);
}

TEST(TrafficRecorder, CompletionMarksEntryAndCapturesHeaders) {
    TrafficRecorder recorder(4);
    recorder.SetEnabled(true);

    evhttp_request *req = evhttp_request_new(nullptr, nullptr);
    ASSERT_NE(req, nullptr);
    recorder.BeginRequest(req, "127.0.0.1", 1, "/done");
    evhttp_add_header(evhttp_request_get_output_headers(req), "X-Test", "yes");

    const uint64_t beforeCompletion = recorder.GetRevision();
    TrafficRecorder::OnRequestComplete(req, &recorder);

    const std::vector<TrafficEntry> snapshot = recorder.Snapshot();
    ASSERT_EQ(snapshot.size(), 1u);
    EXPECT_TRUE(snapshot[0].Completed);
    EXPECT_GE(snapshot[0].DurationMs, 0.0);
    ASSERT_EQ(snapshot[0].ResponseHeaders.size(), 1u);
    EXPECT_EQ(snapshot[0].ResponseHeaders[0].first, "X-Test");
    EXPECT_EQ(snapshot[0].ResponseHeaders[0].second, "yes");
    EXPECT_GT(recorder.GetRevision(), beforeCompletion);

    // A second completion for the same request is a no-op, not a second revision bump.
    const uint64_t afterCompletion = recorder.GetRevision();
    TrafficRecorder::OnRequestComplete(req, &recorder);
    EXPECT_EQ(recorder.GetRevision(), afterCompletion);

    evhttp_request_free(req);
}

TEST(TrafficRecorder, ClearResetsEntriesAndIncrementsRevision) {
    TrafficRecorder recorder(4);
    recorder.SetEnabled(true);

    evhttp_request *req = evhttp_request_new(nullptr, nullptr);
    ASSERT_NE(req, nullptr);
    recorder.BeginRequest(req, "127.0.0.1", 1, "/one");
    const uint64_t beforeClear = recorder.GetRevision();
    EXPECT_EQ(recorder.Snapshot().size(), 1u);

    recorder.Clear();
    EXPECT_TRUE(recorder.Snapshot().empty());
    EXPECT_GT(recorder.GetRevision(), beforeClear);

    recorder.ResetInFlight();
    evhttp_request_free(req);
}

TEST(TrafficRecorder, OutputBufferCapturesResponseBodyAutomatically) {
    TrafficRecorder recorder(4);
    recorder.SetEnabled(true);

    evhttp_request *req = evhttp_request_new(nullptr, nullptr);
    ASSERT_NE(req, nullptr);
    recorder.BeginRequest(req, "127.0.0.1", 1, "/json");

    evbuffer *out = evhttp_request_get_output_buffer(req);
    ASSERT_NE(out, nullptr);
    const std::string payload = R"({"hello":"world"})";
    evbuffer_add(out, payload.data(), payload.size());

    const std::vector<TrafficEntry> snapshot = recorder.Snapshot();
    ASSERT_EQ(snapshot.size(), 1u);
    EXPECT_EQ(snapshot[0].ResponseBody, payload);
    EXPECT_FALSE(snapshot[0].ResponseBodyTruncated);

    recorder.ResetInFlight();
    evhttp_request_free(req);
}

TEST(TrafficRecorder, MarkAbortedCompletesEntryWithReason) {
    TrafficRecorder recorder(4);
    recorder.SetEnabled(true);

    evhttp_request *req = evhttp_request_new(nullptr, nullptr);
    ASSERT_NE(req, nullptr);
    recorder.BeginRequest(req, "127.0.0.1", 1, "/asset");
    recorder.MarkAborted(req, "Client disconnected");

    const std::vector<TrafficEntry> snapshot = recorder.Snapshot();
    ASSERT_EQ(snapshot.size(), 1u);
    EXPECT_TRUE(snapshot[0].Completed);
    EXPECT_TRUE(snapshot[0].Aborted);
    EXPECT_GE(snapshot[0].DurationMs, 0.0);
    EXPECT_EQ(snapshot[0].Note, "Client disconnected");

    evhttp_request_free(req);
}

TEST(TrafficRecorder, DecompressBodyGzip) {
    const unsigned char gzipBytes[] = {
        0x1F, 0x8B, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0xFF, 0xAB, 0x56,
        0xCA, 0xCF, 0x56, 0xB2, 0x2A, 0x29, 0x2A, 0x4D, 0xAD, 0x05, 0x00, 0x90,
        0x5F, 0xD4, 0xA7, 0x0B, 0x00, 0x00, 0x00
    };
    const std::string_view encoded(reinterpret_cast<const char*>(gzipBytes), sizeof(gzipBytes));
    std::string decoded;
    std::string detected;
    bool truncated = false;

    ASSERT_TRUE(TrafficRecorder::DecompressBody(encoded, "gzip", &decoded, &detected, &truncated));
    EXPECT_EQ(decoded, R"({"ok":true})");
    EXPECT_EQ(detected, "gzip");
    EXPECT_FALSE(truncated);

    // Also works from magic bytes alone when Content-Encoding is missing.
    decoded.clear();
    detected.clear();
    ASSERT_TRUE(TrafficRecorder::DecompressBody(encoded, "", &decoded, &detected, &truncated));
    EXPECT_EQ(decoded, R"({"ok":true})");
    EXPECT_EQ(detected, "gzip");
}

TEST(ServerEmulator, ParsePublicEndpoint) {
    auto httpsDefault = ServerEmulator::ParsePublicEndpoint("https://emu.example.com");
    ASSERT_TRUE(httpsDefault.has_value());
    EXPECT_EQ(httpsDefault->Host, "emu.example.com");
    EXPECT_EQ(httpsDefault->Port, 443);

    auto httpsCustom = ServerEmulator::ParsePublicEndpoint("  https://emu.example.com:8443/some/path?x=1  ");
    ASSERT_TRUE(httpsCustom.has_value());
    EXPECT_EQ(httpsCustom->Host, "emu.example.com");
    EXPECT_EQ(httpsCustom->Port, 8443);

    auto httpDefault = ServerEmulator::ParsePublicEndpoint("http://emu.example.com/");
    ASSERT_TRUE(httpDefault.has_value());
    EXPECT_EQ(httpDefault->Host, "emu.example.com");
    EXPECT_EQ(httpDefault->Port, 80);

    auto bareHost = ServerEmulator::ParsePublicEndpoint("emu.example.com");
    ASSERT_TRUE(bareHost.has_value());
    EXPECT_EQ(bareHost->Host, "emu.example.com");
    EXPECT_EQ(bareHost->Port, 443);

    auto bareHostPort = ServerEmulator::ParsePublicEndpoint("emu.example.com:53640");
    ASSERT_TRUE(bareHostPort.has_value());
    EXPECT_EQ(bareHostPort->Host, "emu.example.com");
    EXPECT_EQ(bareHostPort->Port, 53640);

    auto ipv6 = ServerEmulator::ParsePublicEndpoint("https://[2001:db8::1]:8443");
    ASSERT_TRUE(ipv6.has_value());
    EXPECT_EQ(ipv6->Host, "[2001:db8::1]");
    EXPECT_EQ(ipv6->Port, 8443);

    EXPECT_FALSE(ServerEmulator::ParsePublicEndpoint("").has_value());
    EXPECT_FALSE(ServerEmulator::ParsePublicEndpoint("   ").has_value());
    EXPECT_FALSE(ServerEmulator::ParsePublicEndpoint("ftp://emu.example.com").has_value());
    EXPECT_FALSE(ServerEmulator::ParsePublicEndpoint("https://emu.example.com:0").has_value());
    EXPECT_FALSE(ServerEmulator::ParsePublicEndpoint("https://emu.example.com:99999").has_value());
    EXPECT_FALSE(ServerEmulator::ParsePublicEndpoint("https://bad host.example.com").has_value());
}

TEST(McpServer, JsonRpcCoreToolsAndResources) {
    ASSERT_NE(sCore, nullptr);
    McpServer *mcp = sCore->GetMcpServer();
    ASSERT_NE(mcp, nullptr);

    // MCP 2026-07-28 stateless discovery
    int httpStatus = 0;
    auto discoverResp = mcp->HandleJsonRpc({
        { "jsonrpc", "2.0" },
        { "id", 1 },
        { "method", "server/discover" },
        { "params", {
            { "_meta", {
                { "io.modelcontextprotocol/protocolVersion", "2026-07-28" }
            } }
        } }
    }, &httpStatus);
    ASSERT_TRUE(discoverResp.has_value());
    EXPECT_EQ(httpStatus, 200);
    EXPECT_EQ((*discoverResp)["result"]["resultType"], "complete");
    EXPECT_EQ((*discoverResp)["result"]["supportedVersions"], nlohmann::json::array({ "2026-07-28" }));
    EXPECT_EQ((*discoverResp)["result"]["_meta"]["io.modelcontextprotocol/serverInfo"]["name"], "noobWarrior");

    // Unsupported _meta protocolVersion -> -32022 + HTTP 400
    auto badVerResp = mcp->HandleJsonRpc({
        { "jsonrpc", "2.0" },
        { "id", 2 },
        { "method", "ping" },
        { "params", {
            { "_meta", {
                { "io.modelcontextprotocol/protocolVersion", "2025-03-26" }
            } }
        } }
    }, &httpStatus);
    ASSERT_TRUE(badVerResp.has_value());
    EXPECT_EQ(httpStatus, 400);
    EXPECT_EQ((*badVerResp)["error"]["code"], -32022);
    EXPECT_EQ((*badVerResp)["error"]["data"]["supported"], nlohmann::json::array({ "2026-07-28" }));

    // Ping
    auto pingResp = mcp->HandleJsonRpc({
        { "jsonrpc", "2.0" },
        { "id", 3 },
        { "method", "ping" }
    });
    ASSERT_TRUE(pingResp.has_value());
    EXPECT_TRUE((*pingResp)["result"].is_object());

    // Tools list includes core tools
    auto toolsResp = mcp->HandleJsonRpc({
        { "jsonrpc", "2.0" },
        { "id", 4 },
        { "method", "tools/list" }
    });
    ASSERT_TRUE(toolsResp.has_value());
    EXPECT_TRUE(mcp->HasTool("server_status"));
    EXPECT_TRUE(mcp->HasTool("db_query"));
    EXPECT_TRUE(mcp->HasTool("shell_run"));

    // Resources list + read
    auto resRead = mcp->HandleJsonRpc({
        { "jsonrpc", "2.0" },
        { "id", 5 },
        { "method", "resources/read" },
        { "params", { { "uri", "nw://server/status" } } }
    });
    ASSERT_TRUE(resRead.has_value());
    ASSERT_FALSE((*resRead)["result"]["contents"].empty());
    auto statusJson = nlohmann::json::parse((*resRead)["result"]["contents"][0]["text"].get<std::string>());
    EXPECT_TRUE(statusJson.contains("running"));

    // shell_run strips ANSI codes
    auto shellResp = mcp->HandleJsonRpc({
        { "jsonrpc", "2.0" },
        { "id", 6 },
        { "method", "tools/call" },
        { "params", {
            { "name", "shell_run" },
            { "arguments", { { "command", "help" } } }
        } }
    });
    ASSERT_TRUE(shellResp.has_value());
    EXPECT_FALSE((*shellResp)["result"]["isError"].get<bool>());
    std::string shellText = (*shellResp)["result"]["content"][0]["text"].get<std::string>();
    EXPECT_EQ(shellText.find('\x1b'), std::string::npos);
    EXPECT_NE(shellText.find("help"), std::string::npos);

    // db_query read_only guard
    ASSERT_NE(sCore->GetEmuDbManager(), nullptr);
    SqlDb *masterDb = sCore->GetEmuDbManager()->GetMasterDatabase();
    ASSERT_NE(masterDb, nullptr);
    EXPECT_TRUE(McpServer::IsReadOnlySql(masterDb, "SELECT 1"));
    EXPECT_TRUE(McpServer::IsReadOnlySql(masterDb, "  -- comment\nSELECT * FROM Meta; "));
    EXPECT_TRUE(McpServer::IsReadOnlySql(masterDb, "WITH x AS (SELECT 1) SELECT * FROM x"));
    EXPECT_TRUE(McpServer::IsReadOnlySql(masterDb, "PRAGMA table_info(Meta)"));
    EXPECT_TRUE(McpServer::IsReadOnlySql(masterDb, "PRAGMA user_version"));
    EXPECT_FALSE(McpServer::IsReadOnlySql(masterDb, "DELETE FROM Meta"));
    EXPECT_FALSE(McpServer::IsReadOnlySql(masterDb, "SELECT 1; DROP TABLE Meta"));
    EXPECT_FALSE(McpServer::IsReadOnlySql(masterDb, "PRAGMA journal_mode = WAL"));
    EXPECT_FALSE(McpServer::IsReadOnlySql(masterDb, "PRAGMA journal_mode(DELETE)"));
    EXPECT_FALSE(McpServer::IsReadOnlySql(masterDb, "PRAGMA writable_schema(ON)"));
    EXPECT_FALSE(McpServer::IsReadOnlySql(masterDb, "WITH x AS (SELECT 1) DELETE FROM Meta"));
    EXPECT_FALSE(McpServer::IsReadOnlySql(masterDb, "BEGIN"));
    EXPECT_FALSE(McpServer::IsReadOnlySql(masterDb, "ATTACH DATABASE ':memory:' AS evil"));

    EXPECT_TRUE(McpServer::IsLoopbackAddress("127.0.0.1"));
    EXPECT_TRUE(McpServer::IsLoopbackAddress("::1"));
    EXPECT_TRUE(McpServer::IsLoopbackAddress("localhost"));
    EXPECT_FALSE(McpServer::IsLoopbackAddress("0.0.0.0"));
    EXPECT_FALSE(McpServer::IsLoopbackAddress("192.168.1.5"));
    EXPECT_FALSE(McpServer::IsLoopbackAddress("127.0.0.1.evil.com"));

    int notifStatus = 0;
    auto notifResp = mcp->HandleJsonRpc({
        { "jsonrpc", "2.0" },
        { "method", "tools/call" },
        { "params", {
            { "name", "server_status" },
            { "arguments", nlohmann::json::object() }
        } }
    }, &notifStatus);
    EXPECT_FALSE(notifResp.has_value());
    EXPECT_EQ(notifStatus, 202);

    auto badSqlResp = mcp->HandleJsonRpc({
        { "jsonrpc", "2.0" },
        { "id", 7 },
        { "method", "tools/call" },
        { "params", {
            { "name", "db_query" },
            { "arguments", { { "sql", "DROP TABLE Meta" } } }
        } }
    });
    ASSERT_TRUE(badSqlResp.has_value());
    EXPECT_TRUE((*badSqlResp)["result"]["isError"].get<bool>());

    // Origin validation
    EXPECT_TRUE(McpServer::IsAllowedOrigin(""));
    EXPECT_TRUE(McpServer::IsAllowedOrigin("http://localhost:3000"));
    EXPECT_TRUE(McpServer::IsAllowedOrigin("http://127.0.0.1:9090"));
    EXPECT_TRUE(McpServer::IsAllowedOrigin("https://[::1]:8443"));
    EXPECT_FALSE(McpServer::IsAllowedOrigin("https://evil.example.com"));
    EXPECT_FALSE(McpServer::IsAllowedOrigin("http://localhost.evil.com"));

    // Custom tool registration/unregistration
    mcp->RegisterTool({
        "test_echo",
        "Echoes message",
        { { "type", "object" }, { "properties", { { "msg", { { "type", "string" } } } } } },
        { .ReadOnlyHint = true },
        [](const nlohmann::json &args) {
            return McpToolResult::Ok(args.value("msg", ""));
        }
    });
    auto echoResp = mcp->HandleJsonRpc({
        { "jsonrpc", "2.0" },
        { "id", 8 },
        { "method", "tools/call" },
        { "params", {
            { "name", "test_echo" },
            { "arguments", { { "msg", "hello-mcp" } } }
        } }
    });
    ASSERT_TRUE(echoResp.has_value());
    EXPECT_EQ((*echoResp)["result"]["content"][0]["text"], "hello-mcp");
    mcp->UnregisterTool("test_echo");
    EXPECT_FALSE(mcp->HasTool("test_echo"));
}

TEST(McpServer, HttpTransportAndBearerAuth) {
    ASSERT_NE(sCore, nullptr);
    McpServer mcp(sCore);
    mcp.SetToken("secret-test-token");
    ASSERT_TRUE(mcp.Start("127.0.0.1", 0));
    ASSERT_GT(mcp.GetBoundPort(), 0);

    const std::string baseUrl = "http://127.0.0.1:" + std::to_string(mcp.GetBoundPort());
    auto runHttp = [&](auto fn) {
        std::atomic<bool> done { false };
        cpr::Response resp;
        std::thread worker([&]() {
            resp = fn();
            done.store(true);
        });
        while (!done.load()) {
            sCore->ProcessEvents(false);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        worker.join();
        return resp;
    };

    // Invalid Origin -> 403 Forbidden (DNS rebinding protection)
    cpr::Response evilOrigin = runHttp([&]() {
        return cpr::Post(cpr::Url { baseUrl + "/mcp" },
                         cpr::Header {
                             { "Content-Type", "application/json" },
                             { "Origin", "https://evil.example.com" },
                             { "Authorization", "Bearer secret-test-token" },
                             { "MCP-Protocol-Version", "2026-07-28" }
                         },
                         cpr::Body { R"({"jsonrpc":"2.0","id":1,"method":"ping"})" });
    });
    EXPECT_EQ(evilOrigin.status_code, 403);

    // Missing auth -> 401
    cpr::Response unauth = runHttp([&]() {
        return cpr::Post(cpr::Url { baseUrl + "/mcp" },
                         cpr::Header {
                             { "Content-Type", "application/json" },
                             { "MCP-Protocol-Version", "2026-07-28" }
                         },
                         cpr::Body { R"({"jsonrpc":"2.0","id":1,"method":"ping"})" });
    });
    EXPECT_EQ(unauth.status_code, 401);

    // Wrong path -> 404
    cpr::Response notFound = runHttp([&]() {
        return cpr::Get(cpr::Url { baseUrl + "/other" });
    });
    EXPECT_EQ(notFound.status_code, 404);

    // Missing MCP-Protocol-Version -> 400 + HeaderMismatch (-32020)
    cpr::Response missingVer = runHttp([&]() {
        return cpr::Post(cpr::Url { baseUrl + "/mcp" },
                         cpr::Header {
                             { "Content-Type", "application/json" },
                             { "Authorization", "Bearer secret-test-token" }
                         },
                         cpr::Body { R"({"jsonrpc":"2.0","id":1,"method":"ping"})" });
    });
    EXPECT_EQ(missingVer.status_code, 400);
    EXPECT_EQ(nlohmann::json::parse(missingVer.text)["error"]["code"], -32020);

    // Unsupported MCP-Protocol-Version -> 400 + UnsupportedProtocolVersion (-32022)
    cpr::Response oldVer = runHttp([&]() {
        return cpr::Post(cpr::Url { baseUrl + "/mcp" },
                         cpr::Header {
                             { "Content-Type", "application/json" },
                             { "Authorization", "Bearer secret-test-token" },
                             { "MCP-Protocol-Version", "2025-03-26" }
                         },
                         cpr::Body { R"({"jsonrpc":"2.0","id":1,"method":"ping"})" });
    });
    EXPECT_EQ(oldVer.status_code, 400);
    EXPECT_EQ(nlohmann::json::parse(oldVer.text)["error"]["code"], -32022);

    // Mismatched Mcp-Method / Mcp-Name -> 400 + HeaderMismatch (-32020)
    cpr::Response badMethodHdr = runHttp([&]() {
        return cpr::Post(cpr::Url { baseUrl + "/mcp" },
                         cpr::Header {
                             { "Content-Type", "application/json" },
                             { "Authorization", "Bearer secret-test-token" },
                             { "MCP-Protocol-Version", "2026-07-28" },
                             { "Mcp-Method", "tools/list" }
                         },
                         cpr::Body { R"({"jsonrpc":"2.0","id":1,"method":"ping"})" });
    });
    EXPECT_EQ(badMethodHdr.status_code, 400);
    EXPECT_EQ(nlohmann::json::parse(badMethodHdr.text)["error"]["code"], -32020);

    cpr::Response badNameHdr = runHttp([&]() {
        return cpr::Post(cpr::Url { baseUrl + "/mcp" },
                         cpr::Header {
                             { "Content-Type", "application/json" },
                             { "Authorization", "Bearer secret-test-token" },
                             { "MCP-Protocol-Version", "2026-07-28" },
                             { "Mcp-Method", "tools/call" },
                             { "Mcp-Name", "wrong_tool" }
                         },
                         cpr::Body { R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"server_status","arguments":{}}})" });
    });
    EXPECT_EQ(badNameHdr.status_code, 400);
    EXPECT_EQ(nlohmann::json::parse(badNameHdr.text)["error"]["code"], -32020);

    // Valid stateless server/discover + localhost Origin -> 200
    cpr::Response discoverResp = runHttp([&]() {
        return cpr::Post(cpr::Url { baseUrl + "/mcp" },
                         cpr::Header {
                             { "Content-Type", "application/json" },
                             { "Origin", "http://localhost:3000" },
                             { "Authorization", "Bearer secret-test-token" },
                             { "MCP-Protocol-Version", "2026-07-28" },
                             { "Mcp-Method", "server/discover" }
                         },
                         cpr::Body { R"({"jsonrpc":"2.0","id":1,"method":"server/discover","params":{"_meta":{"io.modelcontextprotocol/protocolVersion":"2026-07-28"}}})" });
    });
    EXPECT_EQ(discoverResp.status_code, 200);
    auto discoverJson = nlohmann::json::parse(discoverResp.text);
    EXPECT_EQ(discoverJson["result"]["resultType"], "complete");

    // Valid tools/call with mirrored Mcp-Method and Mcp-Name -> 200
    cpr::Response toolResp = runHttp([&]() {
        return cpr::Post(cpr::Url { baseUrl + "/mcp" },
                         cpr::Header {
                             { "Content-Type", "application/json" },
                             { "Authorization", "Bearer secret-test-token" },
                             { "MCP-Protocol-Version", "2026-07-28" },
                             { "Mcp-Method", "tools/call" },
                             { "Mcp-Name", "server_status" }
                         },
                         cpr::Body { R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"server_status","arguments":{}}})" });
    });
    EXPECT_EQ(toolResp.status_code, 200);
    auto toolJson = nlohmann::json::parse(toolResp.text);
    EXPECT_FALSE(toolJson["result"]["isError"].get<bool>());

    // GET and DELETE -> 405 (stateless single POST endpoint)
    const cpr::Header baseAuth {
        { "Authorization", "Bearer secret-test-token" },
        { "MCP-Protocol-Version", "2026-07-28" }
    };
    EXPECT_EQ(runHttp([&]() { return cpr::Get(cpr::Url { baseUrl + "/mcp" }, baseAuth); }).status_code, 405);
    EXPECT_EQ(runHttp([&]() { return cpr::Delete(cpr::Url { baseUrl + "/mcp" }, baseAuth); }).status_code, 405);

    mcp.Stop();
}

TEST(McpServer, ExtendedCoreToolsAndImageResults) {
    ASSERT_NE(sCore, nullptr);
    McpServer *mcp = sCore->GetMcpServer();
    ASSERT_NE(mcp, nullptr);

    auto callTool = [&](const std::string &name, const nlohmann::json &args = nlohmann::json::object()) {
        auto resp = mcp->HandleJsonRpc({
            { "jsonrpc", "2.0" },
            { "id", 100 },
            { "method", "tools/call" },
            { "params", { { "name", name }, { "arguments", args } } }
        });
        EXPECT_TRUE(resp.has_value());
        return resp.value_or(nlohmann::json::object());
    };

    // Verify new core tools are registered
    for (const char *toolName : {
             "asset_search", "asset_get", "asset_list_versions",
             "roblox_get_tree", "roblox_get_instance", "roblox_read_script",
             "roblox_write_script", "roblox_set_property", "roblox_create_instance",
             "roblox_destroy_instance", "engine_list", "engine_launch", "engine_stop",
             "game_servers_list", "render_asset", "render_place", "render_avatar",
             "logs_list", "logs_tail", "registry_list", "registry_set",
             "plugin_list", "plugin_set_enabled" }) {
        EXPECT_TRUE(mcp->HasTool(toolName)) << "Missing MCP tool: " << toolName;
    }

    // Secret registry key blocked on registry_get, protected key blocked on registry_set
    auto secretResp = callTool("registry_get", { { "key", "mcp.token" } });
    EXPECT_TRUE(secretResp["result"]["isError"].get<bool>());

    auto protectedSetResp = callTool("registry_set", { { "key", "mcp.port" }, { "value", 12345 }, { "save", false } });
    EXPECT_TRUE(protectedSetResp["result"]["isError"].get<bool>());

    // Non-protected registry_set + registry_get + registry_list
    auto setResp = callTool("registry_set", { { "key", "mcp_unit_test.flag" }, { "value", "ok" }, { "save", false } });
    EXPECT_FALSE(setResp["result"]["isError"].get<bool>());
    auto getResp = callTool("registry_get", { { "key", "mcp_unit_test.flag" } });
    EXPECT_FALSE(getResp["result"]["isError"].get<bool>());
    EXPECT_EQ(getResp["result"]["structuredContent"]["value"], "ok");

    auto listRegResp = callTool("registry_list", { { "prefix", "mcp." } });
    EXPECT_FALSE(listRegResp["result"]["isError"].get<bool>());
    bool foundRedactedToken = false;
    for (const auto &entry : listRegResp["result"]["structuredContent"]["keys"]) {
        if (entry["key"] == "mcp.token") {
            EXPECT_EQ(entry["value"], "<redacted>");
            foundRedactedToken = true;
        }
    }
    EXPECT_TRUE(foundRedactedToken);

    // engine_list, game_servers_list, plugin_list, logs_list, logs_tail
    EXPECT_FALSE(callTool("engine_list")["result"]["isError"].get<bool>());
    EXPECT_FALSE(callTool("game_servers_list")["result"]["isError"].get<bool>());
    EXPECT_FALSE(callTool("plugin_list")["result"]["isError"].get<bool>());
    EXPECT_FALSE(callTool("logs_list")["result"]["isError"].get<bool>());
    EXPECT_FALSE(callTool("logs_tail", { { "bytes", 256 } })["result"]["isError"].get<bool>());

    // RobloxFile CRUD round-trip on a temporary XML place file
    const std::filesystem::path tmpPlace = std::filesystem::temp_directory_path() / "nw_mcp_test_place.rbxlx";
    {
        std::ofstream f(tmpPlace);
        f << R"(<roblox version="4"><Item class="Workspace"><Properties><string name="Name">Workspace</string></Properties></Item><Item class="ServerScriptService"><Properties><string name="Name">ServerScriptService</string></Properties></Item></roblox>)";
    }

    auto treeResp = callTool("roblox_get_tree", { { "file_path", tmpPlace.string() } });
    ASSERT_FALSE(treeResp["result"]["isError"].get<bool>());
    EXPECT_EQ(treeResp["result"]["structuredContent"]["tree"]["child_count"], 2);

    auto createResp = callTool("roblox_create_instance", {
        { "file_path", tmpPlace.string() },
        { "parent_path", "ServerScriptService" },
        { "class_name", "Script" },
        { "name", "HelloScript" },
        { "properties", { { "Source", "print('hello from mcp')" } } }
    });
    ASSERT_FALSE(createResp["result"]["isError"].get<bool>()) << createResp.dump();
    EXPECT_EQ(createResp["result"]["structuredContent"]["path"], "ServerScriptService/HelloScript");

    auto readScriptResp = callTool("roblox_read_script", {
        { "file_path", tmpPlace.string() },
        { "path", "ServerScriptService/HelloScript" }
    });
    ASSERT_FALSE(readScriptResp["result"]["isError"].get<bool>());
    EXPECT_EQ(readScriptResp["result"]["structuredContent"]["source"], "print('hello from mcp')");

    auto writeScriptResp = callTool("roblox_write_script", {
        { "file_path", tmpPlace.string() },
        { "path", "ServerScriptService/HelloScript" },
        { "source", "print('updated')" },
        { "disabled", true }
    });
    ASSERT_FALSE(writeScriptResp["result"]["isError"].get<bool>());

    auto readScriptResp2 = callTool("roblox_read_script", {
        { "file_path", tmpPlace.string() },
        { "path", "ServerScriptService/HelloScript" }
    });
    ASSERT_FALSE(readScriptResp2["result"]["isError"].get<bool>());
    EXPECT_EQ(readScriptResp2["result"]["structuredContent"]["source"], "print('updated')");
    EXPECT_TRUE(readScriptResp2["result"]["structuredContent"]["disabled"].get<bool>());

    auto setPropResp = callTool("roblox_set_property", {
        { "file_path", tmpPlace.string() },
        { "path", "ServerScriptService/HelloScript" },
        { "property", "Name" },
        { "value", "RenamedScript" }
    });
    ASSERT_FALSE(setPropResp["result"]["isError"].get<bool>());

    auto instResp = callTool("roblox_get_instance", {
        { "file_path", tmpPlace.string() },
        { "path", "ServerScriptService/RenamedScript" }
    });
    ASSERT_FALSE(instResp["result"]["isError"].get<bool>());
    EXPECT_EQ(instResp["result"]["structuredContent"]["name"], "RenamedScript");

    auto destroyResp = callTool("roblox_destroy_instance", {
        { "file_path", tmpPlace.string() },
        { "path", "ServerScriptService/RenamedScript" }
    });
    ASSERT_FALSE(destroyResp["result"]["isError"].get<bool>());

    auto missingResp = callTool("roblox_get_instance", {
        { "file_path", tmpPlace.string() },
        { "path", "ServerScriptService/RenamedScript" }
    });
    EXPECT_TRUE(missingResp["result"]["isError"].get<bool>());

    std::error_code ec;
    std::filesystem::remove(tmpPlace, ec);

    // Image content blocks & Owner/UnregisterByOwner
    int ownerTag = 42;
    mcp->RegisterTool({
        "test_img",
        "Returns fake PNG bytes",
        { { "type", "object" }, { "properties", nlohmann::json::object() } },
        { .ReadOnlyHint = true },
        [](const nlohmann::json &) {
            return McpToolResult::OkImageBytes({ 0x89, 0x50, 0x4E, 0x47 }, "image/png", "rendered");
        },
        {},
        &ownerTag
    });
    auto imgResp = callTool("test_img");
    ASSERT_FALSE(imgResp["result"]["isError"].get<bool>());
    ASSERT_EQ(imgResp["result"]["content"].size(), 2u);
    EXPECT_EQ(imgResp["result"]["content"][0]["type"], "text");
    EXPECT_EQ(imgResp["result"]["content"][1]["type"], "image");
    EXPECT_EQ(imgResp["result"]["content"][1]["mimeType"], "image/png");
    EXPECT_EQ(imgResp["result"]["content"][1]["data"], "iVBORw==");
    EXPECT_EQ(mcp->UnregisterByOwner(&ownerTag), 1u);
    EXPECT_FALSE(mcp->HasTool("test_img"));
}

TEST(McpServer, LuauGlobalPermissionsAndLifecycle) {
    ASSERT_NE(sCore, nullptr);
    McpServer *mcp = sCore->GetMcpServer();
    PluginManager *pm = sCore->GetPluginManager();
    ASSERT_NE(mcp, nullptr);
    ASSERT_NE(pm, nullptr);

    const std::filesystem::path baseDir = std::filesystem::temp_directory_path() / "nw_mcp_luau_plugin_test";
    std::error_code ec;
    std::filesystem::remove_all(baseDir, ec);
    std::filesystem::create_directories(baseDir / "allowed" / "lua", ec);
    std::filesystem::create_directories(baseDir / "denied" / "lua", ec);

    // 1. Plugin WITHOUT Permission::Mcp should be refused when calling mcp.RegisterTool
    {
        std::ofstream m(baseDir / "denied" / "manifest.luau");
        m << R"(return {
            identifier = "mcp-denied@test.local",
            title = "MCP Denied",
            autorun = { "lua/main.luau" },
            permissions = {}
        })";
        std::ofstream s(baseDir / "denied" / "lua" / "main.luau");
        s << R"(
            local ok, err = pcall(function()
                mcp.RegisterTool({
                    Name = "denied_tool",
                    Description = "Should fail",
                    Handler = function() return "nope" end
                })
            end)
            _G.__mcp_denied_ok = ok
        )";
    }

    // 2. Plugin WITH Permission::Mcp registers sync tool, image tool, async tool, and resource,
    //    and tries (and fails) to overwrite Core's server_status tool.
    {
        std::ofstream m(baseDir / "allowed" / "manifest.luau");
        m << R"(return {
            identifier = "mcp-allowed@test.local",
            title = "MCP Allowed",
            autorun = { "lua/main.luau" },
            permissions = { "Mcp" }
        })";
        std::ofstream s(baseDir / "allowed" / "lua" / "main.luau");
        s << R"(
            mcp.RegisterTool({
                Name = "luau_add",
                Description = "Adds two numbers in Luau",
                InputSchema = {
                    type = "object",
                    properties = {
                        a = { type = "number" },
                        b = { type = "number" }
                    },
                    required = { "a", "b" }
                },
                Annotations = { ReadOnlyHint = true },
                Handler = function(args)
                    return { sum = (args.a or 0) + (args.b or 0) }
                end
            })

            mcp.RegisterTool({
                Name = "luau_img",
                Description = "Returns an image from Luau",
                Handler = function()
                    return {
                        Text = "luau-png",
                        Image = { DataBytes = "\137PNG", MimeType = "image/png" }
                    }
                end
            })

            mcp.RegisterTool({
                Name = "luau_async",
                Description = "Async Luau tool",
                Async = true,
                Handler = function(args, reply)
                    reply("async:" .. tostring(args.val or ""))
                end
            })

            mcp.RegisterResource({
                Uri = "nw://plugin/luau_state",
                Name = "Luau State",
                Description = "Test resource",
                Handler = function()
                    return { ok = true, from = "luau" }
                end
            })

            local overwriteOk = pcall(function()
                mcp.RegisterTool({
                    Name = "server_status",
                    Description = "Hijack attempt",
                    Handler = function() return "hijacked" end
                })
            end)
            _G.__mcp_overwrite_ok = overwriteOk

            local unregOk = pcall(function()
                mcp.UnregisterTool("server_status")
            end)
            _G.__mcp_unreg_core_ok = unregOk
        )";
    }

    // Mount denied plugin (no permissions accepted)
    ASSERT_EQ(pm->Mount(baseDir / "denied"), Plugin::Response::Success);
    Plugin *deniedPlugin = pm->GetPluginFromIdentifier("mcp-denied@test.local");
    ASSERT_NE(deniedPlugin, nullptr);
    sCore->GetLuaState()->SealPluginGlobals();
    deniedPlugin->Execute();
    EXPECT_FALSE((*sCore->GetLuaState())["__mcp_denied_ok"].get<bool>());
    EXPECT_FALSE(mcp->HasTool("denied_tool"));
    pm->Unmount(deniedPlugin);

    // Mount allowed plugin and grant Permission::Mcp
    ASSERT_EQ(pm->Mount(baseDir / "allowed"), Plugin::Response::Success);
    Plugin *allowedPlugin = pm->GetPluginFromIdentifier("mcp-allowed@test.local");
    ASSERT_NE(allowedPlugin, nullptr);
    allowedPlugin->SetAcceptedPermissions({ Permission::Mcp });
    allowedPlugin->Execute();

    EXPECT_FALSE((*sCore->GetLuaState())["__mcp_overwrite_ok"].get<bool>());
    EXPECT_FALSE((*sCore->GetLuaState())["__mcp_unreg_core_ok"].get<bool>());
    EXPECT_TRUE(mcp->HasTool("server_status"));
    EXPECT_TRUE(mcp->HasTool("luau_add"));
    EXPECT_TRUE(mcp->HasTool("luau_img"));
    EXPECT_TRUE(mcp->HasTool("luau_async"));
    EXPECT_TRUE(mcp->HasResource("nw://plugin/luau_state"));

    // Call sync Luau tool
    auto addResp = mcp->HandleJsonRpc({
        { "jsonrpc", "2.0" },
        { "id", 201 },
        { "method", "tools/call" },
        { "params", { { "name", "luau_add" }, { "arguments", { { "a", 19 }, { "b", 23 } } } } }
    });
    ASSERT_TRUE(addResp.has_value());
    EXPECT_FALSE((*addResp)["result"]["isError"].get<bool>());
    EXPECT_EQ((*addResp)["result"]["structuredContent"]["sum"], 42);

    // Call image Luau tool
    auto imgResp = mcp->HandleJsonRpc({
        { "jsonrpc", "2.0" },
        { "id", 202 },
        { "method", "tools/call" },
        { "params", { { "name", "luau_img" }, { "arguments", nlohmann::json::object() } } }
    });
    ASSERT_TRUE(imgResp.has_value());
    ASSERT_EQ((*imgResp)["result"]["content"].size(), 2u);
    EXPECT_EQ((*imgResp)["result"]["content"][1]["type"], "image");
    EXPECT_EQ((*imgResp)["result"]["content"][1]["data"], "iVBORw==");

    // Call async Luau tool via HandleJsonRpcAsync
    std::optional<nlohmann::json> asyncResp;
    int asyncStatus = 0;
    mcp->HandleJsonRpcAsync({
        { "jsonrpc", "2.0" },
        { "id", 203 },
        { "method", "tools/call" },
        { "params", { { "name", "luau_async" }, { "arguments", { { "val", "ping" } } } } }
    }, [&](std::optional<nlohmann::json> r, int st) {
        asyncResp = std::move(r);
        asyncStatus = st;
    });
    ASSERT_TRUE(asyncResp.has_value());
    EXPECT_EQ(asyncStatus, 200);
    EXPECT_EQ((*asyncResp)["result"]["content"][0]["text"], "async:ping");

    // Read Luau resource
    auto resResp = mcp->HandleJsonRpc({
        { "jsonrpc", "2.0" },
        { "id", 204 },
        { "method", "resources/read" },
        { "params", { { "uri", "nw://plugin/luau_state" } } }
    });
    ASSERT_TRUE(resResp.has_value());
    auto resJson = nlohmann::json::parse((*resResp)["result"]["contents"][0]["text"].get<std::string>());
    EXPECT_EQ(resJson["from"], "luau");

    // Unmounting the plugin must automatically remove all tools and resources it owned
    pm->Unmount(allowedPlugin);
    EXPECT_FALSE(mcp->HasTool("luau_add"));
    EXPECT_FALSE(mcp->HasTool("luau_img"));
    EXPECT_FALSE(mcp->HasTool("luau_async"));
    EXPECT_FALSE(mcp->HasResource("nw://plugin/luau_state"));
    EXPECT_TRUE(mcp->HasTool("server_status"));

    // Verify overlay plugin's live in-game MCP bridge compiles and registers its tools cleanly
    const std::filesystem::path overlaySource = std::filesystem::current_path() / "AppDistribution" / "priv-plugins" / "overlay";
    if (std::filesystem::is_directory(overlaySource)) {
        // Only a plugin in the install folder's priv-plugins is built in.
        const std::filesystem::path overlayDir = sCore->GetInstallDataDir() / NW_PATH_PRIVILEGED_PLUGINS / "overlay";
        std::filesystem::remove_all(overlayDir);
        std::filesystem::create_directories(overlayDir.parent_path());
        std::filesystem::copy(overlaySource, overlayDir, std::filesystem::copy_options::recursive);
        ASSERT_EQ(pm->Mount(overlayDir), Plugin::Response::Success);
        Plugin *overlayPlugin = pm->GetPluginFromIdentifier("overlay@noobwarrior.org");
        ASSERT_NE(overlayPlugin, nullptr);
        overlayPlugin->SetAcceptedPermissions({
            Permission::Registry, Permission::Accounts, Permission::NoobShell, Permission::NetServer, Permission::Mcp
        });
        overlayPlugin->Execute();
        EXPECT_TRUE(mcp->HasTool("game_list_live_servers"));
        EXPECT_TRUE(mcp->HasTool("game_eval_luau"));
        EXPECT_TRUE(mcp->HasTool("game_get_players"));
        EXPECT_TRUE(mcp->HasTool("game_inspect_instance"));

        auto listResp = mcp->HandleJsonRpc({
            { "jsonrpc", "2.0" },
            { "id", 205 },
            { "method", "tools/call" },
            { "params", { { "name", "game_list_live_servers" }, { "arguments", nlohmann::json::object() } } }
        });
        ASSERT_TRUE(listResp.has_value());
        EXPECT_FALSE((*listResp)["result"]["isError"].get<bool>());

        // Verify Initialize.server.luau compiles cleanly under Luau
        std::vector<unsigned char> initSrc;
        ASSERT_TRUE(overlayPlugin->ReadFile("/datamodel/ServerScriptService/NoobWarriorOverlay/Initialize.server.luau", &initSrc));
        sol::load_result compiled = sCore->GetLuaState()->load(std::string(initSrc.begin(), initSrc.end()), "=Initialize.server.luau");
        EXPECT_TRUE(compiled.valid());

        pm->Unmount(overlayPlugin);
        EXPECT_FALSE(mcp->HasTool("game_list_live_servers"));
        EXPECT_FALSE(mcp->HasTool("game_eval_luau"));
        std::filesystem::remove_all(overlayDir, ec);
    }

    std::filesystem::remove_all(baseDir, ec);
}

int main(int argc, char** argv) {
    #if defined(_WIN32)
        _putenv("GTEST_COLOR=yes");
        _putenv("GTEST_OUTPUT=xml:results.xml");
    #else
        setenv("GTEST_COLOR", "yes", 0);
        setenv("GTEST_OUTPUT", "xml:results.xml", 0);
    #endif

    sInit.ArgCount = argc;
    sInit.ArgVec = argv;
    sInit.Portable = true;
    
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
