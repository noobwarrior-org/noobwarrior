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
// File: LuaState.cpp
// Started by: Hattozo
// Started on: 12/3/2025
// Description: Uses sol
#include <cpr/cpr.h>

#include <NoobWarrior/Lua/LuaState.h>
#include <NoobWarrior/Lua/LuaSignal.h>
#include <NoobWarrior/Lua/Lhp.h>
#include <NoobWarrior/Log.h>
#include <NoobWarrior/Permission.h>
#include <NoobWarrior/Registry.h>
#include <NoobWarrior/Language.h>
#include <NoobWarrior/HttpServer/Base/HttpServer.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/HttpServer/Emulator/AvatarAppearance.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/HttpServer/Emulator/BuiltinPlaces.h>
#include <NoobWarrior/Shell/WebShell.h>
#include <NoobWarrior/Chat/ChatHub.h>
#include <NoobWarrior/Net/TunnelRelayHub.h>
#include <NoobWarrior/FileSystem/FileBrowser.h>
#include <NoobWarrior/Net/StunTurnServer.h>
#include <event2/event.h>
#include <NoobWarrior/TaskScheduler.h>
#include <NoobWarrior/Email/EmailSender.h>
#include <NoobWarrior/EmuDb/UserRank.h>
#include <NoobWarrior/FileSystem/VirtualFileSystem.h>
#include <NoobWarrior/FileSystem/OverlayFileSystem.h>
#include <NoobWarrior/FileSystem/StdFileSystem.h>
#include <NoobWarrior/FileSystem/ZipFileSystem.h>
#include <NoobWarrior/FileSystem/ArchiveDbFileSystem.h>
#include <NoobWarrior/EmuDb/WorkshopSanitizer.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Console/Command/Command.h>
#include <NoobWarrior/Console/Console.h>
#include <NoobWarrior/Console/ShellSession.h>
#include <NoobWarrior/Console/Command/FuncCommand.h>
#include <NoobWarrior/ScreenRecord.h>
#include <NoobWarrior/SystemStatus.h>
#include <NoobWarrior/Mcp/McpServer.h>

#include "../algorithm/base64.h"

#include <lua.h>
#include <luacode.h>
#include <lualib.h>
#include <sol/sol.hpp>

#include <curl/curl.h>

#include <openssl/rand.h>
#include <openssl/sha.h>
#include <openssl/hmac.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/params.h>
#include <openssl/core_names.h>
#include <openssl/crypto.h>

#include <array>
#include <atomic>
#include <charconv>
#include <functional>
#include <cstring>
#include <stdexcept>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <fstream>
#include <iterator>
#include <mutex>
#include <thread>

#include "NoobWarrior/Url.h"
#include "NoobWarrior/Render/RenderService.h"

#include <nlohmann/json.hpp>
#include <format>
#include "files/global_env_metatable.lua.inc.cpp"
#include "files/rawget_path.lua.inc.cpp"
#include "files/serpent.lua.inc.cpp"
#include "files/json.lua.inc.cpp"

using namespace NoobWarrior;

static sol::table CallingLuaEnv(lua_State *L);

static std::string HexEncode(const unsigned char *data, size_t len) {
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; i++)
        out += std::format("{:02x}", data[i]);
    return out;
}

static bool HexDecode(const std::string &hex, std::vector<unsigned char> &out) {
    if (hex.size() % 2 != 0) return false;
    out.clear();
    out.reserve(hex.size() / 2);
    for (size_t i = 0; i < hex.size(); i += 2) {
        unsigned int byte = 0;
        auto [ptr, ec] = std::from_chars(hex.data() + i, hex.data() + i + 2, byte, 16);
        if (ec != std::errc() || ptr != hex.data() + i + 2) return false;
        out.push_back(static_cast<unsigned char>(byte));
    }
    return true;
}

static bool Argon2idHash(const std::string &password, const unsigned char *salt, size_t saltLen,
                          unsigned char *out, size_t outLen) {
    uint32_t t_cost = 2, m_cost = 1u << 16, lanes = 1, threads = 1;
    EVP_KDF *kdf = EVP_KDF_fetch(nullptr, "ARGON2ID", nullptr);
    EVP_KDF_CTX *kctx = kdf ? EVP_KDF_CTX_new(kdf) : nullptr;
    EVP_KDF_free(kdf);
    OSSL_PARAM params[] = {
        OSSL_PARAM_octet_string(OSSL_KDF_PARAM_PASSWORD, const_cast<char*>(password.data()), password.size()),
        OSSL_PARAM_octet_string(OSSL_KDF_PARAM_SALT, const_cast<unsigned char*>(salt), saltLen),
        OSSL_PARAM_uint32(OSSL_KDF_PARAM_ITER, &t_cost),
        OSSL_PARAM_uint32(OSSL_KDF_PARAM_ARGON2_MEMCOST, &m_cost),
        OSSL_PARAM_uint32(OSSL_KDF_PARAM_ARGON2_LANES, &lanes),
        OSSL_PARAM_uint32(OSSL_KDF_PARAM_THREADS, &threads),
        OSSL_PARAM_END
    };
    bool ok = kctx && EVP_KDF_derive(kctx, out, outLen, params) > 0;
    EVP_KDF_CTX_free(kctx);
    return ok;
}

struct LuaState::AsyncGate {
    std::mutex Mutex;
    std::condition_variable Cv;
    std::atomic<bool> Alive { true };
    Core *CorePtr { nullptr };
    size_t InFlight { 0 };
};

struct LuaNetClient {
    std::vector<std::pair<std::string, std::string>> defaultHeaders;
    long timeout = 30;
    long connectTimeout = 3;
    bool verifySsl = true;
};

static int printBS(lua_State *L) {
    int nargs = lua_gettop(L);

    std::string msg;
    for (int i = 1; i <= nargs; i++) {
        size_t len = 0;
        const char *str = luaL_tolstring(L, i, &len);
        if (i > 1) msg += '\t';
        msg.append(str, len);
        lua_pop(L, 1);  // pop the string pushed by luaL_tolstring
    }
    Out("Lua", "{}", msg);
    return 0;
}

int exception_handler(lua_State* L, sol::optional<const std::exception&> maybe_exception, sol::string_view description) {
    Out("Lua", "Exception occurred: {}", description);
    return sol::stack::push(L, description);
}

LuaState::LuaState(Core* core) :
    mCore(core),
    mLhp(this),
    mAsyncGate(std::make_shared<AsyncGate>())
{
    mAsyncGate->CorePtr = core;
    set_exception_handler(&exception_handler);

    open_libraries(
        sol::lib::base,
        sol::lib::coroutine,
        sol::lib::string,
        sol::lib::os,
        sol::lib::math,
        sol::lib::table,
        sol::lib::debug,
        sol::lib::bit32,
        sol::lib::utf8,
        sol::lib::buffer,
        sol::lib::vector
    );

    // sol only opens utf8 for Lua 5.3+ and bit32 behind SOL_LUA_BIT32_LIB, but Luau reports 5.1, so
    // both requests above are dropped. Open them with Luau's own loaders.
    for (lua_CFunction open : {luaopen_utf8, luaopen_bit32}) {
        open(lua_state());
        lua_pop(lua_state(), 1);
    }

    do_string(rawget_path_lua);
    do_string(global_env_metatable_lua);
    
    set("print", printBS);
}

LuaState::~LuaState() {
    CancelAsync();
}

void LuaState::CancelAsync() {
    for (auto &weak : mShellSessions) {
        if (auto session = weak.lock())
            session->Close();
    }
    mShellSessions.clear();
    mPendingCallbacks.clear();
    if (!mAsyncGate)
        return;
    std::unique_lock lock(mAsyncGate->Mutex);
    mAsyncGate->Alive.store(false, std::memory_order_release);
    mAsyncGate->CorePtr = nullptr;
    mAsyncGate->Cv.wait(lock, [this] { return mAsyncGate->InFlight == 0; });
}

int LuaState::Open() {
    // lua_pushcfunction(mLuaState, printBS);
    // lua_setglobal(mLuaState, "error");

#define LOADLIBRARY(strVar, name) \
    sol::protected_function_result strVar##_res = do_string(strVar); \
    if (strVar##_res.valid() && strVar##_res.get_type() == sol::type::table) { \
        set(name, strVar##_res.get<sol::table>()); \
    }
    
    LOADLIBRARY(serpent_lua, "serpent")
    LOADLIBRARY(json_lua, "json")
#undef LOADLIBRARY

    // First we start with enums
    new_enum("ItemType",
        "Asset", ItemType::Asset,
        "Badge", ItemType::Badge,
        "Bundle", ItemType::Bundle,
        "DevProduct", ItemType::DevProduct,
        "Group", ItemType::Group,
        "Outfit", ItemType::Outfit,
        "Pass", ItemType::Pass,
        "Set", ItemType::Set,
        "Universe", ItemType::Universe,
        "User", ItemType::User
    );

    new_enum("ProtocolType",
        "Unsupported", ProtocolType::Unsupported,
        "File", ProtocolType::File,
        "Http", ProtocolType::Http,
        "Https", ProtocolType::Https,
        "Install", ProtocolType::Install,
        "User", ProtocolType::User,
        "Database", ProtocolType::Database,
        "Plugin", ProtocolType::Plugin,
        "Data", ProtocolType::Data,
        "RbxAssetId", ProtocolType::RbxAssetId,
        "RbxThumb", ProtocolType::RbxThumb
    );

    new_enum("SqlResponse",
        "Failed", SqlDb::Response::Failed,
        "Success", SqlDb::Response::Success,
        "CantOpen", SqlDb::Response::CantOpen,
        "DidNothing", SqlDb::Response::DidNothing,
        "DatabaseFailed", SqlDb::Response::DatabaseFailed,
        "ConstraintViolation", SqlDb::Response::ConstraintViolation,
        "Busy", SqlDb::Response::Busy,
        "Misuse", SqlDb::Response::Misuse,
        "NotFound", SqlDb::Response::NotFound,
        "BlobTooLarge", SqlDb::Response::BlobTooLarge,
        "MissingBlob", SqlDb::Response::MissingBlob,
        "BlobOpenFailed", SqlDb::Response::BlobOpenFailed,
        "BlobCompressionFailed", SqlDb::Response::BlobCompressionFailed,
        "BlobDecompressionFailed", SqlDb::Response::BlobDecompressionFailed
    );

    new_enum("CompressionType",
        "None", EmuDb::CompressionType::None,
        "ZStandard", EmuDb::CompressionType::ZStandard
    );

    new_enum("AssetType",
        "None", Roblox::AssetType::None,
        "Image", Roblox::AssetType::Image,
        "TShirt", Roblox::AssetType::TShirt,
        "Audio", Roblox::AssetType::Audio,
        "Mesh", Roblox::AssetType::Mesh,
        "Lua", Roblox::AssetType::Lua,
        "Hat", Roblox::AssetType::Hat,
        "Place", Roblox::AssetType::Place,
        "Model", Roblox::AssetType::Model,
        "Shirt", Roblox::AssetType::Shirt,
        "Pants", Roblox::AssetType::Pants,
        "Decal", Roblox::AssetType::Decal,
        "Head", Roblox::AssetType::Head,
        "Face", Roblox::AssetType::Face,
        "Gear", Roblox::AssetType::Gear,
        "Badge", Roblox::AssetType::Badge,
        "Animation", Roblox::AssetType::Animation,
        "Torso", Roblox::AssetType::Torso,
        "RightArm", Roblox::AssetType::RightArm,
        "LeftArm", Roblox::AssetType::LeftArm,
        "LeftLeg", Roblox::AssetType::LeftLeg,
        "RightLeg", Roblox::AssetType::RightLeg,
        "Package", Roblox::AssetType::Package,
        "Gamepass", Roblox::AssetType::Gamepass,
        "Plugin", Roblox::AssetType::Plugin,
        "MeshPart", Roblox::AssetType::MeshPart,
        "HairAccessory", Roblox::AssetType::HairAccessory,
        "FaceAccessory", Roblox::AssetType::FaceAccessory,
        "NeckAccessory", Roblox::AssetType::NeckAccessory,
        "ShoulderAccessory", Roblox::AssetType::ShoulderAccessory,
        "FrontAccessory", Roblox::AssetType::FrontAccessory,
        "BackAccessory", Roblox::AssetType::BackAccessory,
        "WaistAccessory", Roblox::AssetType::WaistAccessory,
        "ClimbAnimation", Roblox::AssetType::ClimbAnimation,
        "DeathAnimation", Roblox::AssetType::DeathAnimation,
        "FallAnimation", Roblox::AssetType::FallAnimation,
        "IdleAnimation", Roblox::AssetType::IdleAnimation,
        "JumpAnimation", Roblox::AssetType::JumpAnimation,
        "RunAnimation", Roblox::AssetType::RunAnimation,
        "SwimAnimation", Roblox::AssetType::SwimAnimation,
        "WalkAnimation", Roblox::AssetType::WalkAnimation,
        "PoseAnimation", Roblox::AssetType::PoseAnimation,
        "EarAccessory", Roblox::AssetType::EarAccessory,
        "EyeAccessory", Roblox::AssetType::EyeAccessory,
        "EmoteAnimation", Roblox::AssetType::EmoteAnimation,
        "Video", Roblox::AssetType::Video,
        "TShirtAccessory", Roblox::AssetType::TShirtAccessory,
        "ShirtAccessory", Roblox::AssetType::ShirtAccessory,
        "PantsAccessory", Roblox::AssetType::PantsAccessory,
        "JacketAccessory", Roblox::AssetType::JacketAccessory,
        "SweaterAccessory", Roblox::AssetType::SweaterAccessory,
        "ShortsAccessory", Roblox::AssetType::ShortsAccessory,
        "LeftShoeAccessory", Roblox::AssetType::LeftShoeAccessory,
        "RightShoeAccessory", Roblox::AssetType::RightShoeAccessory,
        "DressSkirtAccessory", Roblox::AssetType::DressSkirtAccessory,
        "FontFamily", Roblox::AssetType::FontFamily,
        "EyebrowAccessory", Roblox::AssetType::EyebrowAccessory,
        "EyelashAccessory", Roblox::AssetType::EyelashAccessory,
        "MoodAnimation", Roblox::AssetType::MoodAnimation,
        "DynamicHead", Roblox::AssetType::DynamicHead,
        "FaceMakeup", Roblox::AssetType::FaceMakeup,
        "LipMakeup", Roblox::AssetType::LipMakeup,
        "EyeMakeup", Roblox::AssetType::EyeMakeup
    );

    new_enum("CreatorType",
        "User", Roblox::CreatorType::User,
        "Group", Roblox::CreatorType::Group
    );

    new_enum("Permission",
        "AccessAllPluginDataUrl", Permission::AccessAllPluginDataUrl,
        "AccessAllPluginUrl", Permission::AccessAllPluginUrl,
        "AccessLocalFile", Permission::AccessLocalFile,
        "Database", Permission::Database,
        "Registry", Permission::Registry,
        "Accounts", Permission::Accounts,
        "Email", Permission::Email,
        "FileBrowser", Permission::FileBrowser,
        "ManagePlugins", Permission::ManagePlugins,
        "Engine", Permission::Engine,
        "NetServer", Permission::NetServer,
        "NetClient", Permission::NetClient,
        "OsShell", Permission::OsShell,
        "NoobShell", Permission::NoobShell,
        "ScreenRecord", Permission::ScreenRecord,
        "AudioRecord", Permission::AudioRecord,
        "Mcp", Permission::Mcp
    );

    auto scriptType = new_usertype<LuaScript>("Script", sol::no_constructor);
    scriptType["new"] = [this](sol::this_state state, std::string src) {
        sol::table env = CallingLuaEnv(state);
        if (env.valid())
            return std::make_unique<LuaScript>(this, sol::environment(state, env), src);
        return std::make_unique<LuaScript>(this, this->globals(), src);
    };
    scriptType["GetUrl"] = &LuaScript::GetUrl;

    auto pluginType = new_usertype<Plugin>("Plugin", sol::no_constructor);
    pluginType["GetIdentifier"] = &Plugin::GetIdentifier;
    pluginType["GetVfs"] = &Plugin::GetVfs;
    pluginType["GetDataVfs"] = &Plugin::GetDataVfs;

    auto signalListenerType = new_usertype<LuaSignalListener>("SignalListener", sol::no_constructor);
    signalListenerType["Disconnect"] = &LuaSignalListener::Disconnect;

    auto signalType = new_usertype<LuaSignal>("Signal", sol::constructors<LuaSignal()>());
    signalType["Connect"] = [this](LuaSignal &signal, sol::this_state state, sol::this_environment env, sol::protected_function func) {
        LuaSignalListener listener = signal.Connect(env, std::move(func));
        OnPluginRelease(state, [listener]() mutable { listener.Disconnect(); });
        return listener;
    };
    signalType["Fire"] = &LuaSignal::LuaFire;

    sol::table regLib = create_table();
    regLib["SetKeyValue"] = [this](sol::this_state state, std::string key, sol::object value) {
        RequireProtectedKey(state, key, "reg.SetKeyValue");
        std::string error;
        if (!mCore->GetRegistry()->SetKeyObject(key, value, &error))
            luaL_error(state, "error setting value for key \"%s\": %s", key.c_str(), error.c_str());
    };
    // Tables come back as copies. Handing out the live table would let a plugin change settings by
    // writing into it, past every check SetKeyValue makes.
    regLib["GetKeyValue"] = [this](sol::this_state state, std::string key) -> sol::object {
        if (!BaseRegistry::IsValidKey(key))
            luaL_error(state, "error getting value for key \"%s\": not a valid key", key.c_str());
        RequireSecretKeyRead(state, key, "reg.GetKeyValue");
        std::optional<sol::object> obj = mCore->GetRegistry()->RawGetKeyObject(key);
        if (!obj.has_value())
            return sol::lua_nil;
        if (obj->get_type() != sol::type::table)
            return *obj;
        const EnvOwner caller = GetEnvOwner(CallingLuaEnv(state));
        const bool canReadSecrets = caller.Host || (caller.Owner != nullptr && caller.Owner->IsPrivileged());
        std::function<sol::table(const sol::table &, const std::string &, int)> copy =
            [&](const sol::table &src, const std::string &prefix, int depth) -> sol::table {
            sol::table out = sol::state_view(state).create_table();
            if (depth > 32)
                return out;
            src.for_each([&](const sol::object &k, const sol::object &v) {
                std::string childPath;
                if (k.get_type() == sol::type::string)
                    childPath = prefix + "." + k.as<std::string>();
                if (!canReadSecrets && !childPath.empty() && IsSecretRegistryKey(childPath))
                    return;
                if (v.get_type() == sol::type::table)
                    out.raw_set(k, copy(v.as<sol::table>(), childPath.empty() ? prefix : childPath, depth + 1));
                else
                    out.raw_set(k, v);
            });
            return out;
        };
        return copy(obj->as<sol::table>(), key, 0);
    };
    regLib["SetKeyValueIfNotSet"] = [this](sol::this_state state, std::string key, sol::object value) {
        Registry *reg = mCore->GetRegistry();
        if (!BaseRegistry::IsValidKey(key))
            luaL_error(state, "error setting value for key \"%s\": not a valid key", key.c_str());
        if (reg->RawGetKeyObject(key).has_value())
            return;
        RequireProtectedKey(state, key, "reg.SetKeyValueIfNotSet");
        std::string error;
        if (!reg->SetKeyObject(key, value, &error))
            luaL_error(state, "error setting value for key \"%s\": %s", key.c_str(), error.c_str());
    };
    regLib["Save"] = [this]() -> bool {
        Registry* reg = mCore->GetRegistry();
        if (reg == nullptr)
            return false;
        return reg->Save() == RegistryResponse::Success;
    };
    regLib["SetKeyComment"] = [this](std::string key, std::string comment) {
        Registry* reg = mCore->GetRegistry();
        reg->SetKeyComment(key.c_str(), comment.c_str());
    };
    regLib["GetKeyComment"] = [this](std::string key) -> std::string {
        return mCore->GetRegistry()->GetKeyComment(key);
    };
    regLib["ListKeys"] = [this]() -> sol::table {
        sol::table out = create_table();
        for (const std::string &key : mCore->GetRegistry()->ListLeafKeys())
            out.add(key);
        return out;
    };
    set("reg", regLib);

    auto vfsType = new_usertype<VirtualFileSystem>("VirtualFileSystem");
    vfsType["new"] = [](sol::this_state state, std::string path) {
        lua_State* L = state;
        luaL_error(L, "WIP");
    };
    vfsType["GetEntriesInDirectory"] = [this](VirtualFileSystem &vfs, const std::string &dir) -> sol::table {
        sol::table tbl = this->create_table();
        for (FSEntryInfo &entryInfo : vfs.GetEntriesInDirectory(dir)) {
            sol::table entryTbl = this->create_table();
            entryTbl["Failed"] = entryInfo.Failed;
            entryTbl["Exists"] = entryInfo.Exists;
            entryTbl["Type"] = entryInfo.Type == FSEntryInfo::Type::File ? "File" : "Directory";
            entryTbl["Size"] = entryInfo.Size;
            entryTbl["Name"] = entryInfo.Name;
            entryTbl["Path"] = entryInfo.Path;
            tbl.add(entryTbl);
        }
        return tbl;
    };
    vfsType["OpenHandle"] = &VirtualFileSystem::OpenHandle;
    vfsType["CloseHandle"] = &VirtualFileSystem::CloseHandle;
    vfsType["IsHandleEOF"] = &VirtualFileSystem::IsHandleEOF;
    vfsType["ReadHandleChunk"] = [](sol::this_state state, VirtualFileSystem &vfs, FSEntryHandle handle, int size) -> std::tuple<bool, sol::object> {
        std::vector<unsigned char> buf;
        bool isReading = vfs.ReadHandleChunk(handle, &buf, size);
        return {isReading, sol::make_object(state, sol::copy_buffer(buf))};
    };
    // if you're not a fan of luau's buffer datatype, use this instead. its the old fashioned way
    vfsType["ReadHandleChunkString"] = [](VirtualFileSystem &vfs, FSEntryHandle handle, int size) -> std::tuple<bool, std::string> {
        std::vector<unsigned char> buf;
        bool isReading = vfs.ReadHandleChunk(handle, &buf, size);
        return {isReading, std::string(buf.begin(), buf.end())};
    };
    vfsType["ReadHandleLine"] = [](VirtualFileSystem &vfs, FSEntryHandle handle) -> std::tuple<bool, std::string> {
        std::string buf;
        bool isReading = vfs.ReadHandleLine(handle, &buf);
        return {isReading, buf};
    };
    vfsType["ReadFile"] = [](sol::this_state state, VirtualFileSystem &vfs, const std::string &path) -> sol::object {
        lua_State* L = state;
        FSEntryInfo info = vfs.GetEntryFromPath(path);
        if (!info.Exists)
            return sol::lua_nil;
        FSEntryHandle h = vfs.OpenHandle(path);
        auto* out = static_cast<unsigned char*>(lua_newbuffer(L, info.Size));
        size_t off = 0;
        std::vector<unsigned char> chunk;
        bool more = true;
        while (more && off < info.Size) {
            more = vfs.ReadHandleChunk(h, &chunk, 65536);
            size_t n = std::min<size_t>(chunk.size(), info.Size - off);
            std::memcpy(out + off, chunk.data(), n);
            off += n;
        }
        vfs.CloseHandle(h);
        sol::object buf(L, -1);
        lua_pop(L, 1);
        return buf;
    };
    vfsType["EntryExists"] = &VirtualFileSystem::EntryExists;
    vfsType["DeleteEntry"] = &VirtualFileSystem::DeleteEntry;
    vfsType["WriteFile"] = [](VirtualFileSystem &vfs, const std::string &path, const std::string &data) -> bool {
        std::vector<unsigned char> bytes(data.begin(), data.end());
        return vfs.WriteFile(path, bytes) == VirtualFileSystem::Response::Success;
    };
    vfsType["CreateDirectories"] = [](VirtualFileSystem &vfs, const std::string &path) -> bool {
        return vfs.CreateDirectories(path) == VirtualFileSystem::Response::Success;
    };

    auto overlayFsType = new_usertype<OverlayFileSystem>("OverlayFileSystem", sol::constructors<OverlayFileSystem()>(), sol::base_classes, sol::bases<VirtualFileSystem>());
    auto stdFsType = new_usertype<StdFileSystem>("StdFileSystem", sol::no_constructor, sol::base_classes, sol::bases<VirtualFileSystem>());
    stdFsType["new"] = [this](sol::this_state state, const std::string &path) {
        RequirePermission(state, CallingLuaEnv(state), Permission::AccessLocalFile, "StdFileSystem.new");
        return std::make_unique<StdFileSystem>(std::filesystem::path(path));
    };
    auto zipFsType = new_usertype<ZipFileSystem>("ZipFileSystem", sol::no_constructor, sol::base_classes, sol::bases<VirtualFileSystem>());
    zipFsType["new"] = [this](sol::this_state state, const std::string &path) {
        RequirePermission(state, CallingLuaEnv(state), Permission::AccessLocalFile, "ZipFileSystem.new");
        return std::make_unique<ZipFileSystem>(std::filesystem::path(path));
    };

    auto sqlDbType = new_usertype<SqlDb>("SqlDb", sol::no_constructor);
    sqlDbType["new"] = [this](sol::this_state state, std::string url, std::string logName, sol::optional<bool> readOnly) {
        Url parsed(url);
        RequireUrlAccess(state, parsed, "SqlDb.new");
        std::filesystem::path path = parsed.ResolveAsLocalPath(mCore);
        return std::make_unique<SqlDb>(path.string(), !logName.empty() ? logName : "SqlDb",
            readOnly.value_or(false) ? SqlDb::OpenMode::ReadOnly : SqlDb::OpenMode::ReadWrite);
    };
    sqlDbType["Fail"] = &SqlDb::Fail;
    sqlDbType["Close"] = [this](sol::this_state state, SqlDb &db) {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "SqlDb.Close");
        return db.Close();
    };
    sqlDbType["ExecStatement"] = [this](sol::this_state state, SqlDb &db, const std::string &stmt) {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "SqlDb.ExecStatement");
        return db.ExecStatement(stmt);
    };
    sqlDbType["SetPragma"] = [this](sol::this_state state, SqlDb &db, const std::string &pragma, const std::string &value) {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "SqlDb.SetPragma");
        return db.SetPragma(pragma, value);
    };
    sqlDbType["GetFileName"] = &SqlDb::GetFileName;
    sqlDbType["IsReadOnly"] = &SqlDb::IsReadOnly;
    sqlDbType["GetLastErrorMsg"] = &SqlDb::GetLastErrorMsg;
    sqlDbType["GetFilePath"] = [](SqlDb &db) -> std::string { return db.GetFilePath().string(); };

    // This method works similarly to https://wiki.facepunch.com/gmod/sql.Query
    sqlDbType["Query"] = [this](sol::this_state state, SqlDb &db, const std::string &stmtStr) -> sol::object {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "SqlDb.Query");
        bool failed = false;
        SqlRows rows = db.Query(stmtStr, &failed);
        if (failed)
            return sol::make_object(*this, false);
        if (rows.empty())
            return sol::lua_nil;
        sol::table rowsTbl = create_table();
        for (SqlRow& row : rows) {
            sol::table rowTbl = create_table();
            for (SqlColumn& col : row) {
                rowTbl.set(col.first, col.second);
            }
            rowsTbl.add(rowTbl);
        }
        return rowsTbl;
    };

    // This method also works similarly to https://wiki.facepunch.com/gmod/sql.QueryTyped
    sqlDbType["QueryTyped"] = [this](sol::this_state state, SqlDb &db, const std::string &stmtStr, sol::variadic_args va) -> sol::object {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "SqlDb.QueryTyped");
        SqlRows rows;
        Statement stmt = db.PrepareStatement(stmtStr);
        if (stmt.Fail())
            return sol::make_object(*this, false);

        int idx = 0;
        for (auto v : va) {
            idx++;
            sol::object o = v;
            if (o.get_type() == sol::type::lua_nil || o.get_type() == sol::type::none) {
                stmt.Bind(idx, SqlValue{std::monostate{}});
            } else if (o.get_type() == sol::type::number) {
                // LuaJIT numbers are doubles; bind whole numbers as 64-bit ints so that
                // ids above 2^31 (User.Id, asset ids, ...) aren't truncated to int32.
                double d = o.as<double>();
                int64_t i = static_cast<int64_t>(d);
                if (static_cast<double>(i) == d) stmt.Bind(idx, i);
                else stmt.Bind(idx, d);
            } else {
                stmt.Bind(idx, o.as<SqlValue>());
            }
        }
        while (stmt.Step() == SQLITE_ROW) {
            rows.push_back(stmt.GetColumns());
        }
        if (rows.empty())
            return sol::lua_nil;

        sol::table rowsTbl = create_table();
        for (SqlRow& row : rows) {
            sol::table rowTbl = create_table();
            for (SqlColumn& col : row) {
                // Don't put this value in if it's null (std::monostate is supposed to represent a null value btw)
                if (!std::holds_alternative<std::monostate>(col.second)) {
                    rowTbl.set(col.first, col.second);
                }
            }
            rowsTbl.add(rowTbl);
        }
        return rowsTbl;
    };
    
    auto bytesToString = [](const std::vector<unsigned char> &bytes) -> std::string {
        return std::string(bytes.begin(), bytes.end());
    };
    auto stringToBytes = [](const std::string &str) -> std::vector<unsigned char> {
        return std::vector<unsigned char>(str.begin(), str.end());
    };
    auto tableToSqlRow = [](const sol::table &tbl) -> SqlRow {
        SqlRow row;
        for (const auto &kv : tbl) {
            if (kv.first.get_type() != sol::type::string)
                continue;
            const sol::object &o = kv.second;
            SqlValue val;
            if (o.get_type() == sol::type::number) {
                // Whole numbers -> int64 so large ids aren't truncated to int32.
                double d = o.as<double>();
                int64_t i = static_cast<int64_t>(d);
                val = (static_cast<double>(i) == d) ? SqlValue(i) : SqlValue(d);
            } else {
                val = o.as<SqlValue>();
            }
            row.push_back({kv.first.as<std::string>(), val});
        }
        return row;
    };
    auto assetSummaryToTable = [this](const EmuDb::AssetSummary &s) -> sol::table {
        sol::table t = create_table();
        t["Id"] = s.Id;
        t["Name"] = s.Name;
        t["Description"] = s.Description;
        t["Type"] = s.Type;
        if (s.UserId.has_value()) t["UserId"] = s.UserId.value();
        if (s.GroupId.has_value()) t["GroupId"] = s.GroupId.value();
        t["Created"] = s.Created;
        t["Updated"] = s.Updated;
        return t;
    };

    auto emuDbType = new_usertype<EmuDb>("EmuDb", sol::no_constructor, sol::base_classes, sol::bases<SqlDb>());
    emuDbType["new"] = [this](sol::this_state state, std::string url, sol::variadic_args va) {
        Url parsed(url);
        RequireUrlAccess(state, parsed, "EmuDb.new");
        std::filesystem::path path = parsed.ResolveAsLocalPath(mCore);
        const bool readOnly = va.size() > 1 && va.get<bool>(1);
        return std::make_unique<EmuDb>(path.string(), va.size() > 0 ? va.get<bool>(0) : false,
            readOnly ? SqlDb::OpenMode::ReadOnly : SqlDb::OpenMode::ReadWrite);
    };

    emuDbType["IsZstdCompressed"] = [stringToBytes](const std::string &data) -> bool {
        return EmuDb::IsZstdCompressed(stringToBytes(data));
    };
    emuDbType["RetrieveAssetTypeImageData"] = [bytesToString](Roblox::AssetType type) -> std::string {
        return bytesToString(EmuDb::RetrieveAssetTypeImageData(type));
    };

    emuDbType["GetMigrationVersion"] = &EmuDb::GetMigrationVersion;
    emuDbType["GetMigrationFailMsg"] = &EmuDb::GetMigrationFailMsg;
    emuDbType["SaveAs"] = [this](sol::this_state state, EmuDb &db, std::string url) {
        Url parsed(url);
        RequireUrlAccess(state, parsed, "EmuDb:SaveAs");
        return db.SaveAs(parsed.ResolveAsLocalPath(mCore).string());
    };
    emuDbType["WriteChangesToDisk"] = &EmuDb::WriteChangesToDisk;
    emuDbType["IsDirty"] = &EmuDb::IsDirty;
    emuDbType["MarkDirty"] = &EmuDb::MarkDirty;
    emuDbType["SetUserProfilePicture"] = [](EmuDb &db, int64_t userId, const std::string &data) -> bool {
        return db.SetUserProfilePicture(userId, std::vector<unsigned char>(data.begin(), data.end())) == SqlDb::Response::Success;
    };
    emuDbType["RetrieveUserProfilePicture"] = [](EmuDb &db, int64_t userId) -> std::string {
        std::vector<unsigned char> bytes = db.RetrieveUserProfilePicture(userId);
        return std::string(bytes.begin(), bytes.end());
    };
    emuDbType["UnmarkDirty"] = &EmuDb::UnmarkDirty;

    /* Meta */
    emuDbType["GetMetaKeyValue"] = &EmuDb::GetMetaKeyValue;
    emuDbType["GetTitle"] = &EmuDb::GetTitle;
    emuDbType["GetDescription"] = &EmuDb::GetDescription;
    emuDbType["GetVersion"] = &EmuDb::GetVersion;
    emuDbType["GetAuthor"] = &EmuDb::GetAuthor;
    emuDbType["GetIcon"] = [bytesToString](EmuDb &db) -> std::string {
        return bytesToString(db.GetIcon());
    };
    emuDbType["GetCompressionType"] = &EmuDb::GetCompressionType;
    emuDbType["IsMutable"] = &EmuDb::IsMutable;
    emuDbType["AllowsRuntimeWrites"] = &EmuDb::AllowsRuntimeWrites;
    emuDbType["SetMetaKeyValue"] = &EmuDb::SetMetaKeyValue;
    emuDbType["SetTitle"] = &EmuDb::SetTitle;
    emuDbType["SetDescription"] = &EmuDb::SetDescription;
    emuDbType["SetVersion"] = &EmuDb::SetVersion;
    emuDbType["SetAuthor"] = &EmuDb::SetAuthor;
    emuDbType["SetIcon"] = [stringToBytes](EmuDb &db, std::string icon) {
        return db.SetIcon(stringToBytes(icon));
    };

    /* Generic items */
    emuDbType["AddBlob"] = [stringToBytes](EmuDb &db, std::string data) -> std::tuple<SqlDb::Response, std::string> {
        std::string hash;
        SqlDb::Response res = db.AddBlob(stringToBytes(data), &hash);
        return {res, hash};
    };
    emuDbType["AddItem"] = [tableToSqlRow](EmuDb &db, ItemType type, sol::table row) {
        return db.AddItem(type, tableToSqlRow(row));
    };
    emuDbType["UpdateItem"] = [tableToSqlRow](EmuDb &db, ItemType type, int64_t id, sol::table row) {
        return db.UpdateItem(type, id, tableToSqlRow(row));
    };
    emuDbType["DeleteItem"] = &EmuDb::DeleteItem;
    emuDbType["DoesItemExist"] = &EmuDb::DoesItemExist;

    /* Asset data */
    emuDbType["AttachDataToAsset"] = [stringToBytes](EmuDb &db, int64_t id, int version, std::string data) {
        return db.AttachDataToAsset(id, version, stringToBytes(data));
    };
    // Hashing and compressing a big upload happens off the event loop; callback(response) runs back on it.
    emuDbType["AttachDataToAssetAsync"] = [this](EmuDb &db, int64_t id, int version, std::string data,
                                                 sol::protected_function callback) {
        if (!mAsyncGate || !mAsyncGate->Alive.load(std::memory_order_acquire))
            return;
        const uint64_t cbId = AddPendingCallback(std::move(callback));
        auto gate = mAsyncGate;
        {
            std::lock_guard lock(gate->Mutex);
            gate->InFlight++;
        }
        std::thread([this, gate, cbId, dbPtr = &db, token = db.GetLifetimeToken(), compression = db.GetCompressionType(),
                     id, version, data = std::move(data)]() mutable {
            auto blob = std::make_shared<std::optional<EmuDb::PreparedBlob>>(
                EmuDb::PrepareBlob(std::vector<unsigned char>(data.begin(), data.end()), compression));
            data = {};
            {
                std::lock_guard lock(gate->Mutex);
                if (gate->Alive.load(std::memory_order_acquire) && gate->CorePtr != nullptr) {
                    gate->CorePtr->RunOnEventLoop([this, gate, cbId, dbPtr, token, id, version, blob] {
                        if (!gate->Alive.load(std::memory_order_acquire))
                            return;
                        auto it = mPendingCallbacks.find(cbId);
                        if (it == mPendingCallbacks.end())
                            return;
                        sol::protected_function cb = std::move(it->second.Function);
                        mPendingCallbacks.erase(it);
                        SqlDb::Response res = SqlDb::Response::Failed;
                        if (!token.expired() && !dbPtr->Fail() && blob->has_value()) {
                            res = dbPtr->AddPreparedBlob(**blob);
                            if (res == SqlDb::Response::Success || res == SqlDb::Response::DidNothing)
                                res = dbPtr->AttachBlobHashToAsset(id, version, (*blob)->Hash);
                            if (res == SqlDb::Response::Success)
                                dbPtr->MarkDirty();
                        }
                        if (!cb.valid())
                            return;
                        sol::protected_function_result result = cb(res);
                        if (!result.valid()) {
                            sol::error err = result;
                            Out("Lua", "AttachDataToAssetAsync callback failed: {}", err.what());
                        }
                    });
                }
                gate->InFlight--;
            }
            gate->Cv.notify_all();
        }).detach();
    };
    emuDbType["DetachDataFromAsset"] = &EmuDb::DetachDataFromAsset;
    emuDbType["AttachBlobHashToAsset"] = &EmuDb::AttachBlobHashToAsset;
    emuDbType["DetachBlobHashFromAsset"] = &EmuDb::DetachBlobHashFromAsset;
    emuDbType["AttachThumbnailDataToAsset"] = [stringToBytes](EmuDb &db, int64_t id, std::string data) {
        return db.AttachThumbnailDataToAsset(id, stringToBytes(data));
    };
    emuDbType["AttachHistoricalDataToAsset"] = [tableToSqlRow](EmuDb &db, int64_t id, sol::table row) {
        return db.AttachHistoricalDataToAsset(id, tableToSqlRow(row));
    };
    emuDbType["DetachHistoricalDataFromAsset"] = [tableToSqlRow](EmuDb &db, int64_t id, sol::table row) {
        return db.DetachHistoricalDataFromAsset(id, tableToSqlRow(row));
    };
    emuDbType["AttachMicrotransactionDataToAsset"] = [tableToSqlRow](EmuDb &db, int64_t id, sol::table row) {
        return db.AttachMicrotransactionDataToAsset(id, tableToSqlRow(row));
    };
    emuDbType["DetachMicrotransactionDataFromAsset"] = [tableToSqlRow](EmuDb &db, int64_t id, sol::table row) {
        return db.DetachMicrotransactionDataFromAsset(id, tableToSqlRow(row));
    };
    emuDbType["AddThumbnailToPlace"] = &EmuDb::AddThumbnailToPlace;
    emuDbType["RemoveThumbnailFromPlace"] = &EmuDb::RemoveThumbnailFromPlace;
    emuDbType["RenderThumbnailForAsset"] = [](EmuDb &db, int64_t id, sol::variadic_args va) {
        return db.RenderThumbnailForAsset(id, va.size() > 0 ? va.get<int>(0) : 0);
    };
    emuDbType["HasThumbnail"] = &EmuDb::HasThumbnail;
    emuDbType["RetrieveAssetData"] = [bytesToString](EmuDb &db, int64_t id, int version) -> std::tuple<SqlDb::Response, std::string, std::string> {
        std::vector<unsigned char> data;
        std::string hash;
        SqlDb::Response res = db.RetrieveAssetData(id, version, &data, &hash);
        return {res, bytesToString(data), hash};
    };

    /* Universe/place lookups */
    emuDbType["GetUniverseIdForPlace"] = &EmuDb::GetUniverseIdForPlace;
    emuDbType["GetStartPlaceIdForUniverse"] = &EmuDb::GetStartPlaceIdForUniverse;
    emuDbType["GetItemName"] = &EmuDb::GetItemName;
    emuDbType["GetCreatorUserId"] = &EmuDb::GetCreatorUserId;
    emuDbType["SearchAssetIds"] = &EmuDb::SearchAssetIds;
    emuDbType["GetAssetSummary"] = [assetSummaryToTable](EmuDb &db, int64_t id) -> sol::object {
        std::optional<EmuDb::AssetSummary> summary = db.GetAssetSummary(id);
        if (!summary.has_value())
            return sol::lua_nil;
        return assetSummaryToTable(summary.value());
    };

    /* Bundles/outfits/characters */
    emuDbType["AddAssetToBundle"] = &EmuDb::AddAssetToBundle;
    emuDbType["RemoveAssetFromBundle"] = &EmuDb::RemoveAssetFromBundle;
    emuDbType["AddAssetToOutfit"] = &EmuDb::AddAssetToOutfit;
    emuDbType["RemoveAssetFromOutfit"] = &EmuDb::RemoveAssetFromOutfit;
    emuDbType["AddAssetToUserCharacter"] = &EmuDb::AddAssetToUserCharacter;
    emuDbType["RemoveAssetFromUserCharacter"] = &EmuDb::RemoveAssetFromUserCharacter;
    emuDbType["RetrieveImageData"] = [bytesToString](EmuDb &db, ItemType type, int64_t id) -> std::string {
        return bytesToString(db.RetrieveImageData(type, id));
    };
    emuDbType["RetrievePlaceThumbnailData"] = [bytesToString](EmuDb &db, int64_t placeId) -> std::string {
        return bytesToString(db.RetrievePlaceThumbnailData(placeId));
    };

    auto emuDbMgrType = new_usertype<EmuDbManager>("EmuDbManager", sol::no_constructor);
    emuDbMgrType["GetMasterDatabase"] = [this](sol::this_state state, EmuDbManager &mgr) {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "EmuDbManager.GetMasterDatabase");
        return mgr.GetMasterDatabase();
    };
    // Return a plain Lua array (1-indexed) of EmuDb* so it can be iterated with
    // ipairs(); a raw std::vector return is exposed as userdata that ipairs rejects.
    emuDbMgrType["GetMountedDatabases"] = [this](sol::this_state state, EmuDbManager &mgr) -> sol::table {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "EmuDbManager.GetMountedDatabases");
        sol::table t = create_table();
        for (EmuDb *db : mgr.GetMountedDatabases())
            t.add(db);
        return t;
    };
    emuDbMgrType["GetFirstDbWhereItemExists"] = [this](sol::this_state state, EmuDbManager &mgr, ItemType type, int64_t id) {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "EmuDbManager.GetFirstDbWhereItemExists");
        return mgr.GetFirstDbWhereItemExists(type, id);
    };
    emuDbMgrType["GetDbFromFileName"] = [this](sol::this_state state, EmuDbManager &mgr, const std::string &fileName) {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "EmuDbManager.GetDbFromFileName");
        return mgr.GetDbFromFileName(fileName);
    };
    emuDbMgrType["GetUniverseIdForPlace"] = [this](sol::this_state state, EmuDbManager &mgr, int64_t placeId) {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "EmuDbManager.GetUniverseIdForPlace");
        return mgr.GetUniverseIdForPlace(placeId);
    };
    emuDbMgrType["GetStartPlaceIdForUniverse"] = [this](sol::this_state state, EmuDbManager &mgr, int64_t universeId) {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "EmuDbManager.GetStartPlaceIdForUniverse");
        return mgr.GetStartPlaceIdForUniverse(universeId);
    };
    emuDbMgrType["GetItemName"] = [this](sol::this_state state, EmuDbManager &mgr, ItemType type, int64_t id) {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "EmuDbManager.GetItemName");
        return mgr.GetItemName(type, id);
    };
    emuDbMgrType["GetCreatorUserId"] = [this](sol::this_state state, EmuDbManager &mgr, ItemType type, int64_t id) {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "EmuDbManager.GetCreatorUserId");
        return mgr.GetCreatorUserId(type, id);
    };
    emuDbMgrType["SearchAssetIds"] = [this](sol::this_state state, EmuDbManager &mgr, Roblox::AssetType type, const std::string &keyword, int limit, int offset) {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "EmuDbManager.SearchAssetIds");
        return mgr.SearchAssetIds(type, keyword, limit, offset);
    };
    emuDbMgrType["GetAssetSummary"] = [this, assetSummaryToTable](sol::this_state state, EmuDbManager &mgr, int64_t id) -> sol::object {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "EmuDbManager.GetAssetSummary");
        std::optional<EmuDb::AssetSummary> summary = mgr.GetAssetSummary(id);
        if (!summary.has_value())
            return sol::lua_nil;
        return assetSummaryToTable(summary.value());
    };
    emuDbMgrType["RetrieveImageData"] = [this, bytesToString](sol::this_state state, EmuDbManager &mgr, ItemType type, int64_t id) -> std::string {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "EmuDbManager.RetrieveImageData");
        return bytesToString(mgr.RetrieveImageData(type, id));
    };
    emuDbMgrType["RetrievePlaceThumbnailData"] = [this, bytesToString](sol::this_state state, EmuDbManager &mgr, int64_t placeId) -> std::string {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "EmuDbManager.RetrievePlaceThumbnailData");
        return bytesToString(mgr.RetrievePlaceThumbnailData(placeId));
    };
    emuDbMgrType["RetrieveUserHeadshotData"] = [this, bytesToString](sol::this_state state, EmuDbManager &mgr, int64_t userId) -> std::string {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "EmuDbManager.RetrieveUserHeadshotData");
        return bytesToString(mgr.RetrieveUserHeadshotData(userId));
    };
    emuDbMgrType["RetrieveAssetData"] = [this, bytesToString](sol::this_state state, EmuDbManager &mgr, int64_t id, int version) -> std::tuple<SqlDb::Response, std::string, std::string> {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "EmuDbManager.RetrieveAssetData");
        std::vector<unsigned char> data;
        std::string hash;
        SqlDb::Response res = mgr.RetrieveAssetData(id, version, &data, &hash);
        return {res, bytesToString(data), hash};
    };
    emuDbMgrType["GetMountInfo"] = [this](EmuDbManager &mgr, EmuDb *db) -> sol::object {
        const EmuDbManager::MountInfo *info = mgr.GetMountInfo(db);
        if (info == nullptr)
            return sol::lua_nil;
        return create_table_with("OwnerPluginId", info->OwnerPluginId, "SourceUrl", info->SourceUrl, "Locked", info->Locked);
    };
    emuDbMgrType["IsLocked"] = &EmuDbManager::IsLocked;
    // Frees the database, so the caller's handle is dead afterwards.
    emuDbMgrType["UnmountDatabase"] = [this](sol::this_state state, EmuDbManager &mgr, EmuDb *db) -> bool {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "EmuDbManager.UnmountDatabase");
        if (db == nullptr || mgr.IsLocked(db) || !mgr.Unmount(db))
            return false;
        delete db;
        return true;
    };
    emuDbMgrType["MoveDatabase"] = [this](sol::this_state state, EmuDbManager &mgr, EmuDb *db, int newIndex) -> bool {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "EmuDbManager.MoveDatabase");
        std::vector<EmuDb*> order = mgr.GetMountedDatabases();
        auto it = std::find(order.begin(), order.end(), db);
        if (it == order.end() || newIndex < 1 || newIndex > static_cast<int>(order.size()))
            return false;
        order.erase(it);
        order.insert(order.begin() + (newIndex - 1), db);
        mgr.SetMountOrder(order);
        return true;
    };
    emuDbMgrType["GetAvailableDatabaseFiles"] = [this](sol::this_state state, EmuDbManager &mgr) -> sol::table {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "EmuDbManager.GetAvailableDatabaseFiles");
        sol::table files = create_table();
        for (const std::filesystem::path &path : mgr.GetAvailableDatabaseFiles())
            files.add(path.string());
        return files;
    };
    // Only files GetAvailableDatabaseFiles() lists can be mounted, so a caller cannot open arbitrary paths.
    emuDbMgrType["MountDatabaseFile"] = [this](sol::this_state state, EmuDbManager &mgr, const std::string &path) -> bool {
        RequirePermission(state, CallingLuaEnv(state), Permission::Database, "EmuDbManager.MountDatabaseFile");
        for (const std::filesystem::path &available : mgr.GetAvailableDatabaseFiles()) {
            if (available.string() == path)
                return mgr.Mount(available, static_cast<unsigned int>(mgr.GetMountedDatabases().size())) == SqlDb::FailReason::None;
        }
        return false;
    };
    emuDbMgrType["GetOfferedDatabases"] = [this](EmuDbManager &) -> sol::table {
        sol::table offered = create_table();
        PluginManager *plugins = mCore->GetPluginManager();
        for (const Plugin::DeclaredDatabase &declared : plugins->GetOfferedDatabases()) {
            Plugin *owner = plugins->GetPluginFromIdentifier(declared.OwnerIdentifier);
            offered.add(create_table_with("SourceUrl", declared.SourceUrl, "OwnerIdentifier", declared.OwnerIdentifier,
                "OwnerTitle", owner != nullptr ? owner->GetProperties().Title : declared.OwnerIdentifier,
                "Writable", declared.Writable));
        }
        return offered;
    };
    emuDbMgrType["MountOfferedDatabase"] = [this](EmuDbManager &mgr, const std::string &sourceUrl) -> bool {
        return mCore->GetPluginManager()->MountDeclaredDatabase(sourceUrl, static_cast<unsigned int>(mgr.GetMountedDatabases().size()));
    };
    emuDbMgrType["SaveMountsToRegistry"] = &EmuDbManager::SaveMountsToRegistry;
    // A snapshot through SQLite's backup API, so writes the server has made but not checkpointed are included.
    emuDbMgrType["ExportDatabase"] = [](EmuDbManager &mgr, const std::string &path) -> std::string {
        for (EmuDb *db : mgr.GetMountedDatabases()) {
            if (db->GetFilePath().string() != path)
                continue;
            std::filesystem::path temp = std::filesystem::temp_directory_path()
                / ("noobwarrior-export-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".nwdb");
            std::string data;
            if (db->SaveAs(temp.string()) == SqlDb::Response::Success) {
                std::ifstream in(temp, std::ios::binary);
                data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            }
            std::error_code ec;
            std::filesystem::remove(temp, ec);
            return data;
        }
        return "";
    };
    // Only mounted databases and files GetAvailableDatabaseFiles() lists are read.
    emuDbMgrType["GetDatabaseIcon"] = [bytesToString](EmuDbManager &mgr, const std::string &path) -> std::string {
        std::vector<unsigned char> icon;
        bool known = false;
        for (EmuDb *db : mgr.GetMountedDatabases()) {
            if (db->GetFilePath().string() == path) {
                icon = db->GetIcon();
                known = true;
                break;
            }
        }
        if (!known) {
            for (const std::filesystem::path &available : mgr.GetAvailableDatabaseFiles()) {
                if (available.string() == path) {
                    icon = EmuDb::ProbeIcon(available);
                    break;
                }
            }
        }
        if (icon.empty())
            icon = EmuDb::GetDefaultIconData();
        return bytesToString(icon);
    };

    auto relay = new_usertype<StunTurnServer>("StunTurnServer", sol::no_constructor);
    relay["new"] = [this](sol::this_state state) {
        RequirePermission(state, CallingLuaEnv(state), Permission::NetServer, "StunTurnServer.new");
        auto server = std::make_shared<StunTurnServer>();
        OnPluginRelease(state, [weak = std::weak_ptr(server)] {
            if (auto active = weak.lock()) active->Stop();
        });
        return server;
    };
    relay["Start"] = [this](sol::this_state state, StunTurnServer &server, sol::table options) {
        RequirePermission(state, CallingLuaEnv(state), Permission::NetServer, "StunTurnServer.Start");
        StunTurnServer::Config cfg;
        cfg.AdvertisedHost = options.get<std::string>("Host");
        cfg.Port = options.get<uint16_t>("Port");
        cfg.RelayPortBegin = options.get<uint16_t>("Begin");
        cfg.RelayPortEnd = options.get<uint16_t>("End");
        cfg.MaxAllocations = options.get<int>("Max");
        return server.Start(cfg);
    };
    relay["Stop"] = &StunTurnServer::Stop;
    relay["Stats"] = [](StunTurnServer &server) {
        auto stats = server.GetStats();
        return std::make_tuple(stats.Running, stats.Port, stats.ActiveCredentials);
    };
    relay["IssueCredentials"] = [](StunTurnServer &server, int ttl, sol::optional<int> quota) {
        auto c = server.IssueCredentials(ttl, std::clamp(quota.value_or(4), 1, 64)).value_or(StunTurnServer::TurnCredentials{});
        return std::make_tuple(c.Username, c.Password, sol::as_table(std::move(c.IceUris)));
    };
    relay["Token"] = [](unsigned bytes) { return AuthUtil::RandomHex(std::min(bytes, 32u)); };

    auto srvType = new_usertype<HttpServer>("HttpServer", sol::no_constructor);
    srvType["new"] = [this](sol::this_state state, sol::optional<std::string> logName) {
        RequirePermission(state, CallingLuaEnv(state), Permission::NetServer, "HttpServer.new");
        auto server = logName && !logName->empty() ? std::make_unique<HttpServer>(mCore, *logName) : std::make_unique<HttpServer>(mCore);
        OnPluginRelease(state, [raw = server.get(), alive = server->GetLifetimeToken()] {
            if (alive.expired())
                return;
            raw->Stop();
            raw->StopSecure();
        });
        return server;
    };
    srvType["Start"] = [this](sol::this_state state, HttpServer &srv, int port) {
        RequirePermission(state, CallingLuaEnv(state), Permission::NetServer, "HttpServer.Start");
        return srv.Start(port);
    };
    srvType["Stop"] = [this](sol::this_state state, HttpServer &srv) {
        RequirePermission(state, CallingLuaEnv(state), Permission::NetServer, "HttpServer.Stop");
        return srv.Stop();
    };
    srvType["SetTlsCertificates"] = [this](sol::this_state state, HttpServer &server,
                                            const std::string &cert, const std::string &key) {
        const auto caller = GetEnvOwner(CallingLuaEnv(state));
        if (!caller.Host && (!caller.Owner || !caller.Owner->IsPrivileged()))
            luaL_error(state, "Only privileged plugins can load server keys");
        auto path = [](const std::string &value) {
            return std::filesystem::path(std::u8string(value.begin(), value.end()));
        };
        return server.SetTlsCertificatePaths(path(cert), path(key));
    };
    srvType["OnMaintenance"] = [this](sol::this_state state, HttpServer &, sol::protected_function tick) {
        auto *plugin = GetResponsiblePlugin(state);
        if (!plugin || !plugin->IsPrivileged())
            luaL_error(state, "Server maintenance requires a privileged plugin");
        auto callback = std::make_shared<sol::protected_function>(std::move(tick));
        auto *timer = event_new(mCore->GetEventBase(), -1, EV_PERSIST, [](evutil_socket_t, short, void *arg) {
            auto result = (*static_cast<sol::protected_function *>(arg))();
            if (!result.valid()) {
                sol::error error = result;
                Out("HttpServer", "Maintenance failed: {}", error.what());
            }
        }, callback.get());
        if (!timer)
            luaL_error(state, "Could not create maintenance timer");
        timeval interval{5, 0};
        event_add(timer, &interval);
        OnPluginRelease(state, [timer, callback] { event_free(timer); });
    };
    srvType["StartSecure"] = [this](sol::this_state state, HttpServer &srv, int port) {
        RequirePermission(state, CallingLuaEnv(state), Permission::NetServer, "HttpServer.StartSecure");
        return srv.StartSecure(port);
    };
    srvType["StopSecure"] = [this](sol::this_state state, HttpServer &srv) {
        RequirePermission(state, CallingLuaEnv(state), Permission::NetServer, "HttpServer.StopSecure");
        return srv.StopSecure();
    };
    srvType["GetVfs"] = &HttpServer::GetVfs;
    static constexpr auto resolveVolume = [](lua_State *L, const std::string &path) {
        sol::table callerEnv = CallingLuaEnv(L);
        UrlContext ctx {};
        LuaScript* callingScript = callerEnv.valid() ? callerEnv["script"].get_or<LuaScript*>(nullptr) : nullptr;
        if (callingScript != nullptr) {
            Url callingScriptUrl = callingScript->GetUrl();
            ctx = {
                .Cwd = callingScriptUrl.GetDirectory(),
                .DefaultProtocolType = callingScriptUrl.GetProtocol(),
                .DefaultHostName = callingScriptUrl.GetHostName(),
            };
        }
        return Url(path, ctx);
    };
    srvType["MountVolume"] = [this](sol::this_state state, HttpServer& self, std::string root, std::string realPath) -> void {
        lua_State* L = state;
        Url volume = resolveVolume(L, realPath);
        RequireUrlAccess(L, volume, "HttpServer:MountVolume");
        VirtualFileSystem::Response res = self.MountVolume(root, volume);
        if (res != VirtualFileSystem::Response::Success) {
            luaL_error(L, "failed to mount volume");
        }
        OnPluginRelease(L, [server = &self, alive = self.GetLifetimeToken(), root, volume] {
            if (!alive.expired())
                server->UnmountVolume(root, volume);
        });
    };
    srvType["UnmountVolume"] = [this](sol::this_state state, HttpServer& self, std::string root, std::string realPath) -> void {
        RequirePermission(state, CallingLuaEnv(state), Permission::NetServer, "HttpServer.UnmountVolume");
        lua_State* L = state;
        VirtualFileSystem::Response res = self.UnmountVolume(root, resolveVolume(L, realPath));
        if (res != VirtualFileSystem::Response::Success) {
            luaL_error(L, "failed to unmount volume");
        }
    };
    srvType["PreStart"] = sol::property([](HttpServer &srv) {
        return srv.GetPreStartSignal();
    });
    srvType["PreStop"] = sol::property([](HttpServer &srv) {
        return srv.GetPreStopSignal();
    });
    srvType["PostStart"] = sol::property([](HttpServer &srv) {
        return srv.GetPostStartSignal();
    });
    srvType["PostStop"] = sol::property([](HttpServer &srv) {
        return srv.GetPostStopSignal();
    });
    srvType["OnRequest"] = sol::property([](HttpServer &srv) {
        return srv.GetOnRequestSignal();
    });
    srvType["AddHandler"] = [this](sol::this_state state, HttpServer &srv, std::string route, sol::protected_function callback) {
        RequirePermission(state, CallingLuaEnv(state), Permission::NetServer, "HttpServer.AddHandler");
        const uint64_t id = srv.AddLuaRouteHandler(std::move(route), std::move(callback));
        OnPluginRelease(state, [server = &srv, alive = srv.GetLifetimeToken(), id] {
            if (!alive.expired())
                server->RemoveLuaRouteHandler(id);
        });
    };
    srvType["RegisterWasmProxySession"] = [this](sol::this_state state, HttpServer &srv, const std::string &host, uint16_t port,
                                             sol::optional<std::string> cookie) {
        RequirePermission(state, CallingLuaEnv(state), Permission::NetServer, "HttpServer.RegisterWasmProxySession");
        return srv.RegisterWasmProxySession(host, port, cookie.value_or(std::string()));
    };

    auto srvEmuType = new_usertype<ServerEmulator>("ServerEmulator", sol::no_constructor, sol::base_classes, sol::bases<HttpServer>());
    srvEmuType["GetRunningInstances"] = [this](ServerEmulator &emu) {
        sol::table tbl = create_table();
        int idx = 1;
        for (const auto &inst : emu.GetRunningInstances()) {
            sol::table row = create_table();
            row["Pid"] = inst.Pid;
            row["Side"] = EngineSideAsString(inst.Side);
            row["Version"] = inst.Version;
            row["Ip"] = inst.Ip;
            if (inst.Port.has_value()) row["Port"] = inst.Port.value();
            if (inst.PlaceId.has_value()) row["PlaceId"] = inst.PlaceId.value();
            row["FirstSeen"] = static_cast<int64_t>(inst.FirstSeen);
            row["LastSeen"] = static_cast<int64_t>(inst.LastSeen);
            tbl[idx++] = row;
        }
        return tbl;
    };
    // For a website's Play button: a ticket for the desktop app's noobwarrior:// link. nil when the account
    // has made too many that haven't been used yet.
    srvEmuType["MintLaunchTicket"] = [this](sol::this_state state, ServerEmulator &emu, int64_t userId, int64_t placeId) -> sol::object {
        RequirePermission(state, CallingLuaEnv(state), Permission::Accounts, "ServerEmulator.MintLaunchTicket");
        std::string ticket = emu.MintLaunchTicket(userId, placeId);
        if (ticket.empty())
            return sol::lua_nil;
        return sol::make_object(state, ticket);
    };
    srvEmuType["GetRunningGameServers"] = [this](ServerEmulator &emu) {
        sol::table tbl = create_table();
        int idx = 1;
        for (const auto &inst : emu.GetRunningGameServers()) {
            sol::table row = create_table();
            row["Pid"] = inst.Pid;
            row["Version"] = inst.Version;
            row["Ip"] = inst.Ip;
            if (inst.Port.has_value()) row["Port"] = inst.Port.value();
            if (inst.PlaceId.has_value()) row["PlaceId"] = inst.PlaceId.value();
            row["FirstSeen"] = static_cast<int64_t>(inst.FirstSeen);
            row["LastSeen"] = static_cast<int64_t>(inst.LastSeen);
            row["StudioHosted"] = inst.StudioHosted;
            // Left nil until the game server's own player report arrives, so "nobody" and "unknown" differ.
            if (inst.PlayerIds.has_value()) {
                sol::table players = create_table();
                for (int64_t id : *inst.PlayerIds)
                    players.add(id);
                row["PlayerIds"] = players;
            }
            tbl[idx++] = row;
        }
        return tbl;
    };

    auto cmdCtxType = new_usertype<CommandContext>("CommandContext", sol::no_constructor);
    cmdCtxType["Reply"] = [](CommandContext& ctx, std::string msg) {
        ctx.Reply(msg);
    };
    cmdCtxType["Args"] = sol::property([](CommandContext& ctx) {
        return ctx.Args;
    });
    cmdCtxType["HasPermission"] = [](CommandContext& ctx, const std::string &permission) {
        return ctx.GetConsole() != nullptr && ctx.GetConsole()->HasPermission(permission);
    };
    // nil for the host at the machine itself, otherwise { Id, Name, DisplayName, Rank }.
    cmdCtxType["User"] = sol::property([](CommandContext& ctx, sol::this_state state) -> sol::object {
        if (ctx.GetConsole() == nullptr || !ctx.GetConsole()->GetUser().has_value())
            return sol::lua_nil;
        const AuthUtil::SessionUser &user = *ctx.GetConsole()->GetUser();
        return sol::make_object(state, sol::state_view(state).create_table_with(
            "Id", user.id, "Name", user.name, "DisplayName", user.displayName, "Rank", user.rank));
    });

    auto consoleType = new_usertype<Console>("Console", sol::no_constructor);
    consoleType["RegisterCommand"] = [this](sol::this_state state, Console& console, std::string name, sol::protected_function func, std::string desc,
                                        sol::optional<std::string> permission) {
        RequirePermission(state, CallingLuaEnv(state), Permission::NoobShell, "Console.RegisterCommand");
        auto cmd = std::make_unique<FuncCommand>(func);
        OnPluginRelease(state, [target = &console, alive = console.GetLifetimeToken(), name, command = cmd.get()] {
            if (!alive.expired())
                target->UnregisterCommand(name, command);
        });
        console.RegisterCommand(name, std::move(cmd), desc, permission.value_or(""));
    };

    auto shellSessionType = new_usertype<ShellSession>("ShellSession", sol::no_constructor);
    shellSessionType["Run"] = &ShellSession::Run;
    shellSessionType["InMode"] = &ShellSession::InMode;
    shellSessionType["IsRunning"] = &ShellSession::IsRunning;
    shellSessionType["Close"] = &ShellSession::Close;

    auto netClientType = new_usertype<LuaNetClient>("NetClient", sol::no_constructor);
    netClientType["new"] = [this](sol::this_state state) {
        RequirePermission(state, CallingLuaEnv(state), Permission::NetClient, "NetClient.new");
        return std::make_unique<LuaNetClient>();
    };
    netClientType["SetTimeout"] = [](LuaNetClient& cli, long secs) { cli.timeout = secs > 0 ? secs : 1; };
    netClientType["SetConnectTimeout"] = [](LuaNetClient& cli, long secs) { cli.connectTimeout = secs > 0 ? secs : 1; };
    netClientType["SetVerifySsl"] = [](LuaNetClient& cli, bool verify) { cli.verifySsl = verify; };
    netClientType["SetHeader"] = [](LuaNetClient& cli, std::string name, std::string value) {
        cli.defaultHeaders.push_back({std::move(name), std::move(value)});
    };
    auto doRequest = [](const std::string &method, const std::string &url, const std::string &body,
                        const std::string &contentType,
                        const std::vector<std::pair<std::string, std::string>> &headers,
                        long timeout, long connectTimeout, bool verifySsl,
                        std::shared_ptr<AsyncGate> gate = nullptr) -> cpr::Response {
        cpr::Session session;
        session.SetUrl(cpr::Url{url});
        cpr::Header h;
        for (const auto &[name, value] : headers)
            h[name] = value;
        if (!contentType.empty())
            h["Content-Type"] = contentType;
        session.SetHeader(h);
        session.SetTimeout(cpr::Timeout{std::chrono::seconds(timeout)});
        const long ct = connectTimeout > 0 ? std::min(connectTimeout, timeout) : timeout;
        session.SetConnectTimeout(cpr::ConnectTimeout{std::chrono::seconds(ct)});
        session.SetVerifySsl(cpr::VerifySsl{verifySsl});
        curl_easy_setopt(session.GetCurlHolder()->handle, CURLOPT_SSL_OPTIONS, (long)CURLSSLOPT_NATIVE_CA);
        if (gate) {
            session.SetProgressCallback(cpr::ProgressCallback{
                [gate](cpr::cpr_pf_arg_t, cpr::cpr_pf_arg_t, cpr::cpr_pf_arg_t, cpr::cpr_pf_arg_t, intptr_t) -> bool {
                    return gate->Alive.load(std::memory_order_acquire);
                }
            });
        }
        if (!body.empty())
            session.SetBody(cpr::Body{body});
        if (method == "POST")    return session.Post();
        if (method == "PUT")     return session.Put();
        if (method == "PATCH")   return session.Patch();
        if (method == "DELETE")  return session.Delete();
        if (method == "HEAD")    return session.Head();
        if (method == "OPTIONS") return session.Options();
        return session.Get();
    };
    auto buildResponse = [this](const cpr::Response &res) -> sol::table {
        sol::table tbl = create_table();
        tbl["Ok"] = (res.error.code == cpr::ErrorCode::OK);
        tbl["Status"] = static_cast<int>(res.status_code);
        tbl["Body"] = res.text;
        if (res.error.code != cpr::ErrorCode::OK)
            tbl["Error"] = res.error.message;
        return tbl;
    };
    auto runAsync = [this, doRequest, buildResponse](std::string method, std::string url, std::string body,
                                                     std::string contentType,
                                                     std::vector<std::pair<std::string, std::string>> headers,
                                                     long timeout, long connectTimeout, bool verifySsl,
                                                     sol::protected_function callback) {
        if (!mAsyncGate || !mAsyncGate->Alive.load(std::memory_order_acquire))
            return;
        const uint64_t id = AddPendingCallback(std::move(callback));
        auto gate = mAsyncGate;
        {
            std::lock_guard lock(gate->Mutex);
            gate->InFlight++;
        }
        std::thread([this, gate, doRequest, buildResponse, id,
                     method = std::move(method), url = std::move(url), body = std::move(body),
                     contentType = std::move(contentType), headers = std::move(headers),
                     timeout, connectTimeout, verifySsl]() mutable {
            cpr::Response res = doRequest(method, url, body, contentType, headers, timeout, connectTimeout, verifySsl, gate);
            {
                std::lock_guard lock(gate->Mutex);
                if (gate->Alive.load(std::memory_order_acquire) && gate->CorePtr != nullptr) {
                    auto resPtr = std::make_shared<cpr::Response>(std::move(res));
                    gate->CorePtr->RunOnEventLoop([this, gate, buildResponse, id, resPtr]() {
                        if (!gate->Alive.load(std::memory_order_acquire))
                            return;
                        auto it = mPendingCallbacks.find(id);
                        if (it == mPendingCallbacks.end())
                            return;
                        sol::protected_function cb = std::move(it->second.Function);
                        mPendingCallbacks.erase(it);
                        if (!cb.valid())
                            return;
                        sol::protected_function_result r = cb(buildResponse(*resPtr));
                        if (!r.valid()) {
                            sol::error err = r;
                            Out("Lua", "NetClient async callback error: {}", err.what());
                        }
                    });
                }
                gate->InFlight--;
            }
            gate->Cv.notify_all();
        }).detach();
    };
    netClientType["Get"] = [doRequest, buildResponse](LuaNetClient &c, std::string url) -> sol::table {
        return buildResponse(doRequest("GET", url, "", "", c.defaultHeaders, c.timeout, c.connectTimeout, c.verifySsl));
    };
    netClientType["Post"] = [doRequest, buildResponse](LuaNetClient &c, std::string url, std::string body, std::string contentType) -> sol::table {
        return buildResponse(doRequest("POST", url, body, contentType, c.defaultHeaders, c.timeout, c.connectTimeout, c.verifySsl));
    };
    netClientType["PostJson"] = [this, doRequest, buildResponse](LuaNetClient &c, std::string url, sol::table tbl) -> sol::table {
        sol::protected_function jsonEncode = (*this)["json"]["stringify"];
        std::string body;
        auto encRes = jsonEncode(tbl);
        if (encRes.valid()) body = encRes.get<std::string>();
        return buildResponse(doRequest("POST", url, body, "application/json", c.defaultHeaders, c.timeout, c.connectTimeout, c.verifySsl));
    };
    netClientType["Request"] = [doRequest, buildResponse](LuaNetClient &c, sol::table params) -> sol::table {
        std::string url = params.get_or<std::string>("Url", "");
        std::string method = params.get_or<std::string>("Method", "GET");
        std::transform(method.begin(), method.end(), method.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        std::string body = params.get_or<std::string>("Body", "");
        std::string contentType = params.get_or<std::string>("ContentType", "");
        std::vector<std::pair<std::string, std::string>> headers = c.defaultHeaders;
        sol::optional<sol::table> extraHeaders = params["Headers"];
        if (extraHeaders) {
            for (const auto &kv : *extraHeaders)
                headers.push_back({kv.first.as<std::string>(), kv.second.as<std::string>()});
        }
        return buildResponse(doRequest(method, url, body, contentType, headers, c.timeout, c.connectTimeout, c.verifySsl));
    };
    netClientType["GetAsync"] = [runAsync](LuaNetClient &c, std::string url, sol::protected_function callback) {
        runAsync("GET", std::move(url), "", "", c.defaultHeaders, c.timeout, c.connectTimeout, c.verifySsl, std::move(callback));
    };
    netClientType["PostAsync"] = [runAsync](LuaNetClient &c, std::string url, std::string body, std::string contentType, sol::protected_function callback) {
        runAsync("POST", std::move(url), std::move(body), std::move(contentType), c.defaultHeaders, c.timeout, c.connectTimeout, c.verifySsl, std::move(callback));
    };
    netClientType["PostJsonAsync"] = [this, runAsync](LuaNetClient &c, std::string url, sol::table tbl, sol::protected_function callback) {
        sol::protected_function jsonEncode = (*this)["json"]["stringify"];
        std::string body;
        auto encRes = jsonEncode(tbl);
        if (encRes.valid()) body = encRes.get<std::string>();
        runAsync("POST", std::move(url), std::move(body), "application/json", c.defaultHeaders, c.timeout, c.connectTimeout, c.verifySsl, std::move(callback));
    };
    netClientType["RequestAsync"] = [runAsync](LuaNetClient &c, sol::table params, sol::protected_function callback) {
        std::string url = params.get_or<std::string>("Url", "");
        std::string method = params.get_or<std::string>("Method", "GET");
        std::transform(method.begin(), method.end(), method.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        std::string body = params.get_or<std::string>("Body", "");
        std::string contentType = params.get_or<std::string>("ContentType", "");
        std::vector<std::pair<std::string, std::string>> headers = c.defaultHeaders;
        sol::optional<sol::table> extraHeaders = params["Headers"];
        if (extraHeaders) {
            for (const auto &kv : *extraHeaders)
                headers.push_back({kv.first.as<std::string>(), kv.second.as<std::string>()});
        }
        runAsync(std::move(method), std::move(url), std::move(body), std::move(contentType), std::move(headers), c.timeout, c.connectTimeout, c.verifySsl, std::move(callback));
    };

    sol::table lhpLib = create_table();
    lhpLib.set_function("Render", [this](sol::this_state state, std::string input, const std::optional<sol::table> &globalsList) -> std::string {
        lua_State* L = state;
        sol::table callerEnv = CallingLuaEnv(L);
        sol::table fallback = callerEnv.valid() ? callerEnv : sol::table(globals());
        sol::environment globalsEnv = sol::environment(*this, sol::create, fallback);
        if (globalsList.has_value()) {
            for (const auto &kv : globalsList.value()) {
                globalsEnv[kv.first] = kv.second;
            }
        }

        std::string output;
        Lhp::RenderResponse res = mLhp.Render(globalsEnv, input, &output);
        if (res != Lhp::RenderResponse::Success && res != Lhp::RenderResponse::ExitCalled) {
            luaL_error(L, "failed to render page using lhp");
        }
        return output;
    });
    lhpLib.set_function("RenderFile", [this](sol::this_state state, std::string fileLocation, const std::optional<sol::table> &globalsList) -> std::string {
        lua_State* L = state;
        sol::table callerEnv = CallingLuaEnv(L);
        sol::table fallback = callerEnv.valid() ? callerEnv : sol::table(globals());
        sol::environment globalsEnv = sol::environment(*this, sol::create, fallback);
        if (globalsList.has_value()) {
            for (const auto &kv : globalsList.value()) {
                globalsEnv[kv.first] = kv.second;
            }
        }
        
        UrlContext ctx {};
        sol::object scriptObj = fallback["script"];
        if (scriptObj.get_type() == sol::type::userdata) {
            LuaScript& script = scriptObj.as<LuaScript&>();
            ctx.DefaultProtocolType = script.GetUrl().GetProtocol();
            ctx.DefaultHostName = script.GetUrl().GetHostName();
            ctx.Cwd = script.GetUrl().GetCwd();
        }

        Url url(fileLocation, ctx);
        RequireUrlAccess(L, url, "lhp.RenderFile");

        std::string output;
        Lhp::RenderResponse res = mLhp.Render(globalsEnv, url, &output);
        if (res != Lhp::RenderResponse::Success && res != Lhp::RenderResponse::ExitCalled) {
            luaL_error(L, "failed to render page using lhp");
        }
        return output;
    });
    set("lhp", lhpLib);

    sol::table hashLib = create_table();
    hashLib.set_function("GenerateToken", [](sol::this_state state) -> std::string {
        lua_State* L = state;
        unsigned char tokenBytes[32];
        if (RAND_bytes(tokenBytes, sizeof(tokenBytes)) != 1) {
            luaL_error(L, "failed to generate token");
            return "";
        }
        return HexEncode(tokenBytes, sizeof(tokenBytes));
    });
    hashLib.set_function("HashPassword", [this](sol::this_state state, std::string password) -> sol::object {
        lua_State* L = state;
        constexpr size_t SALT_LEN = 16, HASH_LEN = 32;
        unsigned char salt[SALT_LEN];
        if (RAND_bytes(salt, sizeof(salt)) != 1) {
            luaL_error(L, "failed to generate salt");
            return sol::lua_nil;
        }
        unsigned char hash[HASH_LEN];
        if (!Argon2idHash(password, salt, SALT_LEN, hash, HASH_LEN)) {
            luaL_error(L, "failed to hash password");
            return sol::lua_nil;
        }
        sol::table result = this->create_table();
        result["hash"] = HexEncode(hash, HASH_LEN);
        result["salt"] = HexEncode(salt, SALT_LEN);
        return result;
    });
    hashLib.set_function("VerifyPassword", [](sol::this_state state, std::string password, std::string hashHex, std::string saltHex) -> bool {
        lua_State* L = state;
        constexpr size_t HASH_LEN = 32;
        std::vector<unsigned char> salt;
        if (!HexDecode(saltHex, salt) || salt.size() != 16) {
            luaL_error(L, "malformed salt");
            return false;
        }
        unsigned char hash[HASH_LEN];
        if (!Argon2idHash(password, salt.data(), salt.size(), hash, HASH_LEN)) {
            luaL_error(L, "failed to hash password");
            return false;
        }
        std::string computed = HexEncode(hash, HASH_LEN);
        if (computed.size() != hashHex.size()) return false;
        return CRYPTO_memcmp(computed.data(), hashHex.data(), computed.size()) == 0;
    });
    hashLib.set_function("Sha256", [](const std::string &data) -> std::string {
        unsigned char digest[SHA256_DIGEST_LENGTH];
        SHA256(reinterpret_cast<const unsigned char*>(data.data()), data.size(), digest);
        return HexEncode(digest, sizeof(digest));
    });
    set("hash", hashLib);

    // Ed25519 for federation signing. Keys/signatures are hex (see AuthUtil).
    sol::table cryptoLib = create_table();
    cryptoLib.set_function("GenerateEd25519", [this]() -> sol::object {
        std::string priv, pub;
        if (!AuthUtil::GenerateEd25519(priv, pub))
            return sol::lua_nil;
        sol::table t = this->create_table();
        t["priv"] = priv;
        t["pub"] = pub;
        return t;
    });
    cryptoLib.set_function("Sign", [](const std::string &privHex, const std::string &msg) -> std::string {
        return AuthUtil::Ed25519Sign(privHex, msg);
    });
    cryptoLib.set_function("Verify", [](const std::string &pubHex, const std::string &msg, const std::string &sigHex) -> bool {
        return AuthUtil::Ed25519Verify(pubHex, msg, sigHex);
    });
    cryptoLib.set_function("HmacSha1Base64", [](const std::string &secret, const std::string &msg) -> std::string {
        unsigned char digest[EVP_MAX_MD_SIZE];
        unsigned int digestLen = 0;
        if (!HMAC(EVP_sha1(), secret.data(), static_cast<int>(secret.size()),
                  reinterpret_cast<const unsigned char *>(msg.data()), msg.size(),
                  digest, &digestLen) || digestLen == 0) {
            return {};
        }
        std::string encoded(((digestLen + 2) / 3) * 4 + 1, '\0');
        const int written = EVP_EncodeBlock(reinterpret_cast<unsigned char *>(encoded.data()),
                                            digest, static_cast<int>(digestLen));
        encoded.resize(written > 0 ? static_cast<size_t>(written) : 0);
        return encoded;
    });
    set("crypto", cryptoLib);

    // The place/avatar renderer. Calls block until the image is ready (asset lookups keep being
    // answered meanwhile) and return PNG bytes, or nil and a reason.
    sol::table renderLib = create_table();
    {
        using namespace NoobWarrior::Render;
        auto optInt = [](const sol::optional<sol::table> &opts, const char *key, int fallback) {
            if (!opts) return fallback;
            sol::optional<double> v = (*opts)[key];
            return v ? static_cast<int>(*v) : fallback;
        };
        auto optString = [](const sol::optional<sol::table> &opts, const char *key) {
            if (!opts) return std::string();
            sol::optional<std::string> v = (*opts)[key];
            return v ? *v : std::string();
        };
        auto applyOptions = [optInt, optString](RenderOptions &o, const sol::optional<sol::table> &opts) {
            const int size = optInt(opts, "size", 0);
            o.Width = optInt(opts, "width", size > 0 ? size : o.Width);
            o.Height = optInt(opts, "height", size > 0 ? size : o.Height);
            o.Supersample = optInt(opts, "supersample", o.Supersample);
            if (optString(opts, "camera") == "saved")
                o.Camera = CameraMode::Saved;
            if (opts) {
                sol::optional<bool> transparent = (*opts)["transparent"];
                if (transparent)
                    o.TransparentBackground = *transparent;
            }
        };
        auto finish = [](sol::this_state s, const RenderResult &r) -> std::tuple<sol::object, sol::object> {
            if (!r.Ok)
                return {sol::lua_nil, sol::make_object(s, r.Error.empty() ? std::string("render failed") : r.Error)};
            const std::vector<unsigned char> png = r.Picture.EncodePng();
            return {sol::make_object(s, std::string(png.begin(), png.end())), sol::lua_nil};
        };
        auto service = [this]() -> RenderService * {
            RenderService *svc = mCore ? mCore->GetRenderService() : nullptr;
            if (svc == nullptr)
                throw sol::error("the renderer is not running");
            return svc;
        };

        auto parseAvatarDesc = [this](sol::table desc) -> AvatarDescription {
            sol::optional<int64_t> userId = desc["user_id"];
            if (userId)
                return AvatarDescription::FromAvatarFetchJson(AvatarAppearance::BuildAvatarFetchJsonForUser(mCore, *userId));
            nlohmann::json j;
            j["avatarType"] = desc.get_or<std::string>("avatar_type", "R6");
            if (sol::optional<sol::table> colors = desc["colors"]) {
                const std::pair<const char *, const char *> keys[] = {{"head", "head"}, {"torso", "torso"},
                    {"left_arm", "leftArm"}, {"right_arm", "rightArm"}, {"left_leg", "leftLeg"}, {"right_leg", "rightLeg"}};
                for (auto &[luaKey, jsonKey] : keys) {
                    sol::object v = (*colors)[luaKey];
                    if (v.is<std::string>())
                        j["colors"][jsonKey] = v.as<std::string>();
                    else if (v.is<double>())
                        j["colors"][jsonKey] = std::format("#{:06X}", static_cast<int>(v.as<double>()) & 0xFFFFFF);
                }
            }
            if (sol::optional<sol::table> worn = desc["worn"])
                for (auto &[k, v] : *worn)
                    if (v.is<double>())
                        j["worn"].push_back(static_cast<int64_t>(v.as<double>()));
            if (sol::optional<sol::table> scales = desc["scales"])
                for (const char *key : {"height", "width", "depth", "head"}) {
                    sol::optional<double> v = (*scales)[key];
                    if (v) j["scales"][key] = *v;
                }
            return AvatarDescription::FromEditorJson(j);
        };

        renderLib.set_function("Avatar", [service, applyOptions, finish, optString, parseAvatarDesc](sol::this_state s, sol::table desc,
                                                                                                   sol::optional<sol::table> opts) {
            AvatarDescription avatar = parseAvatarDesc(desc);
            const AvatarView view = optString(opts, "view") == "headshot" ? AvatarView::Headshot : AvatarView::FullBody;
            RenderService *svc = service();
            RenderOptions o = svc->DefaultOptions(420, 420);
            applyOptions(o, opts);
            return finish(s, svc->RenderAvatarNow(avatar, view, o));
        });
        renderLib.set_function("AvatarScene", [service, parseAvatarDesc](sol::this_state s, sol::table desc) -> sol::variadic_results {
            sol::variadic_results res;
            std::string json = service()->RenderAvatarSceneNow(parseAvatarDesc(desc));
            if (json.empty()) {
                res.push_back(sol::make_object(s, sol::lua_nil));
                res.push_back(sol::make_object(s, std::string("scene build failed")));
            } else {
                res.push_back(sol::make_object(s, std::move(json)));
            }
            return res;
        });
        renderLib.set_function("Asset", [service, applyOptions, finish](sol::this_state s, int64_t id, sol::optional<sol::table> opts) {
            RenderService *svc = service();
            RenderOptions o = svc->DefaultOptions(420, 420);
            applyOptions(o, opts);
            return finish(s, svc->Run([id, o](Backend &b, AssetSource &src) { return RenderAsset(b, id, src, o); }));
        });
        renderLib.set_function("File", [service, applyOptions, finish](sol::this_state s, const std::string &data, sol::optional<sol::table> opts) {
            RenderService *svc = service();
            RenderOptions o = svc->DefaultOptions(420, 420);
            applyOptions(o, opts);
            const Bytes bytes(data.begin(), data.end());
            return finish(s, svc->Run([bytes, o](Backend &b, AssetSource &src) { return RenderFile(b, bytes, src, o); }));
        });
        renderLib.set_function("GetBackend", [service]() { return service()->BackendDescription(); });
    }
    set("render", renderLib);

    sol::table coreLib = create_table();
    coreLib.set_function("GetVersion", []() -> const char* {
        return NOOBWARRIOR_VERSION;
    });
    coreLib.set_function("GetInstallDataDir", [this]() -> VirtualFileSystem* {
        return mCore->GetInstallDataVfs();
    });
    // Log files are only ever addressed by bare name inside the logs folder.
    auto resolveLogFile = [this](const std::string &name, std::filesystem::path &out) -> bool {
        if (name.empty() || name.find_first_of("/\:") != std::string::npos || name.find("..") != std::string::npos)
            return false;
        std::filesystem::path file(name);
        if (file.extension() != ".log")
            return false;
        out = mCore->GetLogPath().parent_path() / file;
        std::error_code ec;
        return std::filesystem::is_regular_file(out, ec);
    };
    coreLib.set_function("GetLogFiles", [this](sol::this_state state) -> sol::table {
        sol::state_view lua(state);
        sol::table result = lua.create_table();
        const std::filesystem::path current = mCore->GetLogPath();
        std::error_code ec;
        std::vector<std::filesystem::directory_entry> files;
        for (const auto &entry : std::filesystem::directory_iterator(current.parent_path(), ec)) {
            if (entry.is_regular_file(ec) && entry.path().extension() == ".log")
                files.push_back(entry);
        }
        std::sort(files.begin(), files.end(), [](const auto &a, const auto &b) {
            std::error_code e;
            return a.last_write_time(e) > b.last_write_time(e);
        });
        int i = 1;
        for (const auto &entry : files) {
            const auto written = entry.last_write_time(ec);
            const auto system = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                written - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
            sol::table row = lua.create_table();
            row["Name"] = entry.path().filename().string();
            row["Size"] = static_cast<int64_t>(entry.file_size(ec));
            row["Modified"] = static_cast<int64_t>(std::chrono::duration_cast<std::chrono::seconds>(system.time_since_epoch()).count());
            row["Current"] = std::filesystem::equivalent(entry.path(), current, ec);
            result[i++] = row;
        }
        return result;
    });
    // A negative offset counts back from the end. Returns the text, the file's size and where the text starts.
    coreLib.set_function("ReadLogFile", [resolveLogFile](sol::this_state state, const std::string &name, int64_t offset,
                                                        int64_t length) -> std::tuple<sol::object, int64_t, int64_t> {
        std::filesystem::path path;
        if (!resolveLogFile(name, path))
            return { sol::lua_nil, 0, 0 };
        std::error_code ec;
        const int64_t size = static_cast<int64_t>(std::filesystem::file_size(path, ec));
        length = std::clamp<int64_t>(length, 0, 1024 * 1024);
        int64_t start = offset < 0 ? std::max<int64_t>(0, size + offset) : std::min(offset, size);
        length = std::min(length, size - start);
        std::ifstream file(path, std::ios::binary);
        std::string data(static_cast<size_t>(length), '\0');
        file.seekg(start);
        file.read(data.data(), length);
        data.resize(static_cast<size_t>(file.gcount()));
        return { sol::make_object(state, data), size, start };
    });
    coreLib.set_function("DeleteLogFile", [this, resolveLogFile](const std::string &name) -> bool {
        std::filesystem::path path;
        std::error_code ec;
        if (!resolveLogFile(name, path) || std::filesystem::equivalent(path, mCore->GetLogPath(), ec))
            return false;
        return std::filesystem::remove(path, ec);
    });
    coreLib.set_function("GetUserDataDir", [this]() -> VirtualFileSystem* {
        return mCore->GetUserDataVfs();
    });
    coreLib.set_function("GetPluginDataDir", [this]() -> VirtualFileSystem* {
        return mCore->GetPluginDataVfs();
    });
    coreLib["ConsoleAdded"] = mCore->GetConsoleAddedSignal();
    coreLib.set_function("GetEmuDbManager", [this]() -> EmuDbManager* {
        return mCore->GetEmuDbManager();
    });
    coreLib.set_function("GetMasterDatabase", [this]() -> EmuDb* {
        return mCore->GetEmuDbManager()->GetMasterDatabase();
    });
    coreLib.set_function("GetBaseplatePlaceData", []() -> std::string {
        const std::vector<unsigned char> &data = BuiltinPlaces::Baseplate();
        return std::string(data.begin(), data.end());
    });
    coreLib.set_function("HasWasmClient", [this]() -> bool {
        return mCore->GetWasmClientDir().has_value();
    });
    coreLib.set_function("GetWasmClientDir", [this]() -> std::string {
        auto dir = mCore->GetWasmClientDir();
        return dir.has_value() ? dir->string() : std::string();
    });
    coreLib.set_function("ResolveSession", [this](sol::this_state state, const std::string &token) -> sol::object {
        EmuDbManager *mgr = mCore->GetEmuDbManager();
        if (mgr == nullptr)
            return sol::lua_nil;

        Registry *reg = mCore->GetRegistry();
        int64_t ttlSeconds = 0;
        if (reg != nullptr)
            ttlSeconds = reg->GetKeyValue<int64_t>("emu.auth.session_ttl_days").value_or(30) * 86400;

        std::optional<AuthUtil::SessionUser> user = AuthUtil::ResolveSessionUser(mgr, reg, token, ttlSeconds);
        if (!user.has_value())
            return sol::lua_nil;

        sol::table result = sol::state_view(state).create_table();
        result["Id"] = user->id;
        result["Name"] = user->name;
        result["DisplayName"] = user->displayName;
        result["Rank"] = user->rank;
        result["IsGuest"] = user->isGuest;
        result["IsFederated"] = user->isFederated;
        return result;
    });
    // The local account the app on this machine acts as: the local player with auth off, otherwise who
    // the emulator last launched (ResolveJoiningUser's loopback case). Guests and master accounts give nil.
    coreLib.set_function("LaunchUser", [this](sol::this_state state) -> sol::object {
        ServerEmulator *emu = mCore->GetServerEmulator();
        EmuDbManager *mgr = mCore->GetEmuDbManager();
        if (emu == nullptr || mgr == nullptr)
            return sol::lua_nil;
        Registry *reg = mCore->GetRegistry();
        std::optional<AuthUtil::SessionUser> launch;
        if (reg != nullptr && !reg->GetKeyValue<bool>("emu.auth.enabled").value_or(false))
            launch = AuthUtil::LocalPlayer(mCore);
        else
            launch = emu->GetCurrentLaunchUser();
        if (!launch || launch->isGuest || launch->isFederated)
            return sol::lua_nil;
        std::optional<AuthUtil::SessionUser> user = AuthUtil::GetAccount(mgr->GetMasterDatabase(), launch->id);
        if (!user)
            return sol::lua_nil;
        sol::table result = sol::state_view(state).create_table();
        result["Id"] = user->id;
        result["Name"] = user->name;
        result["DisplayName"] = user->displayName;
        result["Rank"] = user->rank;
        result["IsGuest"] = false;
        result["IsFederated"] = false;
        return result;
    });
    coreLib.set_function("HasPermission", [this](sol::object session, const std::string &permission) -> bool {
        int64_t userId = 0;
        int64_t rank = kUserRankGuest;
        if (session.is<sol::table>()) {
            sol::table tbl = session.as<sol::table>();
            userId = tbl.get_or("Id", static_cast<int64_t>(0));
            rank = tbl.get_or("Rank", kUserRankGuest);
        }
        return AuthUtil::HasPermission(mCore->GetRegistry(), userId, rank, permission);
    });
    coreLib.set_function("IsLoopback", [](const std::string &ip) -> bool {
        return !ip.empty() && IsLoopbackOrEmpty(ip);
    });
    coreLib.set_function("GetAccount", [this](sol::this_state state, int64_t userId) -> sol::object {
        EmuDb *db = mCore->GetEmuDbManager()->GetMasterDatabase();
        if (db == nullptr || db->Fail())
            return sol::lua_nil;
        std::optional<AuthUtil::SessionUser> user = AuthUtil::GetAccount(db, userId);
        if (!user.has_value())
            return sol::lua_nil;
        sol::table result = sol::state_view(state).create_table();
        result["Id"] = user->id;
        result["Name"] = user->name;
        result["DisplayName"] = user->displayName;
        result["Rank"] = user->rank;
        result["IsGuest"] = user->isGuest;
        result["IsFederated"] = user->isFederated;
        result["IsBanned"] = AuthUtil::GetActiveBan(db, user->id).has_value();
        return result;
    });
    coreLib.set_function("RunConsoleCommand", [this](const std::string &command, sol::optional<int64_t> userId) -> std::tuple<bool, std::string> {
        std::ostringstream out;
        Console console(mCore, &out, nullptr);
        console.SetInteractive(false);
        Registry *reg = mCore->GetRegistry();
        const bool authEnabled = reg != nullptr && reg->GetKeyValue<bool>("emu.auth.enabled").value_or(false);
        if (authEnabled && userId.has_value()) {
            EmuDb *db = mCore->GetEmuDbManager()->GetMasterDatabase();
            std::optional<AuthUtil::SessionUser> acct = db != nullptr && !db->Fail() ? AuthUtil::GetAccount(db, *userId) : std::nullopt;
            if (!acct.has_value())
                return { false, "Account not found." };
            if (AuthUtil::GetActiveBan(db, acct->id).has_value())
                return { false, "Account is banned." };
            console.SetUser(*acct);
        }
        std::istringstream lines(command);
        for (std::string line; std::getline(lines, line);) {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            const size_t first = line.find_first_not_of(" \t");
            if (first == std::string::npos)
                continue;
            console.SubmitLine(line.substr(first));
            if (!console.IsRunning())
                break;
        }
        return { console.GetFailedCount() == 0, out.str() };
    });
    coreLib.set_function("ChatPush", [this](std::string key, std::string text) -> int64_t {
        return mCore->GetChatHub() ? static_cast<int64_t>(mCore->GetChatHub()->Push(key, text)) : 0;
    });
    // A steady clock in milliseconds, for timing things; only differences between two calls mean anything.
    coreLib.set_function("Milliseconds", []() -> double {
        return static_cast<double>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    });
    // Fields the platform can't measure are left nil.
    coreLib.set_function("GetServerStatus", [this](sol::this_state state) -> sol::table {
        SystemStatus status = GetSystemStatus(mCore->GetUserDataDir());
        sol::table t = sol::state_view(state).create_table();
        t["Uptime"] = status.UptimeSeconds;
        t["CpuCount"] = status.CpuCount;
        if (status.Load1) { t["Load1"] = *status.Load1; t["Load5"] = *status.Load5; t["Load15"] = *status.Load15; }
        if (status.ProcessMemoryBytes) t["ProcessMemory"] = static_cast<double>(*status.ProcessMemoryBytes);
        if (status.SystemMemoryTotal) t["MemoryTotal"] = static_cast<double>(*status.SystemMemoryTotal);
        if (status.SystemMemoryAvailable) t["MemoryAvailable"] = static_cast<double>(*status.SystemMemoryAvailable);
        if (status.DiskTotal) t["DiskTotal"] = static_cast<double>(*status.DiskTotal);
        if (status.DiskAvailable) t["DiskAvailable"] = static_cast<double>(*status.DiskAvailable);
        t["EmulatorRunning"] = mCore->IsServerEmulatorRunning();
        t["Processes"] = static_cast<int64_t>(mCore->GetRunningChildProcesses().size());
        t["PreparingPlaces"] = static_cast<int64_t>(mCore->GetPreparingServerPlaces().size());
        return t;
    });
    coreLib.set_function("ChatSocketCount", [this](std::string key) -> int64_t {
        return mCore->GetChatHub() ? static_cast<int64_t>(mCore->GetChatHub()->Count(key)) : 0;
    });
    coreLib.set_function("ChatCloseSockets", [this](std::string key) {
        if (mCore->GetChatHub())
            mCore->GetChatHub()->Close(key);
    });
    coreLib.set_function("TunnelRelayStats", [this]() -> std::tuple<int64_t, int64_t> {
        if (!mCore->GetTunnelRelayHub())
            return {0, 0};
        const auto stats = mCore->GetTunnelRelayHub()->GetStats();
        return {static_cast<int64_t>(stats.ActivePairs), static_cast<int64_t>(stats.WaitingSockets)};
    });
    coreLib.set_function("TunnelRelayClose", [this](std::string token) {
        if (mCore->GetTunnelRelayHub())
            mCore->GetTunnelRelayHub()->Close(token);
    });
    coreLib.set_function("OpenShellSession", [this](sol::this_state state, sol::optional<int64_t> userId) -> std::tuple<sol::object, sol::object> {
        std::optional<int64_t> accountId = userId.has_value() ? std::optional<int64_t>(*userId) : std::nullopt;
        auto session = std::make_shared<ShellSession>(mCore, accountId);
        if (!session->GetError().empty())
            return { sol::lua_nil, sol::make_object(state, session->GetError()) };
        std::erase_if(mShellSessions, [](const std::weak_ptr<ShellSession> &w) { return w.expired(); });
        mShellSessions.push_back(session);
        return { sol::make_object(state, session), sol::lua_nil };
    });
    // Checks the password again before the control panel opens a shell, and hands back a one-time
    // ticket for the socket. Returns nil and a reason when the answer is no.
    coreLib.set_function("MintShellTicket", [this](const std::string &name, const std::string &password)
                                                -> std::tuple<sol::optional<std::string>, std::string> {
        EmuDb *db = mCore->GetEmuDbManager()->GetMasterDatabase();
        std::optional<AuthUtil::SessionUser> user = AuthUtil::CheckPassword(db, name, password);
        if (!user.has_value())
            return { sol::nullopt, "That password is wrong." };
        if (std::optional<AuthUtil::UserBan> ban = AuthUtil::GetActiveBan(db, user->id))
            return { sol::nullopt, AuthUtil::BanMessage(*ban) };
        if (!AuthUtil::HasPermission(mCore->GetRegistry(), *user, "shell"))
            return { sol::nullopt, "Your rank isn't high enough to use the shell." };
        std::string ticket = mCore->GetWebShell()->MintTicket(*user);
        if (ticket.empty())
            return { sol::nullopt, "Couldn't make a ticket for the shell." };
        return { ticket, "" };
    });
    // The control panel's file browser. root is "data" (the user data folder) or "install" (read
    // only), and paths are "/"-separated inside it. Each returns nil and a reason when it fails.
    {
        using namespace FileBrowser;
        auto entryTable = [](sol::state_view lua, const Entry &entry) {
            return lua.create_table_with("Name", entry.Name, "Path", entry.Path, "Folder", entry.Folder,
                                         "Size", static_cast<double>(entry.Size), "Modified", entry.Modified,
                                         "HasSubfolders", entry.HasSubfolders);
        };
        auto pathList = [](sol::table paths) {
            std::vector<std::string> out;
            for (auto &[key, value] : paths)
                if (value.is<std::string>())
                    out.push_back(value.as<std::string>());
            return out;
        };
        auto done = [](sol::this_state state, Error error) -> std::tuple<sol::object, std::string> {
            if (error == Error::None)
                return { sol::make_object(state, true), "" };
            return { sol::lua_nil, Describe(error) };
        };
        coreLib.set_function("ListFiles", [this, entryTable](sol::this_state state, const std::string &rootName,
                                                             const std::string &folder) -> std::tuple<sol::object, std::string> {
            std::optional<Root> root = ParseRoot(rootName);
            if (!root.has_value())
                return { sol::lua_nil, Describe(Error::BadRoot) };
            std::vector<Entry> entries;
            if (Error error = List(mCore, *root, folder, entries); error != Error::None)
                return { sol::lua_nil, Describe(error) };
            sol::state_view lua(state);
            sol::table out = lua.create_table();
            for (size_t i = 0; i < entries.size(); i++)
                out[i + 1] = entryTable(lua, entries[i]);
            return { out, "" };
        });
        coreLib.set_function("StatFile", [this, entryTable](sol::this_state state, const std::string &rootName,
                                                            const std::string &path) -> std::tuple<sol::object, std::string> {
            std::optional<Root> root = ParseRoot(rootName);
            if (!root.has_value())
                return { sol::lua_nil, Describe(Error::BadRoot) };
            Entry entry;
            if (Error error = Stat(mCore, *root, path, entry); error != Error::None)
                return { sol::lua_nil, Describe(error) };
            return { entryTable(state, entry), "" };
        });
        coreLib.set_function("SearchFiles", [this, entryTable](sol::this_state state, const std::string &rootName,
                                                               const std::string &folder, const std::string &query,
                                                               sol::optional<int> limit) -> std::tuple<sol::object, std::string> {
            std::optional<Root> root = ParseRoot(rootName);
            if (!root.has_value())
                return { sol::lua_nil, Describe(Error::BadRoot) };
            std::vector<Entry> entries;
            const size_t max = static_cast<size_t>(std::clamp(limit.value_or(500), 1, 5000));
            if (Error error = Search(mCore, *root, folder, query, max, entries); error != Error::None)
                return { sol::lua_nil, Describe(error) };
            sol::state_view lua(state);
            sol::table out = lua.create_table();
            for (size_t i = 0; i < entries.size(); i++)
                out[i + 1] = entryTable(lua, entries[i]);
            return { out, "" };
        });
        coreLib.set_function("MeasureFiles", [this](sol::this_state state, const std::string &rootName,
                                                    const std::string &path) -> std::tuple<sol::object, std::string> {
            std::optional<Root> root = ParseRoot(rootName);
            if (!root.has_value())
                return { sol::lua_nil, Describe(Error::BadRoot) };
            FolderSize size;
            if (Error error = Measure(mCore, *root, path, size); error != Error::None)
                return { sol::lua_nil, Describe(error) };
            return { sol::state_view(state).create_table_with("Bytes", static_cast<double>(size.Bytes),
                         "Files", static_cast<double>(size.Files), "Folders", static_cast<double>(size.Folders),
                         "Partial", size.Partial), "" };
        });
        coreLib.set_function("CreateFolder", [this, done](sol::this_state state, const std::string &rootName,
                                                          const std::string &folder, const std::string &name) {
            std::optional<Root> root = ParseRoot(rootName);
            return done(state, root.has_value() ? FileBrowser::CreateFolder(mCore, *root, folder, name) : Error::BadRoot);
        });
        coreLib.set_function("RenameFile", [this, done](sol::this_state state, const std::string &rootName,
                                                        const std::string &path, const std::string &newName) {
            std::optional<Root> root = ParseRoot(rootName);
            return done(state, root.has_value() ? Rename(mCore, *root, path, newName) : Error::BadRoot);
        });
        coreLib.set_function("DeleteFiles", [this, done, pathList](sol::this_state state, const std::string &rootName,
                                                                   sol::table paths) {
            std::optional<Root> root = ParseRoot(rootName);
            return done(state, root.has_value() ? Delete(mCore, *root, pathList(paths)) : Error::BadRoot);
        });
        coreLib.set_function("CopyFiles", [this, done, pathList](sol::this_state state, const std::string &fromName,
                                                                 sol::table paths, const std::string &toName,
                                                                 const std::string &folder) {
            std::optional<Root> from = ParseRoot(fromName);
            std::optional<Root> to = ParseRoot(toName);
            return done(state, from.has_value() && to.has_value()
                ? FileBrowser::Copy(mCore, *from, pathList(paths), *to, folder) : Error::BadRoot);
        });
        coreLib.set_function("MoveFiles", [this, done, pathList](sol::this_state state, const std::string &rootName,
                                                                 sol::table paths, const std::string &folder) {
            std::optional<Root> root = ParseRoot(rootName);
            return done(state, root.has_value() ? Move(mCore, *root, pathList(paths), folder) : Error::BadRoot);
        });
        coreLib.set_function("SaveFile", [this, done](sol::this_state state, const std::string &rootName,
                                                      const std::string &folder, const std::string &name,
                                                      const std::string &data, sol::optional<bool> overwrite) {
            std::optional<Root> root = ParseRoot(rootName);
            return done(state, root.has_value()
                ? FileBrowser::Write(mCore, *root, folder, name, data, overwrite.value_or(false)) : Error::BadRoot);
        });
        coreLib.set_function("AppendFile", [this, done](sol::this_state state, const std::string &rootName,
                                                        const std::string &folder, const std::string &name,
                                                        const std::string &data, sol::optional<bool> truncate) {
            std::optional<Root> root = ParseRoot(rootName);
            return done(state, root.has_value()
                ? FileBrowser::Append(mCore, *root, folder, name, data, truncate.value_or(false)) : Error::BadRoot);
        });
        coreLib.set_function("ReadFileHead", [this](const std::string &rootName, const std::string &path,
                                                    sol::optional<int64_t> maxBytes)
                                                    -> std::tuple<sol::optional<std::string>, std::string> {
            std::optional<Root> root = ParseRoot(rootName);
            if (!root.has_value())
                return { sol::nullopt, Describe(Error::BadRoot) };
            std::string out;
            const size_t limit = static_cast<size_t>(std::max<int64_t>(maxBytes.value_or(64), 0));
            if (Error error = FileBrowser::ReadHead(mCore, *root, path, limit, out); error != Error::None)
                return { sol::nullopt, Describe(error) };
            return { std::move(out), "" };
        });
        coreLib.set_function("MoveFile", [this, done](sol::this_state state, const std::string &rootName,
                                                      const std::string &sourcePath, const std::string &destFolder,
                                                      const std::string &destName, sol::optional<bool> overwrite) {
            std::optional<Root> root = ParseRoot(rootName);
            return done(state, root.has_value()
                ? FileBrowser::MoveItem(mCore, *root, sourcePath, destFolder, destName, overwrite.value_or(false))
                : Error::BadRoot);
        });
        // Strips private data from a database file on a worker thread. callback(ok, sha256, removed, error)
        // runs on the event loop once it's done.
        coreLib.set_function("StripWorkshopDatabaseAsync", [this](const std::string &fileUrl, sol::protected_function callback) {
            if (!mAsyncGate || !mAsyncGate->Alive.load(std::memory_order_acquire))
                return;
            const uint64_t cbId = AddPendingCallback(std::move(callback));
            auto gate = mAsyncGate;
            {
                std::lock_guard lock(gate->Mutex);
                gate->InFlight++;
            }
            std::thread([this, gate, cbId, path = Url(fileUrl).ResolveAsLocalPath(mCore)]() mutable {
                auto result = std::make_shared<WorkshopSanitizer::Result>(WorkshopSanitizer::StripInPlace(path));
                {
                    std::lock_guard lock(gate->Mutex);
                    if (gate->Alive.load(std::memory_order_acquire) && gate->CorePtr != nullptr) {
                        gate->CorePtr->RunOnEventLoop([this, gate, cbId, result] {
                            if (!gate->Alive.load(std::memory_order_acquire))
                                return;
                            auto it = mPendingCallbacks.find(cbId);
                            if (it == mPendingCallbacks.end())
                                return;
                            sol::protected_function cb = std::move(it->second.Function);
                            mPendingCallbacks.erase(it);
                            if (!cb.valid())
                                return;
                            sol::state_view lua(cb.lua_state());
                            sol::table removed = lua.create_table();
                            for (const std::string &line : result->Removed)
                                removed.add(line);
                            sol::protected_function_result r = cb(result->Ok, result->Sha256, removed, result->Error);
                            if (!r.valid()) {
                                sol::error err = r;
                                Out("Lua", "StripWorkshopDatabaseAsync callback failed: {}", err.what());
                            }
                        });
                    }
                    gate->InFlight--;
                }
                gate->Cv.notify_all();
            }).detach();
        });
        // Reads one file out of a zip or .nwp archive, told apart by content since uploads are stored under other names.
        coreLib.set_function("ReadArchiveFile", [this](const std::string &archiveUrl, const std::string &entry,
                                                       sol::optional<int64_t> maxBytes) -> sol::optional<std::string> {
            if (entry.find("..") != std::string::npos)
                return sol::nullopt;
            const std::filesystem::path path = Url(archiveUrl).ResolveAsLocalPath(mCore);
            std::error_code ec;
            if (!std::filesystem::is_regular_file(path, ec))
                return sol::nullopt;
            char magic[16] = {};
            std::ifstream(path, std::ios::binary).read(magic, sizeof(magic));
            std::unique_ptr<VirtualFileSystem> vfs;
            if (std::memcmp(magic, "SQLite format 3", 16) == 0)
                vfs = std::make_unique<ArchiveDbFileSystem>(path.string(), SqlDb::OpenMode::ReadOnly);
            else if (std::memcmp(magic, "PK\x03\x04", 4) == 0)
                vfs = std::make_unique<ZipFileSystem>(path);
            if (vfs == nullptr || vfs->Fail())
                return sol::nullopt;
            const std::string normalized = entry.starts_with("/") ? entry : "/" + entry;
            std::optional<std::string> out;
            if (vfs->EntryExists(normalized)) {
                FSEntryInfo info = vfs->GetEntryFromPath(normalized);
                const uint64_t limit = static_cast<uint64_t>(std::max<int64_t>(maxBytes.value_or(4 * 1024 * 1024), 0));
                if (!info.Failed && info.Type == FSEntryInfo::Type::File && info.Size <= limit) {
                    if (FSEntryHandle handle = vfs->OpenHandle(normalized); handle != 0) {
                        std::vector<unsigned char> bytes;
                        if (info.Size == 0 || vfs->ReadHandleChunk(handle, &bytes, static_cast<unsigned int>(info.Size)))
                            out = std::string(bytes.begin(), bytes.end());
                        vfs->CloseHandle(handle);
                    }
                }
            }
            if (!out.has_value())
                return sol::nullopt;
            return *out;
        });
        coreLib.set_function("ZipFiles", [this, pathList](const std::string &rootName, sol::table paths)
                                                         -> std::tuple<sol::optional<std::string>, std::string> {
            std::optional<Root> root = ParseRoot(rootName);
            if (!root.has_value())
                return { sol::nullopt, Describe(Error::BadRoot) };
            std::string zipPath;
            if (Error error = FileBrowser::Zip(mCore, *root, pathList(paths), zipPath); error != Error::None)
                return { sol::nullopt, Describe(error) };
            return { zipPath, "" };
        });
    }
    // The task scheduler. Tasks go in and out as tables shaped like the ones in tasks.luau.
    {
        auto describe = [this](sol::state_view lua, const TaskScheduler::Task &task, bool withRuns) {
            sol::table row = TaskScheduler::ToTable(lua, task, withRuns);
            row["trigger_text"] = TaskScheduler::Describe(task.When);
            row["next_run"] = task.Enabled ? task.NextRun : 0;
            row["running"] = task.Running;
            row["is_builtin"] = task.IsBuiltin();
            if (task.OwnerId != 0) {
                if (auto owner = AuthUtil::GetAccount(mCore->GetEmuDbManager()->GetMasterDatabase(), task.OwnerId))
                    row["owner_name"] = owner->name;
            }
            return row;
        };
        coreLib.set_function("GetTasks", [this, describe](sol::this_state state) -> sol::table {
            sol::state_view lua(state);
            sol::table out = lua.create_table();
            if (TaskScheduler *scheduler = mCore->GetTaskScheduler()) {
                int n = 1;
                for (const TaskScheduler::Task *task : scheduler->GetTasks())
                    out[n++] = describe(lua, *task, false);
            }
            return out;
        });
        coreLib.set_function("GetTask", [this, describe](sol::this_state state, const std::string &id) -> sol::object {
            TaskScheduler *scheduler = mCore->GetTaskScheduler();
            const TaskScheduler::Task *task = scheduler != nullptr ? scheduler->Find(id) : nullptr;
            if (task == nullptr)
                return sol::lua_nil;
            return describe(state, *task, true);
        });
        // ownerId is whose rank the task's commands run with, normally the person saving it.
        coreLib.set_function("SaveTask", [this](sol::table input, sol::optional<int64_t> ownerId)
                                                -> std::tuple<sol::optional<std::string>, std::string> {
            TaskScheduler *scheduler = mCore->GetTaskScheduler();
            std::optional<TaskScheduler::Task> task = TaskScheduler::FromTable(input);
            if (scheduler == nullptr || !task.has_value())
                return { sol::nullopt, "That task isn't valid." };
            task->OwnerId = ownerId.value_or(0);
            std::string id;
            TaskScheduler::SaveResult result = scheduler->Save(*task, &id);
            if (result != TaskScheduler::SaveResult::Saved)
                return { sol::nullopt, TaskScheduler::Describe(result) };
            return { id, "" };
        });
        coreLib.set_function("DeleteTask", [this](const std::string &id) -> bool {
            TaskScheduler *scheduler = mCore->GetTaskScheduler();
            return scheduler != nullptr && scheduler->Delete(id);
        });
        coreLib.set_function("RunTask", [this](sol::this_state state, const std::string &id) -> std::tuple<sol::object, std::string> {
            TaskScheduler *scheduler = mCore->GetTaskScheduler();
            std::optional<TaskScheduler::Run> run = scheduler != nullptr ? scheduler->RunNow(id) : std::nullopt;
            if (!run.has_value())
                return { sol::lua_nil, "That task is already running, or it doesn't exist." };
            return { sol::state_view(state).create_table_with("ok", run->Ok, "output", run->Output,
                         "duration_ms", run->DurationMs, "started", run->Started), "" };
        });
    }
    coreLib.set_function("GetPermissionRank", [this](sol::this_state state, const std::string &permission) -> sol::object {
        std::optional<int64_t> floor = AuthUtil::PermissionFloor(mCore->GetRegistry(), permission);
        if (!floor.has_value())
            return sol::lua_nil;
        return sol::make_object(state, *floor);
    });
    // Builds a /v1.1/avatar-fetch body for a local user id from the master DB. Lets the master-server
    // plugin serve a user's avatar over federation without reimplementing the appearance logic.
    coreLib.set_function("BuildAvatarFetchJson", [this](int64_t userId) -> std::string {
        return AvatarAppearance::BuildAvatarFetchJsonForUser(mCore, userId).dump();
    });
    // /v1/avatar-rules as JSON, with the server's emu.avatar.* rules applied, or Roblox's own rules
    // when robloxDefaults is true.
    coreLib.set_function("GetAvatarRulesJson", [this](sol::optional<bool> robloxDefaults) -> std::string {
        return AvatarAppearance::BuildRulesJson(robloxDefaults.value_or(false) ? nullptr : mCore).dump();
    });
    coreLib.set_function("IsAvatarLimitFixed", [](int assetTypeId) -> bool {
        return AvatarAppearance::IsLimitFixed(assetTypeId);
    });
    coreLib.set_function("AvatarAssetTypeKey", [](const std::string &name) -> std::string {
        return AvatarAppearance::AssetTypeKey(name);
    });

    // Email, through the SMTP server in email.*. SendEmail queues the message and returns true, or nil
    // and a reason; the optional callback gets (ok, error) once the SMTP server has answered.
    coreLib.set_function("SendEmail", [this](sol::this_state state, sol::table msg, sol::optional<sol::protected_function> callback)
                                          -> std::tuple<sol::object, std::string> {
        EmailSender *sender = mCore->GetEmailSender();
        if (sender == nullptr)
            return { sol::lua_nil, "Email isn't available." };
        EmailSender::Message message;
        message.To = msg.get<sol::optional<std::string>>("to").value_or("");
        message.Subject = msg.get<sol::optional<std::string>>("subject").value_or("");
        message.Text = msg.get<sol::optional<std::string>>("text").value_or("");
        message.Html = msg.get<sol::optional<std::string>>("html").value_or("");
        EmailSender::Callback done;
        if (callback.has_value() && callback->valid()) {
            auto fn = std::make_shared<sol::protected_function>(*callback);
            OnPluginRelease(state, [weak = std::weak_ptr(fn)] {
                if (auto pending = weak.lock())
                    *pending = sol::protected_function();
            });
            done = [this, fn](bool ok, const std::string &error) {
                if (!fn->valid())
                    return;
                sol::protected_function_result res = (*fn)(ok, error);
                if (!res.valid()) {
                    sol::error err = res;
                    mCore->Out("Email", "The callback for an email failed: {}", err.what());
                }
            };
        }
        EmailSender::Response res = sender->Send(message, std::move(done));
        if (res != EmailSender::Response::Queued)
            return { sol::lua_nil, EmailSender::Describe(res) };
        return { sol::make_object(state, true), "" };
    });
    // Registration and invite keys. Keys are made and listed by the pages with SQL; these are the checks
    // both websites' account creation shares with the emulator's.
    coreLib.set_function("GetRegistrationMode", [this]() -> std::string {
        return AuthUtil::RegistrationMode(mCore->GetRegistry());
    });
    coreLib.set_function("NormalizeInviteKey", [](const std::string &code) -> std::string {
        return AuthUtil::NormalizeInviteKey(code);
    });
    coreLib.set_function("CheckInviteKey", [this](sol::this_state state, const std::string &code) -> std::tuple<sol::object, std::string> {
        std::string problem = AuthUtil::CheckInviteKey(mCore->GetEmuDbManager()->GetMasterDatabase(), code);
        if (!problem.empty())
            return { sol::lua_nil, problem };
        return { sol::make_object(state, true), "" };
    });
    coreLib.set_function("UseInviteKey", [this](const std::string &code, int64_t newUserId) -> bool {
        EmuDb *db = mCore->GetEmuDbManager()->GetMasterDatabase();
        return db != nullptr && !db->Fail() && AuthUtil::UseInviteKey(db, code, newUserId);
    });
    coreLib.set_function("GetRegistrationRules", [this](sol::this_state state) -> sol::table {
        sol::state_view lua(state);
        AuthUtil::RegistrationRules r = AuthUtil::GetRegistrationRules(mCore->GetRegistry());
        sol::table tbl = lua.create_table();
        tbl["min_age"] = r.minAge;
        tbl["age_verification"] = r.ageVerification;
        tbl["username_min_length"] = r.usernameMinLength;
        tbl["username_max_length"] = r.usernameMaxLength;
        tbl["username_pattern"] = r.usernamePattern;
        sol::table blocked = lua.create_table();
        for (size_t i = 0; i < r.blockedUsernames.size(); i++)
            blocked[i + 1] = r.blockedUsernames[i];
        tbl["blocked_usernames"] = blocked;
        tbl["password_min_length"] = r.passwordMinLength;
        tbl["require_email"] = r.requireEmail;
        tbl["require_email_verification"] = r.requireEmailVerification;
        tbl["tos_enabled"] = r.tosEnabled;
        tbl["tos_version"] = r.tosVersion;
        tbl["privacy_enabled"] = r.privacyEnabled;
        tbl["privacy_version"] = r.privacyVersion;
        tbl["rules_enabled"] = r.rulesEnabled;
        return tbl;
    });
    coreLib.set_function("GetDefaultRegistrationTemplates", [](sol::this_state state) -> sol::table {
        sol::state_view lua(state);
        sol::table tbl = lua.create_table();
        tbl["tos"] = AuthUtil::DefaultTosTemplate();
        tbl["privacy"] = AuthUtil::DefaultPrivacyTemplate();
        tbl["rules"] = AuthUtil::DefaultRulesTemplate();
        sol::table blocked = lua.create_table();
        const auto &defBlocked = AuthUtil::DefaultBlockedUsernames();
        for (size_t i = 0; i < defBlocked.size(); i++)
            blocked[i + 1] = defBlocked[i];
        tbl["blocked_usernames"] = blocked;
        return tbl;
    });
    coreLib.set_function("ValidateRegistration", [this](sol::this_state state, sol::table inputTbl) -> std::tuple<sol::object, std::string> {
        AuthUtil::RegistrationInput input;
        input.username = inputTbl.get_or("username", std::string());
        input.password = inputTbl.get_or("password", std::string());
        input.email = inputTbl.get_or("email", std::string());
        input.ageConfirmed = inputTbl.get_or("age_confirmed", false);
        input.birthDate = inputTbl.get_or("birth_date", std::string());
        input.tosAccepted = inputTbl.get_or("tos_accepted", false);
        input.privacyAccepted = inputTbl.get_or("privacy_accepted", false);
        input.rulesAccepted = inputTbl.get_or("rules_accepted", false);
        std::string problem = AuthUtil::ValidateRegistration(mCore->GetRegistry(), input);
        if (!problem.empty())
            return { sol::lua_nil, problem };
        return { sol::make_object(state, true), "" };
    });
    coreLib.set_function("RecordRegistrationMetadata", [this](int64_t userId, sol::table inputTbl) -> bool {
        EmuDb *db = mCore->GetEmuDbManager()->GetMasterDatabase();
        if (db == nullptr || db->Fail())
            return false;
        AuthUtil::RegistrationInput input;
        input.email = inputTbl.get_or("email", std::string());
        input.birthDate = inputTbl.get_or("birth_date", std::string());
        input.tosAccepted = inputTbl.get_or("tos_accepted", false);
        input.privacyAccepted = inputTbl.get_or("privacy_accepted", false);
        input.rulesAccepted = inputTbl.get_or("rules_accepted", false);
        return AuthUtil::RecordRegistrationMetadata(db, userId, mCore->GetRegistry(), input);
    });
    coreLib.set_function("NeedsLegalReacceptance", [this](int64_t userId) -> bool {
        EmuDb *db = mCore->GetEmuDbManager()->GetMasterDatabase();
        return AuthUtil::NeedsLegalReacceptance(db, mCore->GetRegistry(), userId);
    });
    coreLib.set_function("AcceptCurrentLegal", [this](int64_t userId) -> bool {
        EmuDb *db = mCore->GetEmuDbManager()->GetMasterDatabase();
        return AuthUtil::AcceptCurrentLegal(db, mCore->GetRegistry(), userId);
    });
    coreLib.set_function("IsValidEmail", [](const std::string &address) -> bool {
        return EmailSender::IsValidAddress(address);
    });
    coreLib.set_function("GetEmailStatus", [this](sol::this_state state) -> sol::table {
        sol::state_view lua(state);
        EmailSender *sender = mCore->GetEmailSender();
        sol::table status = lua.create_table();
        sol::table recent = lua.create_table();
        status["recent"] = recent;
        if (sender == nullptr)
            return status;
        EmailSender::Settings settings = sender->ReadSettings();
        status["enabled"] = settings.Enabled;
        status["ready"] = sender->IsReady();
        status["has_password"] = sender->HasPassword();
        for (const EmailSender::Record &r : sender->GetRecent())
            recent.add(lua.create_table_with("id", r.Id, "time", r.Time, "to", r.To, "subject", r.Subject,
                                             "done", r.Done, "ok", r.Ok, "error", r.Error));
        return status;
    });
    // An empty password removes it. Returns where it was kept, "keychain" or "registry", or nil and a reason.
    coreLib.set_function("SetEmailPassword", [this](const std::string &password) -> std::tuple<sol::optional<std::string>, std::string> {
        EmailSender *sender = mCore->GetEmailSender();
        if (sender == nullptr)
            return { sol::nullopt, "Email isn't available." };
        std::string where, error;
        if (!sender->SetPassword(password, &where, &error))
            return { sol::nullopt, error.empty() ? "Couldn't save the password." : error };
        return { where, "" };
    });
    coreLib.set_function("GetDeclaredStyle", [this](sol::this_state state, const std::string &qualifiedId) -> sol::object {
        sol::state_view lua(state);
        const auto colorTable = [&lua](const StyleColorMap &colors) {
            sol::table table = lua.create_table();
            for (const auto &[name, color] : colors) {
                table[name] = lua.create_table_with("R", static_cast<int>(color.R), "G", static_cast<int>(color.G),
                                                    "B", static_cast<int>(color.B), "A", static_cast<int>(color.A));
            }
            return table;
        };
        for (const DeclaredStyle &style : mCore->GetPluginManager()->GetDeclaredStyles()) {
            if (style.GetQualifiedId() != qualifiedId)
                continue;
            sol::table result = lua.create_table_with("Id", style.Id, "QualifiedId", style.GetQualifiedId(), "Title", style.Title,
                                                      "Owner", style.OwnerIdentifier, "Base", style.Base);
            result["Colors"] = colorTable(style.SharedColors);
            if (style.DarkColors)
                result["DarkColors"] = colorTable(*style.DarkColors);
            if (style.LightColors)
                result["LightColors"] = colorTable(*style.LightColors);
            sol::table web = lua.create_table();
            for (const auto &[target, url] : style.WebStylesheets)
                web[target] = url;
            result["Web"] = web;
            return result;
        }
        return sol::lua_nil;
    });
    coreLib.set_function("GetDeclaredStyles", [this](sol::this_state state) -> sol::table {
        sol::state_view lua(state);
        sol::table styles = lua.create_table();
        PluginManager *plugins = mCore->GetPluginManager();
        for (const DeclaredStyle &style : plugins->GetDeclaredStyles()) {
            Plugin *owner = plugins->GetPluginFromIdentifier(style.OwnerIdentifier);
            const std::string ownerTitle = owner != nullptr ? owner->GetProperties().Title : style.OwnerIdentifier;
            styles.add(lua.create_table_with("QualifiedId", style.GetQualifiedId(), "Title", style.Title,
                                             "Owner", style.OwnerIdentifier, "OwnerTitle", ownerTitle, "Base", style.Base));
        }
        return styles;
    });
    coreLib.set_function("GetPlugins", [this](sol::this_state state) -> sol::table {
        sol::state_view lua(state);
        sol::table result = lua.create_table();
        PluginManager *plugins = mCore->GetPluginManager();
        for (const Plugin::Properties &props : plugins->GetAllPluginProperties()) {
            sol::table authors = lua.create_table();
            for (const std::string &author : props.Authors)
                authors.add(author);
            // A plugin that was never enabled has no record, so nothing of it is pending yet: enabling
            // it accepts the whole list.
            const std::optional<std::vector<Permission>> accepted = plugins->GetAcceptedPermissions(props.Identifier);
            sol::table permissions = lua.create_table();
            bool hasPending = false;
            for (Permission perm : props.DeclaredPermissions) {
                const PermissionInfo &info = GetPermissionInfo(perm);
                const bool isAccepted = props.IsPrivileged || (accepted.has_value() && std::ranges::find(*accepted, perm) != accepted->end());
                const bool isPending = !props.IsPrivileged && accepted.has_value() && !isAccepted;
                hasPending = hasPending || isPending;
                permissions.add(lua.create_table_with("Name", info.Name, "Dangerous", info.Dangerous,
                    "Accepted", isAccepted, "Pending", isPending));
            }
            sol::table entry = lua.create_table_with("FileName", props.FileName, "Identifier", props.Identifier,
                "Title", props.Title, "Version", props.Version, "Description", props.Description,
                "Privileged", props.IsPrivileged, "Linked", props.IsLinked, "Mounted", plugins->IsPluginMounted(props.Identifier),
                "HasIcon", !props.IconData.empty());
            entry["Authors"] = authors;
            entry["Permissions"] = permissions;
            entry["HasPendingPermissions"] = hasPending;
            result.add(entry);
        }
        return result;
    });
    coreLib.set_function("GetPluginIcon", [this, bytesToString](const std::string &fileName) -> std::string {
        for (const Plugin::Properties &props : mCore->GetPluginManager()->GetAllPluginProperties()) {
            if (props.FileName == fileName)
                return bytesToString(props.IconData);
        }
        return "";
    });
    coreLib.set_function("AcceptPluginPermissions", [this](const std::string &fileName) -> bool {
        return mCore->GetPluginManager()->AcceptDeclaredPermissions(fileName);
    });
    // Takes effect on the next launch, like the desktop plugin list. Privileged plugins always load.
    coreLib.set_function("SetPluginSelected", [this](const std::string &fileName, bool selected) -> bool {
        PluginManager *plugins = mCore->GetPluginManager();
        for (const Plugin::Properties &props : plugins->GetPluginProperties()) {
            if (props.FileName == fileName) {
                plugins->SetPluginSelected(fileName, selected);
                return true;
            }
        }
        return false;
    });
    set("core", coreLib);

    sol::table langLib = create_table();
    static constexpr size_t MaxTranslateArgs = 16;
    static constexpr auto translators = []<size_t... N>(std::index_sequence<N...>) {
        using Translator = std::string (*)(const Language &, const std::string &, const std::string &, const std::vector<std::string> &);
        return std::array<Translator, sizeof...(N)> {
            [](const Language &language, const std::string &key, const std::string &fallback, const std::vector<std::string> &args) {
                return [&]<size_t... I>(std::index_sequence<I...>) {
                    return language.Translate(key, fallback, args[I]...);
                }(std::make_index_sequence<N>{});
            }...
        };
    }(std::make_index_sequence<MaxTranslateArgs + 1>{});
    langLib.set_function("Translate", [this](const std::string &key, sol::optional<std::string> fallback, sol::variadic_args va) -> std::string {
        Language* language = mCore->GetLanguage();
        if (language == nullptr)
            return fallback.value_or(key);
        std::vector<std::string> args;
        sol::function tostring = (*this)["tostring"];
        for (auto arg : va)
            args.push_back(tostring(arg.get<sol::object>()).get<std::string>());
        return translators[std::min(args.size(), MaxTranslateArgs)](*language, key, fallback.value_or(""), args);
    });
    langLib.set_function("Has", [this](const std::string &key) -> bool {
        Language* language = mCore->GetLanguage();
        return language != nullptr && language->Has(key);
    });
    langLib.set_function("GetCode", [this]() -> std::string {
        Language* language = mCore->GetLanguage();
        return language != nullptr ? language->GetCode() : NOOBWARRIOR_DEFAULT_LANGUAGE;
    });
    langLib.set_function("GetAvailableLanguages", [this](sol::this_state state) -> sol::table {
        sol::state_view lua(state);
        sol::table codes = lua.create_table();
        if (Language* language = mCore->GetLanguage())
            for (const std::string &code : language->GetAvailableLanguages())
                codes.add(code);
        return codes;
    });
    set("lang", langLib);

    sol::table urlLib = create_table();
    urlLib.set_function("GetProtocol", [this](const std::string &url) -> ProtocolType {
        return Url(url).GetProtocol();
    });
    urlLib.set_function("GetProtocolString", [this](const std::string &url) -> std::string {
        return Url(url).GetProtocolString();
    });
    urlLib.set_function("GetHostName", [this](const std::string &url) -> std::string {
        return Url(url).GetHostName();
    });
    urlLib.set_function("GetCwd", [this](const std::string &url) -> std::string {
        return Url(url).GetCwd();
    });
    urlLib.set_function("GetDirectory", [this](const std::string &url) -> std::string {
        return Url(url).GetDirectory();
    });
    urlLib.set_function("GetFileName", [this](const std::string &url) -> std::string {
        return Url(url).GetFileName();
    });
    urlLib.set_function("Resolve", [this](const std::string &url) -> std::string {
        return Url(url).Resolve();
    });
    urlLib.set_function("ResolveWithoutProtocol", [this](const std::string &url) -> std::string {
        return Url(url).ResolveWithoutProtocol();
    });
    urlLib.set_function("ResolveAsPath", [this](const std::string &url) -> std::string {
        return Url(url).ResolveAsPath();
    });
    urlLib.set_function("ResolveAsVfsPath", [this](const std::string &url) -> std::string {
        return Url(url).ResolveAsVfsPath();
    });
    // Resolves a URL (e.g. data://master-server@.../master.nwdb) to a real local path.
    // Useful for opening a plugin-owned SqlDb by path.
    urlLib.set_function("ResolveAsLocalPath", [this](const std::string &url) -> std::string {
        return Url(url).ResolveAsLocalPath(mCore).string();
    });
    // Returns the VFS backing a URL (works for plugin:// and data://), or nil.
    // The VFS returned covers the whole folder behind the protocol (all of user://, every plugin's
    // data://), so the check goes by protocol rather than by path.
    urlLib.set_function("GetVfs", [this](sol::this_state state, const std::string &url) -> VirtualFileSystem* {
        Url parsed(url);
        RequireUrlAccess(state, parsed, "url.GetVfs");
        return parsed.GetVfs(mCore);
    });
    // Resolves a (possibly relative or host-less) URL against the script that called into the
    // current plugin, like the nearest function on the Lua call stack that belongs to a
    // different plugin than the immediate caller. This lets infrastructure plugins like
    // http-base resolve URLs authored by the plugin that invoked them (e.g. a sitemap defined
    // in master-server's main.lua, using paths like "/src/index.lhp") against that plugin
    // rather than against http-base itself. Absolute URLs (those carrying a protocol) pass
    // through unchanged.
    // (This function was generated by claude, it looks fucking horrible. Why am i pushing this into master?)
    urlLib.set_function("ResolveFromCaller", [](sol::this_state state, const std::string &path) -> std::string {
        lua_State* L = state;

        auto scriptAtLevel = [L](int level, LuaScript** out) -> bool {
            lua_Debug ar;
#if defined(LUA_UTAG_LIMIT)
            if (lua_getinfo(L, level, "f", &ar) == 0)
                return false;
#else
            if (lua_getstack(L, level, &ar) == 0)
                return false;
            if (lua_getinfo(L, "f", &ar) == 0)
                return false; // pushes the function
#endif
            *out = nullptr;
            if (lua_isfunction(L, -1)) {
                lua_getfenv(L, -1); // pushes the function's environment (sol stores `script` here)
                if (lua_istable(L, -1)) {
                    sol::table env(L, -1);
                    *out = env["script"].get_or<LuaScript*>(nullptr);
                }
                lua_pop(L, 1); // env
            }
            lua_pop(L, 1); // function
            return true;
        };

        // Level 1 is the immediate Lua caller (the plugin doing the resolving, e.g. http-base).
        LuaScript* self = nullptr;
        scriptAtLevel(1, &self);
        std::string selfHost = self != nullptr ? self->GetUrl().GetHostName() : std::string();

        LuaScript* owner = self;
        for (int level = 2; ; level++) {
            LuaScript* candidate = nullptr;
            if (!scriptAtLevel(level, &candidate))
                break; // hit the bottom of the stack without finding a foreign caller
            if (candidate != nullptr && candidate->GetUrl().GetHostName() != selfHost) {
                owner = candidate;
                break;
            }
        }

        UrlContext ctx {};
        if (owner != nullptr) {
            Url ownerUrl = owner->GetUrl();
            ctx = {
                .Cwd = ownerUrl.GetDirectory(),
                .DefaultProtocolType = ownerUrl.GetProtocol(),
                .DefaultHostName = ownerUrl.GetHostName(),
            };
        }
        return Url(path, ctx).Resolve();
    });
    set("url", urlLib);

    sol::table osTbl = (*this)["os"];
    osTbl.set_function("Screenshot", [](sol::this_state state, sol::optional<sol::table> opts) -> sol::object {
        std::string filePath;
        if (opts)
            filePath = opts->get_or<std::string>("FilePath", "");
        std::optional<Screenshot> shot = CaptureScreen({ .Destintation = filePath });
        if (!shot.has_value() || shot->Pixels.empty())
            return sol::lua_nil;

        static constexpr unsigned char kPngSig[8] = { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A };
        if (shot->Pixels.size() >= sizeof(kPngSig) &&
            std::memcmp(shot->Pixels.data(), kPngSig, sizeof(kPngSig)) == 0) {
            return sol::make_object(state, std::string(shot->Pixels.begin(), shot->Pixels.end()));
        }

        if (shot->Width == 0 || shot->Height == 0 ||
            shot->Pixels.size() < shot->Width * shot->Height * 4) {
            return sol::lua_nil;
        }
        Render::Image img;
        img.Width = static_cast<int>(shot->Width);
        img.Height = static_cast<int>(shot->Height);
        img.Pixels.assign(shot->Pixels.begin(), shot->Pixels.begin() + static_cast<std::ptrdiff_t>(shot->Width * shot->Height * 4));
        std::vector<unsigned char> png = img.EncodePng();
        if (png.empty())
            return sol::lua_nil;
        return sol::make_object(state, std::string(png.begin(), png.end()));
    });

    // Model Context Protocol (MCP) server extensibility for plugins.
    {
        using json = nlohmann::json;

        struct TimeLimitGuard {
            LuaState *State;
            TimeLimitGuard(LuaState *s, std::chrono::milliseconds limit) : State(s) { State->SetTimeLimit(limit); }
            ~TimeLimitGuard() { State->ClearTimeLimit(); }
        };

        auto jsonToLua = std::make_shared<std::function<sol::object(lua_State *, const json &)>>();
        *jsonToLua = [jsonToLua](lua_State *L, const json &j) -> sol::object {
            sol::state_view lua(L);
            if (j.is_null())
                return sol::lua_nil;
            if (j.is_boolean())
                return sol::make_object(L, j.get<bool>());
            if (j.is_number_integer())
                return sol::make_object(L, static_cast<double>(j.get<int64_t>()));
            if (j.is_number_unsigned())
                return sol::make_object(L, static_cast<double>(j.get<uint64_t>()));
            if (j.is_number_float())
                return sol::make_object(L, j.get<double>());
            if (j.is_string())
                return sol::make_object(L, j.get<std::string>());
            if (j.is_array()) {
                sol::table tbl = lua.create_table();
                int idx = 1;
                for (const json &elem : j)
                    tbl[idx++] = (*jsonToLua)(L, elem);
                return tbl;
            }
            if (j.is_object()) {
                sol::table tbl = lua.create_table();
                for (const auto &[k, v] : j.items())
                    tbl[k] = (*jsonToLua)(L, v);
                return tbl;
            }
            return sol::lua_nil;
        };

        auto luaToJson = std::make_shared<std::function<json(const sol::object &, int)>>();
        *luaToJson = [luaToJson](const sol::object &obj, int depth) -> json {
            if (depth > 32)
                return nullptr;
            switch (obj.get_type()) {
            case sol::type::lua_nil:
            case sol::type::none:
                return nullptr;
            case sol::type::boolean:
                return obj.as<bool>();
            case sol::type::number: {
                double d = obj.as<double>();
                double whole = 0.0;
                if (std::modf(d, &whole) == 0.0 && std::abs(d) < 9007199254740992.0)
                    return static_cast<int64_t>(d);
                return d;
            }
            case sol::type::string:
                return obj.as<std::string>();
            case sol::type::table: {
                sol::table tbl = obj.as<sol::table>();
                size_t count = 0;
                size_t maxIntKey = 0;
                bool allContiguousArray = true;
                tbl.for_each([&](const sol::object &k, const sol::object &) {
                    ++count;
                    if (k.get_type() == sol::type::number) {
                        double d = k.as<double>();
                        double whole = 0.0;
                        if (std::modf(d, &whole) == 0.0 && d >= 1.0 && d <= 1e9) {
                            maxIntKey = std::max<size_t>(maxIntKey, static_cast<size_t>(d));
                            return;
                        }
                    }
                    allContiguousArray = false;
                });
                if (count > 0 && allContiguousArray && maxIntKey == count) {
                    json arr = json::array();
                    for (size_t i = 1; i <= count; ++i)
                        arr.push_back((*luaToJson)(tbl[i], depth + 1));
                    return arr;
                }
                json out = json::object();
                tbl.for_each([&](const sol::object &k, const sol::object &v) {
                    std::string key;
                    if (k.get_type() == sol::type::string)
                        key = k.as<std::string>();
                    else if (k.get_type() == sol::type::number)
                        key = std::to_string(k.as<int64_t>());
                    else
                        return;
                    out[std::move(key)] = (*luaToJson)(v, depth + 1);
                });
                return out;
            }
            default:
                return nullptr;
            }
        };

        auto parseImageEntry = [](const sol::table &imgTbl) -> std::optional<McpImageContent> {
            std::string mime = imgTbl.get_or<std::string>("MimeType", "image/png");
            if (sol::optional<std::string> raw = imgTbl["DataBytes"]; raw.has_value()) {
                std::string b64 = raw->empty()
                                      ? std::string()
                                      : base64_encode(reinterpret_cast<const unsigned char *>(raw->data()),
                                                      static_cast<unsigned int>(raw->size()));
                return McpImageContent { std::move(b64), std::move(mime) };
            }
            if (sol::optional<std::string> data = imgTbl["Data"]; data.has_value())
                return McpImageContent { std::move(*data), std::move(mime) };
            return std::nullopt;
        };

        auto luaObjToToolResult = [luaToJson, parseImageEntry](const sol::object &ret) -> McpToolResult {
            if (ret.get_type() == sol::type::lua_nil || ret.get_type() == sol::type::none)
                return McpToolResult::Ok("OK");
            if (ret.get_type() == sol::type::string)
                return McpToolResult::Ok(ret.as<std::string>());
            if (ret.get_type() == sol::type::table) {
                sol::table tbl = ret.as<sol::table>();
                const bool isStructuredResult =
                    tbl["Text"].valid() || tbl["IsError"].valid() || tbl["StructuredContent"].valid() ||
                    tbl["Images"].valid() || tbl["Image"].valid();
                if (isStructuredResult) {
                    McpToolResult out {};
                    out.IsError = tbl.get_or("IsError", false);
                    out.Text = tbl.get_or<std::string>("Text", "");
                    if (sol::object sc = tbl["StructuredContent"]; sc.valid() && sc.get_type() != sol::type::lua_nil)
                        out.StructuredContent = (*luaToJson)(sc, 0);
                    if (sol::optional<sol::table> singleImg = tbl["Image"]; singleImg.has_value()) {
                        if (auto img = parseImageEntry(*singleImg); img.has_value())
                            out.Images.push_back(std::move(*img));
                    }
                    if (sol::optional<sol::table> imgs = tbl["Images"]; imgs.has_value()) {
                        for (size_t i = 1; i <= imgs->size(); ++i) {
                            sol::object item = (*imgs)[i];
                            if (item.get_type() == sol::type::table) {
                                if (auto img = parseImageEntry(item.as<sol::table>()); img.has_value())
                                    out.Images.push_back(std::move(*img));
                            }
                        }
                    }
                    if (out.Text.empty() && out.Images.empty() && out.StructuredContent.has_value())
                        out.Text = out.StructuredContent->dump(2);
                    return out;
                }
                return McpToolResult::OkJson((*luaToJson)(ret, 0));
            }
            return McpToolResult::OkJson((*luaToJson)(ret, 0));
        };

        sol::table mcpLib = create_table();
        mcpLib.set_function("IsRunning", [this]() -> bool {
            McpServer *mcp = mCore->GetMcpServer();
            return mcp != nullptr && mcp->IsRunning();
        });
        mcpLib.set_function("GetToolCount", [this]() -> size_t {
            McpServer *mcp = mCore->GetMcpServer();
            return mcp != nullptr ? mcp->GetToolCount() : 0;
        });
        mcpLib.set_function("GetResourceCount", [this]() -> size_t {
            McpServer *mcp = mCore->GetMcpServer();
            return mcp != nullptr ? mcp->GetResourceCount() : 0;
        });
        mcpLib.set_function("HasTool", [this](const std::string &name) -> bool {
            McpServer *mcp = mCore->GetMcpServer();
            return mcp != nullptr && mcp->HasTool(name);
        });
        mcpLib.set_function("HasResource", [this](const std::string &uri) -> bool {
            McpServer *mcp = mCore->GetMcpServer();
            return mcp != nullptr && mcp->HasResource(uri);
        });
        mcpLib.set_function("RegisterTool", [this, jsonToLua, luaToJson, luaObjToToolResult](sol::this_state state, sol::table def) {
            McpServer *mcp = mCore->GetMcpServer();
            if (mcp == nullptr)
                luaL_error(state, "mcp.RegisterTool: MCP server is not initialized");

            std::string name = def.get_or<std::string>("Name", "");
            if (name.empty())
                luaL_error(state, "mcp.RegisterTool: 'Name' must be a non-empty string");

            sol::object handlerObj = def["Handler"];
            if (handlerObj.get_type() != sol::type::function)
                luaL_error(state, "mcp.RegisterTool: 'Handler' must be a function");

            const EnvOwner caller = GetEnvOwner(CallingLuaEnv(state));
            const void *owner = caller.Owner;
            const bool canOverwriteAny = caller.Host || (caller.Owner != nullptr && caller.Owner->IsPrivileged());
            if (mcp->HasTool(name) && !canOverwriteAny && mcp->GetToolOwner(name) != owner)
                luaL_error(state, "mcp.RegisterTool: cannot overwrite MCP tool '%s' owned by another component", name.c_str());

            McpToolDef toolDef;
            toolDef.Name = name;
            toolDef.Description = def.get_or<std::string>("Description", "");
            toolDef.Owner = owner;

            if (sol::object schemaObj = def["InputSchema"]; schemaObj.valid() && schemaObj.get_type() == sol::type::table) {
                json schema = (*luaToJson)(schemaObj, 0);
                if (schema.is_object())
                    toolDef.InputSchema = std::move(schema);
            }
            if (!toolDef.InputSchema.is_object())
                toolDef.InputSchema = json { { "type", "object" }, { "properties", json::object() } };

            if (sol::optional<sol::table> ann = def["Annotations"]; ann.has_value()) {
                toolDef.Annotations.ReadOnlyHint = ann->get_or("ReadOnlyHint", false);
                toolDef.Annotations.DestructiveHint = ann->get_or("DestructiveHint", false);
                toolDef.Annotations.IdempotentHint = ann->get_or("IdempotentHint", false);
                toolDef.Annotations.OpenWorldHint = ann->get_or("OpenWorldHint", false);
            }

            auto fn = std::make_shared<sol::protected_function>(handlerObj.as<sol::protected_function>());
            const bool isAsync = def.get_or("Async", false);
            if (isAsync) {
                toolDef.AsyncHandler = [this, fn, jsonToLua, luaObjToToolResult](const json &args, McpToolReplyFn reply) {
                    auto replyPtr = std::make_shared<McpToolReplyFn>(std::move(reply));
                    sol::state_view lua(lua_state());
                    sol::object luaArgs = (*jsonToLua)(lua_state(), args);
                    sol::object replyFn = sol::make_object(lua_state(),
                        [replyPtr, luaObjToToolResult](sol::object resultObj) {
                            (*replyPtr)(luaObjToToolResult(resultObj));
                        });
                    TimeLimitGuard guard(this, std::chrono::seconds(10));
                    sol::protected_function_result r = (*fn)(luaArgs, replyFn);
                    if (!r.valid()) {
                        sol::error err = r;
                        (*replyPtr)(McpToolResult::Error(err.what()));
                    }
                };
            } else {
                toolDef.Handler = [this, fn, jsonToLua, luaObjToToolResult](const json &args) -> McpToolResult {
                    sol::object luaArgs = (*jsonToLua)(lua_state(), args);
                    TimeLimitGuard guard(this, std::chrono::seconds(10));
                    sol::protected_function_result r = (*fn)(luaArgs);
                    if (!r.valid()) {
                        sol::error err = r;
                        return McpToolResult::Error(err.what());
                    }
                    if (r.return_count() == 0)
                        return McpToolResult::Ok("OK");
                    return luaObjToToolResult(r.get<sol::object>(0));
                };
            }

            mcp->RegisterTool(std::move(toolDef));
        });
        mcpLib.set_function("UnregisterTool", [this](sol::this_state state, const std::string &name) -> bool {
            McpServer *mcp = mCore->GetMcpServer();
            if (mcp == nullptr || !mcp->HasTool(name))
                return false;
            const EnvOwner caller = GetEnvOwner(CallingLuaEnv(state));
            const bool canRemoveAny = caller.Host || (caller.Owner != nullptr && caller.Owner->IsPrivileged());
            if (!canRemoveAny && mcp->GetToolOwner(name) != caller.Owner)
                luaL_error(state, "mcp.UnregisterTool: cannot unregister MCP tool '%s' owned by another component", name.c_str());
            mcp->UnregisterTool(name);
            return true;
        });
        mcpLib.set_function("RegisterResource", [this](sol::this_state state, sol::table def) {
            McpServer *mcp = mCore->GetMcpServer();
            if (mcp == nullptr)
                luaL_error(state, "mcp.RegisterResource: MCP server is not initialized");

            std::string uri = def.get_or<std::string>("Uri", "");
            if (uri.empty())
                luaL_error(state, "mcp.RegisterResource: 'Uri' must be a non-empty string");

            sol::object handlerObj = def["Handler"];
            if (handlerObj.get_type() != sol::type::function)
                luaL_error(state, "mcp.RegisterResource: 'Handler' must be a function");

            const EnvOwner caller = GetEnvOwner(CallingLuaEnv(state));
            const void *owner = caller.Owner;
            const bool canOverwriteAny = caller.Host || (caller.Owner != nullptr && caller.Owner->IsPrivileged());
            if (mcp->HasResource(uri) && !canOverwriteAny && mcp->GetResourceOwner(uri) != owner)
                luaL_error(state, "mcp.RegisterResource: cannot overwrite MCP resource '%s' owned by another component", uri.c_str());

            auto fn = std::make_shared<sol::protected_function>(handlerObj.as<sol::protected_function>());
            McpResourceDef resDef;
            resDef.Uri = uri;
            resDef.Name = def.get_or<std::string>("Name", uri);
            resDef.Description = def.get_or<std::string>("Description", "");
            resDef.MimeType = def.get_or<std::string>("MimeType", "application/json");
            resDef.Owner = owner;
            resDef.Handler = [this, fn]() -> std::optional<std::string> {
                TimeLimitGuard guard(this, std::chrono::seconds(10));
                sol::protected_function_result r = (*fn)();
                if (!r.valid()) {
                    sol::error err = r;
                    throw std::runtime_error(err.what());
                }
                if (r.return_count() == 0)
                    return std::nullopt;
                sol::object v = r.get<sol::object>(0);
                if (v.get_type() == sol::type::lua_nil || v.get_type() == sol::type::none)
                    return std::nullopt;
                if (v.get_type() == sol::type::string)
                    return v.as<std::string>();
                sol::protected_function stringify = (*this)["json"]["stringify"];
                auto enc = stringify(v);
                if (enc.valid() && enc.get_type() == sol::type::string)
                    return enc.get<std::string>();
                return std::nullopt;
            };
            mcp->RegisterResource(std::move(resDef));
        });
        mcpLib.set_function("UnregisterResource", [this](sol::this_state state, const std::string &uri) -> bool {
            McpServer *mcp = mCore->GetMcpServer();
            if (mcp == nullptr || !mcp->HasResource(uri))
                return false;
            const EnvOwner caller = GetEnvOwner(CallingLuaEnv(state));
            const bool canRemoveAny = caller.Host || (caller.Owner != nullptr && caller.Owner->IsPrivileged());
            if (!canRemoveAny && mcp->GetResourceOwner(uri) != caller.Owner)
                luaL_error(state, "mcp.UnregisterResource: cannot unregister MCP resource '%s' owned by another component", uri.c_str());
            mcp->UnregisterResource(uri);
            return true;
        });
        set("mcp", mcpLib);
    }

    set("loadstring", [this](sol::this_state state, const std::string &src, sol::optional<std::string> chunkName) -> std::tuple<sol::object, sol::object> {
        sol::load_result res = load(src, chunkName.value_or("=loadstring"), sol::load_mode::text);
        if (!res.valid()) {
            sol::error err = res;
            return { sol::lua_nil, sol::make_object(state, err.what()) };
        }
        sol::protected_function fn = res;
        sol::table callerEnv = CallingLuaEnv(state);
        if (callerEnv.valid())
            sol::environment(state, callerEnv).set_on(fn);
        return { fn, sol::lua_nil };
    });

    globals()["getfenv"] = sol::lua_nil;
    globals()["setfenv"] = sol::lua_nil;

    struct GatedApi {
        const char *Table;
        const char *Key;
        Permission Perm;
    };
    static constexpr GatedApi kGatedApis[] {
        { "core", "GetEmuDbManager", Permission::Database },
        { "core", "GetMasterDatabase", Permission::Database },
        { "reg", "SetKeyValue", Permission::Registry },
        { "reg", "SetKeyValueIfNotSet", Permission::Registry },
        { "reg", "SetKeyComment", Permission::Registry },
        { "reg", "Save", Permission::Registry },
        { "core", "GetAccount", Permission::Accounts },
        { "core", "CheckInviteKey", Permission::Accounts },
        { "core", "UseInviteKey", Permission::Accounts },
        { "core", "ValidateRegistration", Permission::Accounts },
        { "core", "RecordRegistrationMetadata", Permission::Accounts },
        { "core", "NeedsLegalReacceptance", Permission::Accounts },
        { "core", "AcceptCurrentLegal", Permission::Accounts },
        { "core", "MintShellTicket", Permission::Accounts },
        { "core", "SendEmail", Permission::Email },
        { "core", "SetEmailPassword", Permission::Email },
        { "core", "GetEmailStatus", Permission::Email },
        { "core", "GetUserDataDir", Permission::FileBrowser },
        { "core", "GetInstallDataDir", Permission::FileBrowser },
        { "core", "GetLogFiles", Permission::FileBrowser },
        { "core", "ReadLogFile", Permission::FileBrowser },
        { "core", "DeleteLogFile", Permission::FileBrowser },
        { "core", "ListFiles", Permission::FileBrowser },
        { "core", "StatFile", Permission::FileBrowser },
        { "core", "SearchFiles", Permission::FileBrowser },
        { "core", "MeasureFiles", Permission::FileBrowser },
        { "core", "CreateFolder", Permission::FileBrowser },
        { "core", "RenameFile", Permission::FileBrowser },
        { "core", "DeleteFiles", Permission::FileBrowser },
        { "core", "CopyFiles", Permission::FileBrowser },
        { "core", "MoveFiles", Permission::FileBrowser },
        { "core", "SaveFile", Permission::FileBrowser },
        { "core", "AppendFile", Permission::FileBrowser },
        { "core", "ReadFileHead", Permission::FileBrowser },
        { "core", "MoveFile", Permission::FileBrowser },
        { "core", "StripWorkshopDatabaseAsync", Permission::FileBrowser },
        { "core", "ReadArchiveFile", Permission::FileBrowser },
        { "core", "ZipFiles", Permission::FileBrowser },
        { "core", "GetPluginDataDir", Permission::AccessAllPluginDataUrl },
        { "core", "SetPluginSelected", Permission::ManagePlugins },
        { "core", "AcceptPluginPermissions", Permission::ManagePlugins },
        { "core", "LaunchUser", Permission::Engine },
        { "core", "RunConsoleCommand", Permission::NoobShell },
        { "core", "OpenShellSession", Permission::NoobShell },
        { "core", "GetTasks", Permission::NoobShell },
        { "core", "GetTask", Permission::NoobShell },
        { "core", "SaveTask", Permission::NoobShell },
        { "core", "DeleteTask", Permission::NoobShell },
        { "core", "RunTask", Permission::NoobShell },
        { "os", "Screenshot", Permission::ScreenRecord },
        { "mcp", "RegisterTool", Permission::Mcp },
        { "mcp", "UnregisterTool", Permission::Mcp },
        { "mcp", "RegisterResource", Permission::Mcp },
        { "mcp", "UnregisterResource", Permission::Mcp },
    };
    for (const GatedApi &gated : kGatedApis) {
        sol::object tbl = (*this)[gated.Table];
        if (tbl.get_type() != sol::type::table)
            continue;
        GateFunction(tbl.as<sol::table>(), gated.Key, gated.Perm, std::format("{}.{}", gated.Table, gated.Key));
    }
    mPluginGlobals = create_table();
    sol::table pluginGlobalsMeta = create_table();
    pluginGlobalsMeta["__index"] = globals();
    pluginGlobalsMeta["__metatable"] = false;
    mPluginGlobals[sol::metatable_key] = pluginGlobalsMeta;

    mCore->Out("Lua", "Initialized Lua");
    return 1;
}

bool LuaState::Opened() {
    return true;
}

lua_State* LuaState::Get() {
    return lua_state();
}

static bool sDeadlineActive = false;
static std::chrono::steady_clock::time_point sDeadline;

static void StopAtDeadline(lua_State *L, int gc) {
    if (gc >= 0 || !sDeadlineActive || std::chrono::steady_clock::now() < sDeadline)
        return;
    sDeadlineActive = false;
    luaL_errorL(L, "Stopped because it ran for too long");
}

void LuaState::SetTimeLimit(std::chrono::milliseconds limit) {
    sDeadline = std::chrono::steady_clock::now() + limit;
    sDeadlineActive = true;
    lua_callbacks(lua_state())->interrupt = StopAtDeadline;
}

void LuaState::ClearTimeLimit() {
    sDeadlineActive = false;
    lua_callbacks(lua_state())->interrupt = nullptr;
}

Lhp *LuaState::GetLhp() {
    return &mLhp;
}

// Only their addresses matter. Luau code cannot make a light userdata, so it cannot name the key or
// forge a tag.
static char sEnvOwnerKey;
static char sEnvHostTag;

void *LuaState::GetOwnEnvTag(const sol::table &env) {
    lua_State *L = env.lua_state();
    env.push();
    lua_pushlightuserdata(L, &sEnvOwnerKey);
    lua_rawget(L, -2);
    void *tag = lua_islightuserdata(L, -1) ? lua_touserdata(L, -1) : nullptr;
    lua_pop(L, 2);
    return tag;
}

void LuaState::SetOwnEnvTag(const sol::table &env, void *tag) {
    lua_State *L = env.lua_state();
    env.push();
    lua_pushlightuserdata(L, &sEnvOwnerKey);
    if (tag != nullptr)
        lua_pushlightuserdata(L, tag);
    else
        lua_pushnil(L);
    lua_rawset(L, -3);
    lua_pop(L, 1);
}

void LuaState::SetEnvOwner(const sol::table &env, Plugin *owner) {
    SetOwnEnvTag(env, owner);
}

void LuaState::SetEnvHost(const sol::table &env) {
    SetOwnEnvTag(env, &sEnvHostTag);
}

LuaState::EnvOwner LuaState::GetEnvOwner(const sol::table &env) {
    lua_State *L = env.lua_state();
    env.push();
    // sol::environment(..., fallback) chains through a metatable whose __index is the fallback table.
    for (int depth = 0; depth < 32 && lua_istable(L, -1); depth++) {
        lua_pushlightuserdata(L, &sEnvOwnerKey);
        lua_rawget(L, -2);
        if (lua_islightuserdata(L, -1)) {
            void *tag = lua_touserdata(L, -1);
            lua_pop(L, 2);
            if (tag == &sEnvHostTag)
                return { .Host = true };
            auto *plugin = static_cast<Plugin *>(tag);
            PluginManager *plugins = mCore->GetPluginManager();
            if (plugins != nullptr && plugins->HasMountedPlugin(plugin))
                return { .Owner = plugin };
            return {};
        }
        lua_pop(L, 1);
        if (lua_getmetatable(L, -1) == 0)
            break;
        lua_pushstring(L, "__index");
        lua_rawget(L, -2);
        lua_remove(L, -2);
        lua_remove(L, -2);
    }
    lua_pop(L, 1);
    return {};
}

// The environment of the nearest Luau function on the stack. sol::this_environment looks only at the
// immediate caller, which for pcall(core.X) or xpcall is a C function running in the global table.
static sol::table CallingLuaEnv(lua_State *L) {
    for (int level = 1; level < 64; level++) {
        lua_Debug ar {};
#if defined(LUA_UTAG_LIMIT)
        if (lua_getinfo(L, level, "sf", &ar) == 0)
            break;
#else
        if (lua_getstack(L, level, &ar) == 0 || lua_getinfo(L, "Sf", &ar) == 0)
            break;
#endif
        if (ar.what != nullptr && std::strcmp(ar.what, "C") == 0) {
            lua_pop(L, 1);
            continue;
        }
        lua_getfenv(L, -1);
        sol::table env;
        if (lua_istable(L, -1))
            env = sol::table(L, -1);
        lua_pop(L, 2);
        return env;
    }
    return sol::table();
}

Plugin *LuaState::GetResponsiblePlugin(lua_State *L) {
    Plugin *builtIn = nullptr;
    Plugin *user = nullptr;
    for (int level = 0; ; level++) {
        lua_Debug ar {};
#if defined(LUA_UTAG_LIMIT)
        if (lua_getinfo(L, level, "sf", &ar) == 0)
            break;
#else
        if (lua_getstack(L, level, &ar) == 0 || lua_getinfo(L, "Sf", &ar) == 0)
            break;
#endif
        if (ar.what == nullptr || std::strcmp(ar.what, "C") != 0) {
            lua_getfenv(L, -1);
            if (lua_istable(L, -1)) {
                if (Plugin *owner = GetEnvOwner(sol::table(L, -1)).Owner)
                    (owner->IsPrivileged() ? builtIn : user) = owner;
            }
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
    }
    return user != nullptr ? user : builtIn;
}

void LuaState::OnPluginRelease(lua_State *L, std::function<void()> cleanup) {
    if (Plugin *plugin = GetResponsiblePlugin(L))
        mPluginCleanups[plugin].push_back(std::move(cleanup));
}

uint64_t LuaState::AddPendingCallback(sol::protected_function callback) {
    const uint64_t id = mNextCallbackId++;
    Plugin *owner = GetResponsiblePlugin(callback.lua_state());
    mPendingCallbacks.emplace(id, PendingCallback { std::move(callback), owner });
    return id;
}

void LuaState::ReleasePlugin(Plugin *plugin) {
    // Newest first, so a server stops before the PreStop and PostStop listeners connected to it go.
    for (auto it = mPluginCleanups.find(plugin); it != mPluginCleanups.end(); it = mPluginCleanups.find(plugin)) {
        const std::vector<std::function<void()>> cleanups = std::move(it->second);
        mPluginCleanups.erase(it);
        for (auto cleanup = cleanups.rbegin(); cleanup != cleanups.rend(); ++cleanup)
            (*cleanup)();
    }
    // The entries stay, because the work behind some of them still has to finish.
    for (auto &[id, callback] : mPendingCallbacks) {
        if (callback.Owner == plugin)
            callback = {};
    }
}

void LuaState::DropModules(const std::string &pluginIdentifier) {
    std::erase_if(mCachedModules, [&](const auto &entry) {
        Url &url = entry.second->GetUrl();
        if (url.GetProtocol() != ProtocolType::Plugin || url.GetHostName() != pluginIdentifier)
            return false;
        entry.second->Detach();
        return true;
    });
}

void LuaState::RequirePermission(lua_State *L, const sol::table &env, Permission perm, std::string_view api) {
    const EnvOwner owner = env.valid() ? GetEnvOwner(env) : EnvOwner {};
    if (owner.Host)
        return;
    if (owner.Owner != nullptr && owner.Owner->HasGrantedPermission(perm))
        return;

    const std::string_view name = GetPermissionInfo(perm).Name;
    std::string reason;
    if (owner.Owner == nullptr)
        reason = std::format("it needs the {} permission, and the calling code belongs to no plugin", name);
    else if (owner.Owner->HasDeclaredPermission(perm))
        reason = std::format("it needs the {} permission, which {} asks for but the user has not accepted", name, owner.Owner->GetIdentifier());
    else
        reason = std::format("it needs the {} permission, which {} does not declare", name, owner.Owner->GetIdentifier());
    ReportDenied(L, owner, api, reason);
}

void LuaState::ReportDenied(lua_State *, const EnvOwner &owner, std::string_view api, const std::string &reason) {
    const std::string who = owner.Owner != nullptr ? owner.Owner->GetIdentifier() : std::string("<no plugin>");
    Registry *reg = mCore->GetRegistry();
    if (reg != nullptr && reg->GetKeyValue<bool>("plugins.enforce_permissions").value_or(true))
        throw std::runtime_error(std::format("{} was refused: {}", api, reason));
    if (mReportedPermissionMisses.insert(std::format("{}\n{}", who, api)).second)
        mCore->Out("Permissions", "[{}] {} would be refused: {}", who, api, reason);
}

// Settings that decide who can do what. A plugin holding Registry still cannot change them unless it
// is built in. Writing a parent such as "emu" would replace them too, so parents count as well.
static constexpr std::string_view kProtectedRegistryKeys[] {
    "plugins", "emu.auth", "emu.permissions", "emu.roles", "shell", "mcp",
    "email.smtp.password", "internet.store_logins_in_file",
};

static constexpr std::string_view kSecretRegistryKeys[] {
    "mcp.token", "email.smtp.password",
};

bool LuaState::IsProtectedRegistryKey(std::string_view key) {
    for (std::string_view prefix : kProtectedRegistryKeys) {
        if (key == prefix)
            return true;
        if (key.size() > prefix.size() && key.starts_with(prefix) && key[prefix.size()] == '.')
            return true;
        if (prefix.size() > key.size() && prefix.starts_with(key) && prefix[key.size()] == '.')
            return true;
    }
    return false;
}

bool LuaState::IsSecretRegistryKey(std::string_view key) {
    for (std::string_view secret : kSecretRegistryKeys) {
        if (key == secret)
            return true;
        if (key.size() > secret.size() && key.starts_with(secret) && key[secret.size()] == '.')
            return true;
    }
    return false;
}

void LuaState::RequireProtectedKey(lua_State *L, const std::string &key, std::string_view api) {
    if (!IsProtectedRegistryKey(key))
        return;
    const EnvOwner owner = GetEnvOwner(CallingLuaEnv(L));
    if (owner.Host || (owner.Owner != nullptr && owner.Owner->IsPrivileged()))
        return;
    ReportDenied(L, owner, std::format("{}(\"{}\")", api, key), "only built-in plugins can change this setting");
}

void LuaState::RequireSecretKeyRead(lua_State *L, const std::string &key, std::string_view api) {
    if (!IsSecretRegistryKey(key))
        return;
    const EnvOwner owner = GetEnvOwner(CallingLuaEnv(L));
    if (owner.Host || (owner.Owner != nullptr && owner.Owner->IsPrivileged()))
        return;
    ReportDenied(L, owner, std::format("{}(\"{}\")", api, key), "only built-in plugins can read this setting");
}

void LuaState::RequireUrlAccess(lua_State *L, const Url &url, std::string_view api) {
    const std::string label = std::format("{}({}://)", api, url.GetProtocolString());
    switch (url.GetProtocol()) {
    case ProtocolType::File:
        RequirePermission(L, CallingLuaEnv(L), Permission::AccessLocalFile, label);
        break;
    case ProtocolType::User:
    case ProtocolType::Install:
        RequirePermission(L, CallingLuaEnv(L), Permission::FileBrowser, label);
        break;
    case ProtocolType::Data:
        RequirePermission(L, CallingLuaEnv(L), Permission::AccessAllPluginDataUrl, label);
        break;
    case ProtocolType::Database:
        RequirePermission(L, CallingLuaEnv(L), Permission::Database, label);
        break;
    case ProtocolType::Plugin: {
        const sol::table env = CallingLuaEnv(L);
        const EnvOwner owner = env.valid() ? GetEnvOwner(env) : EnvOwner {};
        if (owner.Owner != nullptr && mCore->GetPluginManager()->GetPluginFromUrl(url) == owner.Owner)
            break;
        RequirePermission(L, env, Permission::AccessAllPluginUrl, label);
        break;
    }
    default:
        break;
    }
}

void LuaState::GateFunction(sol::table tbl, const std::string &key, Permission perm, const std::string &api) {
    sol::object original = tbl[key];
    if (original.get_type() == sol::type::lua_nil)
        return;
    if (original.get_type() != sol::type::function) {
        mCore->Out("Permissions", "Cannot gate {}: it is not a function", api);
        return;
    }
    sol::unsafe_function fn = original.as<sol::unsafe_function>();
    tbl[key] = [this, fn, perm, api](sol::this_state state, sol::variadic_args args) -> sol::variadic_results {
        RequirePermission(state, CallingLuaEnv(state), perm, api);
        sol::unsafe_function local(state, fn);
        sol::unsafe_function_result result = local(sol::as_args(args));
        sol::variadic_results out;
        for (int i = 0; i < result.return_count(); i++)
            out.push_back(result.get<sol::object>(i));
        return out;
    };
}

static int ReadOnlyUsertypeNewIndex(lua_State *L) {
    luaL_error(L, "attempt to modify a read-only usertype");
    return 0;
}

void LuaState::SealPluginGlobals() {
    lua_State *L = lua_state();
    if (mPluginGlobalsSealed)
        return;
    mPluginGlobalsSealed = true;
    // getfenv(2) inside a callback hands over the caller's environment, owner tag included.
    globals()["getfenv"] = sol::lua_nil;
    globals()["setfenv"] = sol::lua_nil;

    static constexpr const char *kLibraries[] {
        "string", "table", "math", "os", "coroutine", "utf8", "bit32", "buffer", "debug", "vector",
        "core", "reg", "url", "hash", "crypto", "lhp", "lang", "render", "mcp", "json", "serpent",
    };
    for (const char *name : kLibraries) {
        sol::object lib = globals()[name];
        if (lib.get_type() != sol::type::table)
            continue;
        lib.push(L);
        lua_setreadonly(L, -1, 1);
        lua_pop(L, 1);
    }

    // sol2 usertypes are empty proxy tables with a __newindex metatable, so lua_setreadonly alone
    // doesn't stop assignments to them; replace __newindex on their metatable as well.
    static constexpr const char *kUsertypes[] {
        "Script", "Plugin", "Signal", "SignalListener", "VirtualFileSystem", "OverlayFileSystem",
        "StdFileSystem", "ZipFileSystem", "SqlDb", "EmuDb", "EmuDbManager", "HttpServer", "StunTurnServer",
        "ServerEmulator", "CommandContext", "Console", "ShellSession", "NetClient",
    };
    for (const char *name : kUsertypes) {
        sol::object ut = globals()[name];
        if (ut.get_type() != sol::type::table && ut.get_type() != sol::type::userdata)
            continue;
        ut.push(L);
        if (lua_getmetatable(L, -1) != 0) {
            lua_pushstring(L, "__newindex");
            lua_pushcfunction(L, ReadOnlyUsertypeNewIndex, "ReadOnlyUsertypeNewIndex");
            lua_rawset(L, -3);
            lua_pushstring(L, "__metatable");
            lua_pushboolean(L, 0);
            lua_rawset(L, -3);
            lua_pop(L, 1);
        }
        if (ut.get_type() == sol::type::table)
            lua_setreadonly(L, -1, 1);
        lua_pop(L, 1);
    }

    // Plugins read every name that exists now from this read-only copy, and anything else from the
    // real globals. A plugin can still share state through _G.X, but assigning _G.core or _G.hash
    // only changes what code with no plugin sees.
    globals().for_each([&](const sol::object &key, const sol::object &value) {
        mPluginGlobals.raw_set(key, value);
    });
    mPluginGlobals.push(L);
    lua_setreadonly(L, -1, 1);
    lua_pop(L, 1);
}

sol::table LuaState::GetPluginGlobals() {
    return mPluginGlobals;
}

Core *LuaState::GetCore() {
    return mCore;
}

bool LuaState::IsScriptLoading(const std::string &resolvedUrl) {
    return mLoadingScripts.contains(resolvedUrl);
}

void LuaState::MarkScriptLoading(const std::string &resolvedUrl) {
    mLoadingScripts.insert(resolvedUrl);
}

void LuaState::UnmarkScriptLoading(const std::string &resolvedUrl) {
    mLoadingScripts.erase(resolvedUrl);
}

void LuaState::CacheModule(const std::string& resolvedUrl, std::unique_ptr<LuaScript> module) {
    mCachedModules[resolvedUrl] = std::move(module);
}

LuaScript* LuaState::RetrieveCachedModuleFromResolvedUrl(const std::string &resolvedUrl) const {
    if (!mCachedModules.contains(resolvedUrl))
        return nullptr;
    return mCachedModules.at(resolvedUrl).get();
}
