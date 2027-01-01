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
// File: NoobWarrior.cpp
// Started by: Hattozo
// Started on: 6/17/2025
// Description: I Don't know why this doesn't have a description but it has one now
// This implements the Core object for noobWarrior, the main portion of the library.
// You should be initializing it if you want to use noobWarrior in your program.
// See the library version in Macros.h
#include <cpr/cpr.h>

#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/PluginManager.h>
#include <NoobWarrior/FileSystem/VirtualFileSystem.h>
#include <NoobWarrior/Shell/WebShell.h>
#include <NoobWarrior/Mcp/McpServer.h>
#include <NoobWarrior/Chat/ChatHub.h>
#include <NoobWarrior/Net/TunnelRelayHub.h>
#include <NoobWarrior/TaskScheduler.h>
#include <NoobWarrior/Render/RenderService.h>
#include <NoobWarrior/Email/EmailSender.h>
#ifdef NOOBWARRIOR_SSH_SERVER
#include <NoobWarrior/Shell/SshServer.h>
#endif
#include <NoobWarrior/FileSystem/StdFileSystem.h>
#include <NoobWarrior/EmuDb/EmuDb.h>
#include <NoobWarrior/Url.h>
#include <NoobWarrior/Paths.h>

#include <event.h>
#include <event2/thread.h>
#include <filesystem>
#include <atomic>
#include <algorithm>
#include <cctype>
#include <sqlite3.h>

#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/rsa.h>
#include <openssl/x509v3.h>

#if defined(_WIN32)
#include <windows.h>
#include <winsock2.h>
#include <shlobj.h>
#endif

#if defined(__unix__) || defined(__APPLE__) || defined(__ANDROID__)
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

#include <utility>
#include <istream>
#include <thread>

using namespace NoobWarrior;

static std::mutex sCoreInstancesMutex;
static std::vector<Core*> sCoreInstances;
static std::atomic<Core*> sCoreSingleton { nullptr };

static std::filesystem::path ResolveSingletonLogPath() {
    Core *core = Core::GetSingleton();
    return core != nullptr ? core->GetLogPath() : std::filesystem::path {};
}

static void RegisterCoreInstance(Core *core) {
    std::lock_guard<std::mutex> lock(sCoreInstancesMutex);
    sCoreInstances.push_back(core);
    sCoreSingleton.store(sCoreInstances.front(), std::memory_order_release);
    gLog_ResolveLogPath = &ResolveSingletonLogPath;
}

static void UnregisterCoreInstance(Core *core) {
    std::lock_guard<std::mutex> lock(sCoreInstancesMutex);
    sCoreInstances.erase(std::remove(sCoreInstances.begin(), sCoreInstances.end(), core),
                         sCoreInstances.end());
    sCoreSingleton.store(sCoreInstances.empty() ? nullptr : sCoreInstances.front(),
                         std::memory_order_release);
}

Core::Core(Init init) :
    mInitResponse(Response::Failed),
    mInit(std::move(init)),
    mLuaState(nullptr),
    mLanguage(nullptr),
    mEmuDbManager(this),
    mServerEmulator(nullptr),
    mPluginManager(this)
{
    const std::filesystem::path logDirectory = GetUserDataDir() / NW_PATH_LOGS;
    std::filesystem::create_directories(logDirectory);
    mLogPath = logDirectory / (Date::GetCurrentTimeAsString(false) + ".log");

#if defined(_WIN32)
    // https://learn.microsoft.com/en-us/windows/win32/api/winsock/nf-winsock-wsastartup
    WORD wVersionRequested;
    WSADATA wsaData;
    int err;

    wVersionRequested = MAKEWORD(2, 2);

    err = WSAStartup(wVersionRequested, &wsaData);
    if (err != 0) {
        Out("Winsock", "WSAStartup failed with error: {}", err);
    }

    if (LOBYTE(wsaData.wVersion) != 2 || HIBYTE(wsaData.wVersion) != 2) {
        Out("Winsock", "Could not find a usable version of Winsock.dll");
        WSACleanup();
    }
#endif

#if OPENSSL_VERSION_NUMBER < 0x30000000L
    // These explicit init calls were removed in OpenSSL 3; initialization is now automatic
    SSL_library_init();
    ERR_load_crypto_strings();
    SSL_load_error_strings();
    OpenSSL_add_all_algorithms();
#endif

    Out("Core", std::format("noobWarrior is{}in portable mode", mInit.Portable ? " " : " not "));

    if (mInit.AutocreateStandardUserDataDirectories)
        CreateStandardUserDataDirectories();
    
#if defined(_WIN32)
    evthread_use_windows_threads();
#elif defined(__unix__) || defined(__APPLE__) || defined(__ANDROID__)
    evthread_use_pthreads();
#endif

    mEventBase = event_base_new();

    mLuaState = new LuaState(this);
    mLuaState->Open();

    mRegistry = new Registry(GetUserDataDir() / "registry.luau", mLuaState);
    mRbxKeychain = new RbxKeychain(mRegistry);
    mMasterKeychain = new MasterKeychain(mRegistry);
    mEmuKeychain = new EmuKeychain(mRegistry);
    RegistryReturnCode = mRegistry->Open();
    curl_global_init(CURL_GLOBAL_ALL);
    sqlite3_initialize();

    VirtualFileSystem::Response res1 = VirtualFileSystem::New(&mFileVfs, std::filesystem::current_path().root_path());
    VirtualFileSystem::Response res2 = VirtualFileSystem::New(&mInstallDataVfs, GetInstallDataDir());
    VirtualFileSystem::Response res3 = VirtualFileSystem::New(&mUserDataVfs, GetUserDataDir());
    VirtualFileSystem::Response res4 = VirtualFileSystem::New(&mPluginDataVfs, GetUserDataDir() / NW_PATH_PLUGINDATA);
    if (res1 != VirtualFileSystem::Response::Success ||
        res2 != VirtualFileSystem::Response::Success ||
        res3 != VirtualFileSystem::Response::Success ||
        res4 != VirtualFileSystem::Response::Success)
    {
        Out("Core", "One of the virtual file systems failed to initialize. Continuing...");
    }

    mLanguage = new Language(mLuaState, GetInstallDataDir() / "lang");
    mLanguage->Load(mRegistry->GetKeyValue<std::string>("language").value_or(NOOBWARRIOR_DEFAULT_LANGUAGE));

    // Manifests are parsed first so a plugin:// entry in databases.mounted can resolve, but plugin
    // databases mount after the user's so none can take index 0 from the master database.
    if (mInit.LoadPlugins)
        GetPluginManager()->MountPlugins();

    GetEmuDbManager()->MountDatabases();
    GetEmuDbManager()->MountMasterDbIfNotAlreadyMounted();

    if (mInit.LoadPlugins)
        GetPluginManager()->MountRequiredDatabases();

    mServerEmulator = new ServerEmulator(this);
    mLuaState->set("emu", mServerEmulator);
    mLuaState->set("emu_db_mgr", mEmuDbManager);

    if (mInit.EnableKeychain) {
        if (GetRegistry() != nullptr && GetRegistry()->GetKeyValue<bool>("internet.store_logins_in_file").value_or(false))
            for (Keychain *kc : std::initializer_list<Keychain *>{GetRbxKeychain(), GetMasterKeychain(), GetEmuKeychain()})
                kc->UseFile(GetUserDataDir() / "keychain" / (kc->GetName() + ".json"));
        GetRbxKeychain()->ReadFromKeychain();
        GetMasterKeychain()->ReadFromKeychain();
        GetEmuKeychain()->ReadFromKeychain();
    }

    if (mInit.AutocreateCert)
        AutocreateCert();

    // Before the plugins run, so their autorun scripts can already send email, render, or register MCP tools.
    mEmailSender = new EmailSender(this);
    // Likewise for rendering, and before any database writes a plugin makes, which can queue
    // automatic thumbnails.
    mRenderService = new Render::RenderService(this);
    mMcpServer = new McpServer(this);

    if (mInit.LoadPlugins)
        GetPluginManager()->ExecutePlugins();

    if (mInit.AutoStartServerEmulator &&
        (GetRegistry() == nullptr || GetRegistry()->GetKeyValue<bool>("emu.autostart").value_or(true)))
        StartServerEmulator();

    mWebShell = new WebShell(this);
    if (mInit.AutoStartServerEmulator && GetRegistry() != nullptr &&
        GetRegistry()->GetKeyValue<bool>("mcp.enabled").value_or(false)) {
        mMcpServer->SetToken(GetRegistry()->GetKeyValue<std::string>("mcp.token").value_or(""));
        mMcpServer->Start(GetRegistry()->GetKeyValue<std::string>("mcp.address").value_or("127.0.0.1"),
                          GetRegistry()->GetKeyValue<uint16_t>("mcp.port").value_or(9090));
    }
    mChatHub = new ChatHub(this);
    mTunnelRelayHub = new TunnelRelayHub(this);
    mTaskScheduler = new TaskScheduler(this);

#ifdef NOOBWARRIOR_SSH_SERVER
    mSshServer = new SshServer(this);
    // Follows the emulator's autostart flag, so a --no-shell script doesn't take the port either.
    if (mInit.AutoStartServerEmulator && GetRegistry() != nullptr &&
        GetRegistry()->GetKeyValue<bool>("shell.ssh.enabled").value_or(false))
        mSshServer->Start(GetRegistry()->GetKeyValue<std::string>("shell.ssh.address").value_or("0.0.0.0"),
                          GetRegistry()->GetKeyValue<uint16_t>("shell.ssh.port").value_or(2222));
#endif

    // Last, so startup tasks find everything running. Like the servers, it doesn't start for a
    // --no-shell script.
    if (mInit.AutoStartServerEmulator)
        mTaskScheduler->Start();

    mInitResponse = Response::Success;

    RegisterCoreInstance(this);
}

Core::~Core() {
    CancelWineUpdate();
    CancelEngineDownloads();
    UnregisterCoreInstance(this);
#if defined(_WIN32)
    for (const AndroidProcess &process : mAndroidProcesses)
        CloseHandle(process.Handle);
#endif

    // Emails still being sent can hold Luau callbacks.
    NOOBWARRIOR_FREE_PTR(mEmailSender)
    // Its worker may be mid-render on the databases' behalf.
    NOOBWARRIOR_FREE_PTR(mRenderService)
    // Their consoles hold commands that plugins registered, so they go before the plugins and Lua do.
    NOOBWARRIOR_FREE_PTR(mTaskScheduler)
    NOOBWARRIOR_FREE_PTR(mMcpServer)
    NOOBWARRIOR_FREE_PTR(mWebShell)
    NOOBWARRIOR_FREE_PTR(mChatHub)
    NOOBWARRIOR_FREE_PTR(mTunnelRelayHub)
#ifdef NOOBWARRIOR_SSH_SERVER
    NOOBWARRIOR_FREE_PTR(mSshServer)
#endif

    StopServerEmulator();
    NOOBWARRIOR_FREE_PTR(mServerEmulator)

    GetPluginManager()->UnmountPlugins();
    
    if (mInit.EnableKeychain) {
        AuthResponse res = GetRbxKeychain()->WriteToKeychain();
        if (res != AuthResponse::Success) {
            Out("Core", "GetRbxKeychain()->WriteToKeychain() failed", (int)res);
        }
        if (GetMasterKeychain()->WriteToKeychain() != AuthResponse::Success)
            Out("Core", "GetMasterKeychain()->WriteToKeychain() failed");
        if (GetEmuKeychain()->WriteToKeychain() != AuthResponse::Success)
            Out("Core", "GetEmuKeychain()->WriteToKeychain() failed");
    }

    // Stop any in-flight NetClient async requests before tearing down libcurl and Lua.
    if (mLuaState != nullptr)
        mLuaState->CancelAsync();

    GetEmuDbManager()->UnmountDatabases();
    sqlite3_shutdown();
    curl_global_cleanup();

    NOOBWARRIOR_FREE_PTR(mRbxKeychain)
    NOOBWARRIOR_FREE_PTR(mMasterKeychain)
    NOOBWARRIOR_FREE_PTR(mEmuKeychain)

    RegistryReturnCode = mRegistry->Close();
    NOOBWARRIOR_FREE_PTR(mRegistry)
    NOOBWARRIOR_FREE_PTR(mLanguage)

    // release any Lua refs held by signals owned directly by Core before the Lua state is torn down.
    // without this, ~LuaSignal runs during member destruction (after mLuaState is gone) and
    // sol::protected_function's destructor calls lua_unref on a dead state.
    mConsoleAddedSignal.DisconnectAll();

    NOOBWARRIOR_FREE_PTR(mLuaState)

    Out("Core", "Freeing event base");
    event_base_free(mEventBase);
#if defined(_WIN32)
    WSACleanup();
#endif
}

bool Core::Fail() {
    return mInitResponse != Response::Success;
}

Core *Core::GetSingleton() {
    return sCoreSingleton.load(std::memory_order_acquire);
}

std::filesystem::path Core::GetLogPath() {
    return mLogPath;
}

int Core::ProcessEvents(bool block) {
    return event_base_loop(mEventBase, block ? (EVLOOP_ONCE) : (EVLOOP_ONCE | EVLOOP_NONBLOCK));
}

event_base *Core::GetEventBase() {
    return mEventBase;
}

static void RunEventLoopTaskCb(evutil_socket_t, short, void *arg) {
    // WTf is this bro im crine
    auto *fn = static_cast<std::function<void()>*>(arg);
    (*fn)();
    delete fn;
}

void Core::RunOnEventLoop(std::function<void()> fn) {
    auto *heapFn = new std::function<void()>(std::move(fn));
    struct timeval tv { 0, 0 };
    if (event_base_once(mEventBase, -1, EV_TIMEOUT, RunEventLoopTaskCb, heapFn, &tv) != 0) {
        (*heapFn)();
        delete heapFn;
    }
}

LuaState *Core::GetLuaState() {
    return mLuaState;
}

Registry *Core::GetRegistry() {
    return mRegistry;
}

Language *Core::GetLanguage() {
    return mLanguage;
}

EmuDbManager *Core::GetEmuDbManager() {
    return &mEmuDbManager;
}

PluginManager *Core::GetPluginManager() {
    return &mPluginManager;
}

ServerEmulator *Core::GetServerEmulator() {
    return mServerEmulator;
}

SshServer *Core::GetSshServer() {
    return mSshServer;
}

WebShell *Core::GetWebShell() {
    return mWebShell;
}

McpServer *Core::GetMcpServer() {
    return mMcpServer;
}

ChatHub *Core::GetChatHub() {
    return mChatHub;
}

TunnelRelayHub *Core::GetTunnelRelayHub() {
    return mTunnelRelayHub;
}

TaskScheduler *Core::GetTaskScheduler() {
    return mTaskScheduler;
}

Render::RenderService *Core::GetRenderService() {
    return mRenderService;
}

EmailSender *Core::GetEmailSender() {
    return mEmailSender;
}

MasterKeychain *Core::GetMasterKeychain() {
    return mMasterKeychain;
}

EmuKeychain *Core::GetEmuKeychain() {
    return mEmuKeychain;
}

RbxKeychain *Core::GetRbxKeychain() {
    return mRbxKeychain;
}

const Init& Core::GetInit() {
    return mInit;
}

std::filesystem::path Core::GetInstallDataDir() const {
    if (!mInit.InstallDataDir.empty()) {
        std::filesystem::path path(mInit.InstallDataDir);
        std::filesystem::create_directories(path);
        return path;
    }

    assert(mInit.ArgCount > 0 && "You must pass in your argc to ArgCount in order to use GetInstallDataDir()");

    auto exePath = std::filesystem::path(mInit.ArgVec[0]);
    auto path = exePath.parent_path();
    if (!mInit.InstallDataRelativePath.empty()) {
        std::filesystem::create_directories(path / mInit.InstallDataRelativePath);
        path /= mInit.InstallDataRelativePath;
    }

#if defined(__APPLE__)
    // Are we part of an app bundle?
    if (path.filename().compare("MacOS") == 0)
        return std::filesystem::path(path / ".." / "Resources");
#endif
    return path;
}

std::filesystem::path Core::GetUserDataDir() {
    if (!mInit.UserDataDir.empty()) {
        std::filesystem::path path(mInit.UserDataDir);
        std::filesystem::create_directories(path);
        return path;
    }
    if (!mInit.Portable) {
#if defined(_WIN32)
        WCHAR *path;
        SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, NULL, &path);
        std::filesystem::path baseDir(path);
        std::filesystem::create_directory(baseDir / NOOBWARRIOR_USERDATA_DIRNAME);
        CoTaskMemFree(path);
        return baseDir / NOOBWARRIOR_USERDATA_DIRNAME;
#elif defined(__unix__) || defined(__APPLE__)
        std::filesystem::path home_path(getenv("HOME"));
        #if defined(__APPLE__)
            std::filesystem::path user_data_path(home_path / "Library" / "Application Support" / NOOBWARRIOR_USERDATA_DIRNAME);
        #else
            std::filesystem::path user_data_path(home_path / ".local" / "share" / NOOBWARRIOR_USERDATA_DIRNAME);
        #endif
        std::filesystem::create_directory(user_data_path);
        return user_data_path;
#endif
    }
    return GetInstallDataDir();
}

void Core::CreateStandardUserDataDirectories() {
#define NW_CREATE(path) std::filesystem::create_directories(GetUserDataDir() / path);
    NW_CREATE(NW_PATH_DATABASES)
    NW_CREATE(NW_PATH_PLUGINS)
    NW_CREATE(NW_PATH_PLUGINDATA)
    NW_CREATE(NW_PATH_ENGINES)
    NW_CREATE(NW_PATH_CACHE)
    NW_CREATE(NW_PATH_CACHE_DOWNLOADS)
    NW_CREATE(NW_PATH_CACHE_DOWNLOADS_ENGINES)
    NW_CREATE(NW_PATH_LOGS)
    NW_CREATE(NW_PATH_LOGS_HOOK)
    NW_CREATE(NW_PATH_SSL)
#if (defined(__unix__) || defined(__APPLE__)) && !defined(__ANDROID__)
    NW_CREATE(NW_PATH_WINE)
    NW_CREATE(NW_PATH_WINE_ROOT)
    NW_CREATE(NW_PATH_WINE_PREFIX)
#endif
#undef NW_CREATE
}

VirtualFileSystem* Core::GetFileVfs() {
    return mFileVfs;
}

VirtualFileSystem* Core::GetInstallDataVfs() {
    return mInstallDataVfs;
}

VirtualFileSystem* Core::GetUserDataVfs() {
    return mUserDataVfs;
}

VirtualFileSystem* Core::GetPluginDataVfs() {
    return mPluginDataVfs;
}

int Core::StartServerEmulator() {
    mServerEmulator->Start(mRegistry->GetKeyValue<uint16_t>("emu.http_port").value_or(8080));
    return mServerEmulator->StartSecure(mRegistry->GetKeyValue<uint16_t>("emu.https_port").value_or(53640));
}

int Core::StopServerEmulator() {
    mServerEmulator->Stop();
    return mServerEmulator->StopSecure();
}

void Core::RestartServerEmulator() {
    Out("Core", "Restarting server emulator!");
    /* Can't actually do a hard-reset by deleting it from memory and allocating
       a new one because that would ruin the state set by the Lua plugins */
    StopServerEmulator();
    // NOOBWARRIOR_FREE_PTR(mServerEmulator)
    // mServerEmulator = new ServerEmulator(this);
    // mLuaState->set("emu", mServerEmulator);
    StartServerEmulator();
}

bool Core::IsServerEmulatorRunning() {
    return mServerEmulator->IsRunning();
}

static std::string PercentEncodeQueryValue(const std::string &value) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : value) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += kHex[c >> 4];
            out += kHex[c & 0x0F];
        }
    }
    return out;
}

static std::string EngineDownloadUrl(const std::string &ip, uint16_t port, const Engine &engine) {
    std::string url = "https://" + ip + ":" + std::to_string(port) +
        "/emu/v1/engine-download?os=" + EngineOsAsQueryValue(engine.Os);
    if (engine.Os == EngineOs::Android)
        url += "&arch=" + PercentEncodeQueryValue(EngineArchitectureAsQueryValue(engine.Architecture));
    if (!engine.Hash.empty())
        url += "&hash=" + PercentEncodeQueryValue(engine.Hash);
    else if (!engine.Version.empty())
        url += "&version=" + PercentEncodeQueryValue(engine.Version);
    return url;
}

static std::vector<DownloadableEngineInfo> ParseEngineDownloadOffers(const nlohmann::json &obj,
                                                                     const char *legacyBoolKey) {
    std::vector<DownloadableEngineInfo> offers;
    if (obj.contains("EngineDownloads") && obj["EngineDownloads"].is_array()) {
        for (const auto &entry : obj["EngineDownloads"]) {
            if (!entry.is_object() || !entry.contains("Os") || !entry["Os"].is_string())
                continue;
            auto os = ParseEngineOsQueryValue(entry["Os"].get<std::string>());
            if (!os.has_value())
                continue;
            DownloadableEngineInfo info {};
            info.Os = *os;
            if (entry.contains("Arch") && entry["Arch"].is_string()) {
                info.Architecture = ParseEngineArchitectureQueryValue(entry["Arch"].get<std::string>());
                if (!info.Architecture.has_value())
                    continue;
            }
            offers.push_back(info);
        }
        return offers;
    }
    if (obj.value(legacyBoolKey, false))
        offers.push_back({EngineSide::Client, EngineOs::Windows, std::nullopt});
    return offers;
}

static std::optional<Engine> ResolveStrictInstalledClient(const std::vector<Engine> &installed,
                                                          const std::string &serverVersion) {
    Engine want {};
    want.Side = EngineSide::Client;
    want.Os = EngineOs::Windows;
    want.Version = serverVersion;
    if (auto win = PickDownloadableEngine(installed, want))
        return win;

    const int serverEra = ParseEraVersion(serverVersion);
    if (IsModernClientEra(serverEra) && IsAndroidRuntimeSupportedOnHost()) {
        want.Os = EngineOs::Android;
        if (auto android = PickDownloadableEngine(installed, want, GetAndroidRuntimeArchitecture()))
            return android;
    }
    return std::nullopt;
}

static std::optional<DownloadableEngineInfo> PickHostDownloadOffer(
    const std::string &serverVersion, const std::vector<DownloadableEngineInfo> &offers) {
    for (const auto &offer : offers) {
        if (offer.Os == EngineOs::Windows)
            return offer;
    }
    const int serverEra = ParseEraVersion(serverVersion);
    if (IsModernClientEra(serverEra) && IsAndroidRuntimeSupportedOnHost()) {
        const EngineArchitecture hostArch = GetAndroidRuntimeArchitecture();
        for (const auto &offer : offers) {
            if (offer.Os == EngineOs::Android &&
                (!offer.Architecture.has_value() || *offer.Architecture == hostArch)) {
                return DownloadableEngineInfo{EngineSide::Client, EngineOs::Android, hostArch};
            }
        }
    }
    return std::nullopt;
}

ServerEmulatorConnectFailReason Core::QueryGameServers(const std::string &ip, uint16_t port, const std::string &sessionToken,
                                                       std::vector<EngineStartParameters> &paramsList, bool &connectedToSelfOut) {
    {
        cpr::Response response = cpr::Get(
            cpr::Url{"https://" + ip + ":" + std::to_string(port) + "/emu/v1/running-game-servers"},
            cpr::Timeout{std::chrono::seconds(10)},
            cpr::VerifySsl{false}); // Because players will be logging into server emulators with self-signed certificates most of the time.

        if (response.error.code != cpr::ErrorCode::OK) {
            return ServerEmulatorConnectFailReason::TimedOut;
        }

        if (response.status_code == 404) {
            return ServerEmulatorConnectFailReason::EndpointNotFound;
        }

        std::string remoteEmulatorId;
        if (auto it = response.header.find(ServerEmulator::kIdentityHeader);
            it != response.header.end()) {
            remoteEmulatorId = it->second;
        }
        const bool connectedToSelf = mServerEmulator != nullptr &&
            !remoteEmulatorId.empty() &&
            remoteEmulatorId == mServerEmulator->GetInstanceId();
        if (connectedToSelf) {
            Out("ConnectToServerEmulator",
                "Recognized this emulator through {}:{}; using local request handling",
                ip, port);
        }

        connectedToSelfOut = connectedToSelf;
        nlohmann::json json;
        try {
            json = nlohmann::json::parse(response.text);
        } catch (nlohmann::json::exception &e) {
            return ServerEmulatorConnectFailReason::JsonFailed;
        }
        Out("ConnectToServerEmulator", "{}", json.dump());

        const std::vector<Engine> installed = GetInstalledEngines();
        const auto tunnelPort = ip == "127.0.0.1" && mServerEmulator
            ? mServerEmulator->GetActiveTunnelUdpPort(port) : std::nullopt;
        const bool remote = tunnelPort || (!IsLoopbackOrEmpty(ip) && !connectedToSelf);

        for (auto &obj : json.items()) {
            nlohmann::json gameServerArray = obj.value();
            if (!gameServerArray.contains("Port")) {
                Out("ConnectToServerEmulator", "WARNING! Port not found in JSON object from endpoint /emu/v1/running-game-servers. Skipping...");
                continue;
            }

            EngineStartParameters params {};

            if (gameServerArray.contains("Ip") && gameServerArray["Ip"].is_string()) {
                params.Ip = gameServerArray["Ip"].get<std::string>();
            } else {
                Out("ConnectToServerEmulator", "WARNING! Invalid IP address found in JSON object from endpoint /emu/v1/running-game-servers. Skipping...");
                continue;
            }

            try {
                params.Port = gameServerArray["Port"].get<uint16_t>();
            } catch (nlohmann::json::exception &e) {
                Out("ConnectToServerEmulator", "WARNING! Invalid port found in JSON object from endpoint /emu/v1/running-game-servers. Skipping...");
                continue;
            }

            if (gameServerArray.contains("EngineVersion") && gameServerArray["EngineVersion"].is_string()) {
                params.Engine.Version = gameServerArray["EngineVersion"].get<std::string>();
            } else {
                Out("ConnectToServerEmulator", "WARNING! Invalid engine version found in JSON object from endpoint /emu/v1/running-game-servers. Skipping...");
                continue;
            }

            if (gameServerArray.contains("EngineType") && gameServerArray["EngineType"].is_string()) {
                params.Engine.Type = gameServerArray["EngineType"].get<std::string>().compare("Roblox") == 0 ? EngineType::Roblox : EngineType::Roblox; // yea kind of useless
            } else {
                Out("ConnectToServerEmulator", "WARNING! Invalid engine type found in JSON object from endpoint /emu/v1/running-game-servers. Skipping...");
                continue;
            }
            
            if (gameServerArray.contains("PlaceId") && gameServerArray["PlaceId"].is_number_integer()) {
                params.PlaceId = gameServerArray["PlaceId"].get<int64_t>();
            }

            if (tunnelPort) {
                params.Ip = "127.0.0.1";
                params.Port = *tunnelPort;
            }
            params.Engine.Side = EngineSide::Client;
            params.Engine.Os = EngineOs::Windows;
            const std::vector<DownloadableEngineInfo> offers = ParseEngineDownloadOffers(gameServerArray, "EngineDownload");

            if (auto strict = ResolveStrictInstalledClient(installed, params.Engine.Version)) {
                strict->Side = EngineSide::Client;
                params.Engine = *strict;
            } else if (remote) {
                if (auto offer = PickHostDownloadOffer(params.Engine.Version, offers)) {
                    params.Engine.Source = EngineSource::Remote;
                    params.Engine.Os = offer->Os;
                    if (offer->Architecture.has_value())
                        params.Engine.Architecture = *offer->Architecture;
                    params.Engine.RemoteUrl = EngineDownloadUrl(ip, port, params.Engine);
                } else if (auto fallback = ResolveInstalledEngine(params.Engine)) {
                    fallback->Side = EngineSide::Client;
                    params.Engine = *fallback;
                } else {
                    params.Engine.Source = EngineSource::Remote;
                }
            } else if (auto fallback = ResolveInstalledEngine(params.Engine)) {
                fallback->Side = EngineSide::Client;
                params.Engine = *fallback;
            } else {
                params.Engine.Source = EngineSource::Remote;
            }

            if (!sessionToken.empty())
                params.SessionToken = sessionToken; // the account we logged in as (local launch ticket)
            if (remote) {
                params.RemoteEmulatorHost = ip;
                params.RemoteEmulatorPort = port;
                if (!sessionToken.empty())
                    params.RemoteEmulatorSessionToken = sessionToken; // forwarded to the host (remote auth)
            }
            paramsList.push_back(params);
        }

        return ServerEmulatorConnectFailReason::None;
    }
}

void Core::ConnectToServerEmulator(const std::string &ip, uint16_t port, std::function<void(ServerEmulatorConnectFailReason, std::vector<EngineStartParameters>)> callback, const std::string &sessionToken) {
    std::thread([=, this]() {
        std::vector<EngineStartParameters> paramsList;
        bool connectedToSelf = false;
        ServerEmulatorConnectFailReason reason = QueryGameServers(ip, port, sessionToken, paramsList, connectedToSelf);
        callback(reason, reason == ServerEmulatorConnectFailReason::None ? paramsList : std::vector<EngineStartParameters>{});
    }).detach();
}

void Core::PrepareJoin(const std::string &ip, uint16_t port, int64_t placeId, const std::string &sessionToken,
                       std::function<void(std::string, std::optional<EngineStartParameters>)> callback,
                       std::optional<uint16_t> serverPort) {
    std::thread([=, this]() {
        std::vector<EngineStartParameters> servers;
        bool connectedToSelf = false;
        switch (QueryGameServers(ip, port, sessionToken, servers, connectedToSelf)) {
        case ServerEmulatorConnectFailReason::None:
            break;
        case ServerEmulatorConnectFailReason::TimedOut:
            return callback(std::format("Couldn't reach the server at {}:{}.", ip, port), std::nullopt);
        case ServerEmulatorConnectFailReason::EndpointNotFound:
            return callback(std::format("{}:{} isn't a noobWarrior server emulator.", ip, port), std::nullopt);
        default:
            return callback(std::format("{}:{} sent a game server list that couldn't be read.", ip, port), std::nullopt);
        }

        if (serverPort.has_value())
            for (EngineStartParameters &server : servers)
                if (server.PlaceId == placeId && server.Port == serverPort)
                    return callback("", server);
        for (EngineStartParameters &server : servers)
            if (server.PlaceId == placeId)
                return callback("", server);

        // No server for the place yet. A Player that asks to join it makes the emulator start one if it
        // allows that, in the era the emulator chooses for the place, so ask it which.
        int era = 574;
        std::vector<DownloadableEngineInfo> offers;
        cpr::Response eraRes = cpr::Get(
            cpr::Url{"https://" + ip + ":" + std::to_string(port) + "/emu/v1/place-engine"},
            cpr::Parameters{{"placeId", std::to_string(placeId)}},
            cpr::Timeout{std::chrono::seconds(5)}, cpr::VerifySsl{false});
        if (eraRes.status_code == 200) {
            nlohmann::json j = nlohmann::json::parse(eraRes.text, nullptr, false);
            if (j.is_object()) {
                if (j.contains("Era") && j["Era"].is_number_integer())
                    era = j["Era"].get<int>();
                offers = ParseEngineDownloadOffers(j, "AllowEngineDownload");
            }
        }
        Engine want {};
        want.Side = EngineSide::Client;
        want.Os = EngineOs::Windows;
        want.Version = std::format("0.{}.0", era);
        const bool remote = (!IsLoopbackOrEmpty(ip) && !connectedToSelf) ||
            (ip == "127.0.0.1" && mServerEmulator && mServerEmulator->GetActiveTunnelUdpPort(port));
        std::optional<Engine> client = ResolveStrictInstalledClient(GetInstalledEngines(), want.Version);
        if (!client.has_value() && remote) {
            if (auto offer = PickHostDownloadOffer(want.Version, offers)) {
                want.Source = EngineSource::Remote;
                want.Os = offer->Os;
                if (offer->Architecture.has_value())
                    want.Architecture = *offer->Architecture;
                want.RemoteUrl = EngineDownloadUrl(ip, port, want);
            }
        }
        if (!client.has_value() && want.RemoteUrl.IsBlank()) {
            client = ResolveInstalledEngine(want);
            if (!client.has_value())
                return callback("No Roblox Player is installed to join with. Install one in Settings, under Installation.", std::nullopt);
        }
        EngineStartParameters params {};
        params.Engine = client.has_value() ? *client : want;
        params.Engine.Side = EngineSide::Client;
        params.Ip = ip;
        params.PlaceId = placeId;
        if (!sessionToken.empty())
            params.SessionToken = sessionToken;
        if (remote) {
            params.RemoteEmulatorHost = ip;
            params.RemoteEmulatorPort = port;
            if (!sessionToken.empty())
                params.RemoteEmulatorSessionToken = sessionToken;
        }
        callback("", params);
    }).detach();
}

std::optional<std::string> Core::RedeemLaunchTicket(const std::string &ip, uint16_t port, const std::string &ticket,
                                                    std::string *error) {
    cpr::Response response = cpr::Post(
        cpr::Url{"https://" + ip + ":" + std::to_string(port) + "/emu/v1/launch/redeem"},
        cpr::Header{{"Content-Type", "application/json"}},
        cpr::Body{nlohmann::json{{"Ticket", ticket}}.dump()},
        cpr::Timeout{std::chrono::seconds(10)},
        cpr::VerifySsl{false}); // emulators usually present self-signed certificates
    if (response.error.code != cpr::ErrorCode::OK) {
        if (error) *error = std::format("Couldn't reach the server at {}:{}.", ip, port);
        return std::nullopt;
    }
    nlohmann::json json = nlohmann::json::parse(response.text, nullptr, false);
    if (response.status_code != 200 || !json.is_object() || !json.contains("Token") || !json["Token"].is_string()) {
        if (error)
            *error = json.is_object() && json.contains("Error") && json["Error"].is_string()
                ? json["Error"].get<std::string>()
                : std::format("The server refused the join link (HTTP {}).", response.status_code);
        return std::nullopt;
    }
    return json["Token"].get<std::string>();
}

std::optional<std::string> Core::LoginToRemoteHost(const std::string &ip, uint16_t port,
                                                   const std::string &username, const std::string &password) {
    // Sign in the way the website does. The engine's /v1/login answers with a placeholder session whenever
    // the host has emu.auth.enabled off, even though its accounts still exist; older hosts lack /emu/v1/login.
    // Don't follow any redirect; we only want the Set-Cookie token to forward on join.
    auto post = [&](const char *path) {
        return cpr::Post(
            cpr::Url{"https://" + ip + ":" + std::to_string(port) + path},
            cpr::Payload{{"username", username}, {"password", password}, {"remember", "1"}},
            cpr::Redirect{false},
            cpr::Timeout{std::chrono::seconds(10)},
            cpr::VerifySsl{false}); // hosts typically present self-signed certs
    };
    cpr::Response response = post("/emu/v1/login");
    if (response.error.code == cpr::ErrorCode::OK && response.status_code == 404)
        response = post("/v1/login");

    if (response.error.code != cpr::ErrorCode::OK) {
        Out("LoginToRemoteHost", "Login to {}:{} failed: {}", ip, port, response.error.message);
        return std::nullopt;
    }
    if (response.status_code >= 400) {
        Out("LoginToRemoteHost", "Login to {}:{} rejected (HTTP {})", ip, port, static_cast<long>(response.status_code));
        return std::nullopt;
    }

    // cpr lower-cases header names in its case-insensitive map; Set-Cookie may appear once per cookie.
    auto range = response.header.equal_range("Set-Cookie");
    for (auto it = range.first; it != range.second; ++it) {
        std::string token = AuthUtil::ExtractCookieValue(it->second.c_str(), ".ROBLOSECURITY");
        // A host with auth off hands every app the same placeholder, which is no login at all.
        if (!token.empty() && token != "deleted" && token != "noobwarrior-local-session") {
            // Cache this master-auth login so a repeat connect to this host can skip the prompt.
            CacheRemoteHostLogin(ip, port, username, token);
            return token;
        }
    }
    Out("LoginToRemoteHost", "Login to {}:{} returned no .ROBLOSECURITY cookie", ip, port);
    return std::nullopt;
}

static std::string HostKey(const std::string &ip, uint16_t port) {
    return ip + ":" + std::to_string(port);
}

void Core::CacheRemoteHostLogin(const std::string &ip, uint16_t port, const std::string &username,
                                const std::string &token) {
    if (token.empty())
        return;
    // Keyed by host (ip:port) so one cached login is kept per emulator; the username is display-only.
    EmuKeychain *kc = GetEmuKeychain();
    Account acc {};
    acc.Id = -1;
    acc.Name = HostKey(ip, port);
    acc.DisplayName = username;
    acc.Token = token;
    acc.Url = HostKey(ip, port);
    kc->AddOrUpdateAccount(acc);
    if (mInit.EnableKeychain)
        kc->WriteToKeychain();
}

std::string Core::GetCachedRemoteHostToken(const std::string &ip, uint16_t port) {
    std::string key = HostKey(ip, port);
    for (Account &a : GetEmuKeychain()->GetAccounts())
        if (a.Name == key)
            return a.Token;
    return "";
}

void Core::ForgetRemoteHostLogin(const std::string &ip, uint16_t port) {
    std::string key = HostKey(ip, port);
    EmuKeychain *kc = GetEmuKeychain();
    std::vector<Account> &accounts = kc->GetAccounts();
    for (int i = 0; i < static_cast<int>(accounts.size()); i++) {
        if (accounts[i].Name == key) {
            kc->RemoveAccount(i);
            if (mInit.EnableKeychain)
                kc->WriteToKeychain();
            return;
        }
    }
}

bool Core::ValidateRemoteHostSession(const std::string &ip, uint16_t port, const std::string &token) {
    if (token.empty())
        return false;
    cpr::Response res = cpr::Get(
        cpr::Url{"https://" + ip + ":" + std::to_string(port) + "/emu/v1/session-check"},
        cpr::Header{{"Cookie", ".ROBLOSECURITY=" + token}},
        cpr::Timeout{std::chrono::milliseconds(5000)},
        cpr::VerifySsl{false});
    return res.error.code == cpr::ErrorCode::OK && res.status_code == 200;
}

static std::string StripTrailingSlash(std::string url) {
    while (!url.empty() && url.back() == '/')
        url.pop_back();
    return url;
}

bool Core::LoginToMaster(const std::string &masterUrl, const std::string &username, const std::string &password) {
    std::string base = StripTrailingSlash(masterUrl);
    if (base.empty())
        return false;

    cpr::Response login = cpr::Post(
        cpr::Url{base + "/v1/login"},
        cpr::Payload{{"username", username}, {"password", password}},
        cpr::Redirect{false},
        cpr::Timeout{std::chrono::seconds(10)},
        cpr::VerifySsl{false});
    if (login.error.code != cpr::ErrorCode::OK || login.status_code >= 400) {
        Out("LoginToMaster", "Login to {} failed (HTTP {})", base, static_cast<long>(login.status_code));
        return false;
    }

    std::string token;
    auto range = login.header.equal_range("Set-Cookie");
    for (auto it = range.first; it != range.second; ++it) {
        std::string t = AuthUtil::ExtractCookieValue(it->second.c_str(), ".ROBLOSECURITY");
        if (!t.empty() && t != "deleted") {
            token = t;
            break;
        }
    }
    if (token.empty()) {
        Out("LoginToMaster", "Login to {} returned no .ROBLOSECURITY cookie", base);
        return false;
    }

    // Resolve the online identity (username@domain, OnlineUserId) from the master's federation profile.
    cpr::Response profile = cpr::Get(
        cpr::Url{base + "/fed/v1/users/" + cpr::util::urlEncode(username)},
        cpr::Timeout{std::chrono::seconds(10)},
        cpr::VerifySsl{false});
    std::string identity, displayName;
    int64_t userId = 0;
    if (profile.error.code == cpr::ErrorCode::OK && profile.status_code < 400) {
        try {
            nlohmann::json p = nlohmann::json::parse(profile.text);
            identity = p.value("Identity", "");
            displayName = p.value("DisplayName", "");
            userId = p.value("UserId", static_cast<int64_t>(0));
        } catch (nlohmann::json::exception &) {}
    }
    if (identity.empty())
        identity = username; // fall back to the bare name if the master has no federation profile

    // store this in the master keychain and make it the active one
    MasterKeychain *kc = GetMasterKeychain();
    Account acc {};
    acc.Id = userId;
    acc.Name = identity;
    acc.DisplayName = displayName.empty() ? username : displayName;
    acc.Token = token;
    acc.Url = base;
    Account *stored = kc->AddOrUpdateAccount(acc);
    kc->SetActiveAccount(stored);
    if (mInit.EnableKeychain)
        kc->WriteToKeychain();
    Out("LoginToMaster", "Signed in as {} on {}", identity, base);
    return true;
}

bool Core::LoginToPrimary(const std::string &url, const std::string &username, const std::string &password,
                          std::string *error, std::string *primaryUrl) {
    auto fail = [error](std::string message) {
        if (error != nullptr)
            *error = std::move(message);
        return false;
    };
    const std::optional<ServerEmulator::EmulatorProbe> emulator = ServerEmulator::ProbeEmulator(url);
    if (!emulator) {
        if (!LoginToMaster(url, username, password))
            return fail("The primary server didn't accept that username and password, or it couldn't be reached.");
    } else if (!emulator->AuthEnabled) {
        return fail("The primary server doesn't use accounts, so there's nothing to sign in to. You'll play as your offline player.");
    } else if (emulator->TrustsMaster) {
        if (emulator->MasterUrl.empty())
            return fail("The primary server signs players in through a master server, but it doesn't say which one.");
        if (!LoginToMaster(emulator->MasterUrl, username, password))
            return fail("The primary server signs players in through " + emulator->MasterUrl
                + ", and that master server didn't accept that username and password.");
    } else if (!LoginToRemoteHost(ServerEmulator::UrlHost(url), emulator->HttpsPort, username, password)) {
        return fail("The primary server didn't accept that username and password.");
    }
    if (primaryUrl != nullptr)
        *primaryUrl = emulator && !emulator->TrustsMaster
            ? "https://" + ServerEmulator::UrlHost(url) + ":" + std::to_string(emulator->HttpsPort)
            : StripTrailingSlash(url);
    if (mServerEmulator != nullptr)
        mServerEmulator->RequestPrimaryRefresh();
    return true;
}

void Core::LogoutFromMaster() {
    MasterKeychain *kc = GetMasterKeychain();
    kc->SetActiveAccount(nullptr);
    if (mInit.EnableKeychain)
        kc->WriteToKeychain();
}

std::optional<std::string> Core::MintJoinVoucher(const std::string &masterUrl, const std::string &sessionToken,
                                                 const std::string &targetMasterUrl, std::string *outError) {
    auto fail = [&](const std::string &msg) -> std::optional<std::string> {
        if (outError) *outError = msg;
        Out("MintJoinVoucher", "{}", msg);
        return std::nullopt;
    };

    std::string base = StripTrailingSlash(masterUrl);
    if (base.empty())        return fail("You aren't signed in to a master server.");
    if (sessionToken.empty()) return fail("Your master session is empty; sign in again.");
    if (targetMasterUrl.empty()) return fail("This server didn't advertise a master URL (authMasterUrl).");

    cpr::Response res = cpr::Post(
        cpr::Url{base + "/v1/join/mint-voucher"},
        cpr::Header{{"Cookie", ".ROBLOSECURITY=" + sessionToken}},
        cpr::Payload{{"target_url", targetMasterUrl}},
        cpr::Timeout{std::chrono::seconds(10)},
        cpr::VerifySsl{false});
    if (res.error.code != cpr::ErrorCode::OK)
        return fail("Couldn't reach your master server " + base + ": " + res.error.message);
    if (res.status_code >= 400) {
        std::string serverMsg;
        try { serverMsg = nlohmann::json::parse(res.text).value("Error", ""); } catch (...) {}
        return fail("Master " + base + " refused (HTTP " + std::to_string(res.status_code) + ", target=" +
                    targetMasterUrl + ")" + (serverMsg.empty() ? "" : ": " + serverMsg));
    }

    std::string actionId, identity, body, signature;
    try {
        nlohmann::json j = nlohmann::json::parse(res.text);
        actionId = j.value("actionId", "");
        identity = j.value("identity", "");
        body = j.value("body", "");
        signature = j.value("signature", "");
    } catch (nlohmann::json::exception &) {
        return fail("Master returned an unreadable voucher response.");
    }
    if (actionId.empty() || identity.empty() || body.empty())
        return fail("Master returned an incomplete voucher.");
    if (signature.empty())
        return fail("Master returned an unsigned voucher (update your master server)");

    // fedvoucher.<b64url identity>.<actionId>.<b64url body>.<signature hex>
    return "fedvoucher." + AuthUtil::Base64UrlEncode(identity) + "." + actionId + "." +
           AuthUtil::Base64UrlEncode(body) + "." + signature;
}

std::string Core::GetWinePath(const std::filesystem::path &path) {
#if (defined(__unix__) || defined(__APPLE__)) && !defined(__ANDROID__)
    std::filesystem::path absPath = std::filesystem::absolute(path);
    std::string str = absPath.generic_string();
    std::replace(str.begin(), str.end(), '/', '\\');
    return "Z:" + str;
#endif
    return std::filesystem::absolute(path).string();
}

void Core::AutocreateCert() {
    std::filesystem::path certPath = GetUserDataDir() / NW_PATH_SSL / "cert.pem";
    std::filesystem::path keyPath = GetUserDataDir() / NW_PATH_SSL / "key.pem";

    bool needsRegen = true;
    if (std::filesystem::exists(certPath) && std::filesystem::exists(keyPath)) {
#if defined(_WIN32)
        FILE *existing = _wfopen(certPath.c_str(), L"rb");
#else
        FILE *existing = fopen(certPath.c_str(), "rb");
#endif
        if (existing) {
            if (X509 *cert = PEM_read_X509(existing, nullptr, nullptr, nullptr)) {
                needsRegen = X509_get_ext_by_NID(cert, NID_subject_alt_name, -1) < 0;
                X509_free(cert);
            }
            fclose(existing);
        }
    }
    if (!needsRegen) {
        Out("AutocreateCert", "Existing certificate has SANs, keeping it.");
        return;
    }

    EVP_PKEY *pkey = NULL;
    X509 *x509 = NULL;
    FILE *fcrt = NULL, *fkey = NULL;

    pkey = EVP_RSA_gen(2048);

    x509 = X509_new();
    X509_set_version(x509, 2);
    ASN1_INTEGER_set(X509_get_serialNumber(x509), 1);
    X509_gmtime_adj(X509_getm_notBefore(x509), 0);
    X509_gmtime_adj(X509_getm_notAfter(x509), 315576000L); // 10 years
    X509_set_pubkey(x509, pkey);

    X509_NAME *name = X509_NAME_new();
    X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, (unsigned char*)"localhost", -1, -1, 0);
    X509_set_subject_name(x509, name);
    X509_set_issuer_name(x509, name);
    X509_NAME_free(name);
    
    {
        X509V3_CTX ctx;
        X509V3_set_ctx_nodb(&ctx);
        X509V3_set_ctx(&ctx, x509, x509, nullptr, nullptr, 0);
        const char *san = "DNS:localhost,DNS:roblox.com,DNS:*.roblox.com,DNS:*.api.roblox.com,"
                          "DNS:rbxcdn.com,DNS:*.rbxcdn.com,DNS:robloxlabs.com,DNS:*.robloxlabs.com,"
                          "IP:127.0.0.1";
        if (X509_EXTENSION *ext = X509V3_EXT_conf_nid(nullptr, &ctx, NID_subject_alt_name, san)) {
            X509_add_ext(x509, ext, -1);
            X509_EXTENSION_free(ext);
        }
        if (X509_EXTENSION *bc = X509V3_EXT_conf_nid(nullptr, &ctx, NID_basic_constraints, "critical,CA:TRUE")) {
            X509_add_ext(x509, bc, -1);
            X509_EXTENSION_free(bc);
        }
    }

    X509_sign(x509, pkey, EVP_sha256());

#if defined(_WIN32)
    fcrt = _wfopen(certPath.c_str(), L"wb");
#else
    fcrt = fopen(certPath.c_str(), "wb");
#endif
    PEM_write_X509(fcrt, x509);
    fclose(fcrt);

#if defined(_WIN32)
    fkey = _wfopen(keyPath.c_str(), L"wb");
#else
    fkey = fopen(keyPath.c_str(), "wb");
#endif
    PEM_write_PrivateKey(fkey, pkey, NULL, NULL, 0, NULL, NULL);
    fclose(fkey);

    X509_free(x509);
    EVP_PKEY_free(pkey);
    Out("AutocreateCert", "Generated key.pem and cert.pem");
}

std::optional<std::filesystem::path> Core::GetWasmClientDir() {
    auto isValidWasmDir = [](const std::filesystem::path &dir) -> bool {
        std::error_code ec;
        return !dir.empty()
            && std::filesystem::is_directory(dir, ec) && !ec
            && std::filesystem::is_regular_file(dir / "WebClient.wasm", ec) && !ec
            && std::filesystem::is_regular_file(dir / "WasmPlayer.js", ec) && !ec
            && std::filesystem::is_regular_file(dir / "WebClient.js", ec) && !ec;
    };

    if (mRegistry != nullptr) {
        if (auto configured = mRegistry->GetKeyValue<std::string>("wasm.client_dir");
            configured.has_value() && !configured->empty()) {
            std::filesystem::path p(*configured);
            if (isValidWasmDir(p))
                return p;
        }
    }

    std::error_code ec;
    std::filesystem::path enginesDir = GetUserDataDir() / NW_PATH_ENGINES;
    if (!std::filesystem::is_directory(enginesDir, ec) || ec)
        return std::nullopt;

    std::optional<std::filesystem::path> newest;
    std::filesystem::file_time_type newestTime {};
    for (const auto &entry : std::filesystem::directory_iterator(enginesDir, ec)) {
        if (ec) break;
        if (!entry.is_directory(ec) || ec) continue;
        if (!isValidWasmDir(entry.path())) continue;
        auto mtime = entry.last_write_time(ec);
        if (!newest.has_value() || (!ec && mtime > newestTime)) {
            newest = entry.path();
            newestTime = mtime;
        }
    }
    return newest;
}

bool Core::EnsureWebTransportCert() {
    std::filesystem::path sslDir = GetUserDataDir() / NW_PATH_SSL;
    std::error_code ec;
    std::filesystem::create_directories(sslDir, ec);
    std::filesystem::path certPath = sslDir / "wt_cert.pem";
    std::filesystem::path keyPath = sslDir / "wt_key.pem";

    bool needsRegen = true;
    if (std::filesystem::exists(certPath) && std::filesystem::exists(keyPath)) {
#if defined(_WIN32)
        FILE *existing = _wfopen(certPath.c_str(), L"rb");
#else
        FILE *existing = fopen(certPath.c_str(), "rb");
#endif
        if (existing) {
            if (X509 *cert = PEM_read_X509(existing, nullptr, nullptr, nullptr)) {
                EVP_PKEY *pub = X509_get0_pubkey(cert);
                const bool isEc = pub != nullptr && EVP_PKEY_base_id(pub) == EVP_PKEY_EC;
                // Must be currently valid and have at least 2 days remaining, and <= 14 days total validity
                // (W3C WebTransport serverCertificateHashes rejects certs with validity > 14 days).
                time_t now = std::time(nullptr);
                time_t twoDaysFromNow = now + 2 * 24 * 3600;
                const bool notExpired = X509_cmp_time(X509_get0_notBefore(cert), &now) <= 0
                                     && X509_cmp_time(X509_get0_notAfter(cert), &twoDaysFromNow) > 0;
                int days = 0, secs = 0;
                const bool within14Days = ASN1_TIME_diff(&days, &secs, X509_get0_notBefore(cert), X509_get0_notAfter(cert)) != 0
                                       && (static_cast<int64_t>(days) * 86400 + secs) <= 14 * 86400;
                if (isEc && notExpired && within14Days)
                    needsRegen = false;
                X509_free(cert);
            }
            fclose(existing);
        }
    }
    if (!needsRegen)
        return true;

    EVP_PKEY *pkey = EVP_EC_gen("P-256");
    if (!pkey) {
        Out("WebTransportCert", "Failed to generate ECDSA P-256 key");
        return false;
    }

    X509 *x509 = X509_new();
    X509_set_version(x509, 2);
    ASN1_INTEGER_set(X509_get_serialNumber(x509), static_cast<long>(std::time(nullptr) & 0x7FFFFFFF));
    X509_gmtime_adj(X509_getm_notBefore(x509), -300L);
    X509_gmtime_adj(X509_getm_notAfter(x509), 10 * 24 * 3600L); // 10 days (browser WebTransport max is 14 days)
    X509_set_pubkey(x509, pkey);

    X509_NAME *name = X509_NAME_new();
    X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, (unsigned char*)"localhost", -1, -1, 0);
    X509_set_subject_name(x509, name);
    X509_set_issuer_name(x509, name);
    X509_NAME_free(name);

    {
        X509V3_CTX ctx;
        X509V3_set_ctx_nodb(&ctx);
        X509V3_set_ctx(&ctx, x509, x509, nullptr, nullptr, 0);
        const char *san = "DNS:localhost,IP:127.0.0.1";
        if (X509_EXTENSION *ext = X509V3_EXT_conf_nid(nullptr, &ctx, NID_subject_alt_name, san)) {
            X509_add_ext(x509, ext, -1);
            X509_EXTENSION_free(ext);
        }
    }

    if (!X509_sign(x509, pkey, EVP_sha256())) {
        X509_free(x509);
        EVP_PKEY_free(pkey);
        Out("WebTransportCert", "Failed to sign ECDSA WebTransport certificate");
        return false;
    }

#if defined(_WIN32)
    FILE *fcrt = _wfopen(certPath.c_str(), L"wb");
    FILE *fkey = _wfopen(keyPath.c_str(), L"wb");
#else
    FILE *fcrt = fopen(certPath.c_str(), "wb");
    FILE *fkey = fopen(keyPath.c_str(), "wb");
#endif
    bool ok = false;
    if (fcrt && fkey) {
        ok = PEM_write_X509(fcrt, x509) == 1
          && PEM_write_PrivateKey(fkey, pkey, nullptr, nullptr, 0, nullptr, nullptr) == 1;
    }
    if (fcrt) fclose(fcrt);
    if (fkey) fclose(fkey);

    X509_free(x509);
    EVP_PKEY_free(pkey);
    if (ok)
        Out("WebTransportCert", "Generated short-lived ECDSA P-256 WebTransport cert (wt_cert.pem / wt_key.pem)");
    return ok;
}

std::string Core::GetWebTransportCertPem() {
    if (!EnsureWebTransportCert())
        return {};
    std::filesystem::path certPath = GetUserDataDir() / NW_PATH_SSL / "wt_cert.pem";
    std::filesystem::path keyPath = GetUserDataDir() / NW_PATH_SSL / "wt_key.pem";
    std::ifstream fc(certPath, std::ios::binary);
    std::ifstream fk(keyPath, std::ios::binary);
    if (!fc.is_open() || !fk.is_open())
        return {};
    std::string certStr((std::istreambuf_iterator<char>(fc)), std::istreambuf_iterator<char>());
    std::string keyStr((std::istreambuf_iterator<char>(fk)), std::istreambuf_iterator<char>());
    if (!certStr.empty() && certStr.back() != '\n')
        certStr.push_back('\n');
    return certStr + keyStr;
}

std::string Core::GetWebTransportCertHashBase64() {
    if (!EnsureWebTransportCert())
        return {};
    std::filesystem::path certPath = GetUserDataDir() / NW_PATH_SSL / "wt_cert.pem";
#if defined(_WIN32)
    FILE *f = _wfopen(certPath.c_str(), L"rb");
#else
    FILE *f = fopen(certPath.c_str(), "rb");
#endif
    if (!f)
        return {};
    X509 *cert = PEM_read_X509(f, nullptr, nullptr, nullptr);
    fclose(f);
    if (!cert)
        return {};

    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digestLen = 0;
    const int ok = X509_digest(cert, EVP_sha256(), digest, &digestLen);
    X509_free(cert);
    if (ok != 1 || digestLen != 32)
        return {};

    // Base64 encode 32 bytes -> 44 chars + NUL
    unsigned char b64[64] = {};
    int outLen = EVP_EncodeBlock(b64, digest, static_cast<int>(digestLen));
    return std::string(reinterpret_cast<char*>(b64), static_cast<size_t>(outLen));
}

Backup::Process* Core::CreateBackupProcess(const Backup::ProcessOptions options) {
    return new Backup::Process(this, options);
}

LuaSignal* Core::GetConsoleAddedSignal() {
    return &mConsoleAddedSignal;
}

std::string NoobWarrior::WideCharToUTF8(wchar_t* wc) {
#if defined(_WIN32)
    std::vector<char> buf;
    while (*wc != '\0') {
        int utf8_len = WideCharToMultiByte(CP_UTF8, 0, wc, 1, NULL, 0, NULL, NULL);
        if (utf8_len == 0) {
            wc++;
            continue;
        }
        std::vector<char> utf8_buffer(utf8_len);
        WideCharToMultiByte(CP_UTF8, 0, wc, 1, utf8_buffer.data(), utf8_len, NULL, NULL);
        buf.insert(buf.end(), utf8_buffer.begin(), utf8_buffer.end());
        wc++;
    }
    return std::string(buf.begin(), buf.end());
#else
    return "";
#endif
}

bool NoobWarrior::IsLoopbackOrEmpty(const std::string &ip) {
    return ip.empty()
        || ip == "localhost"
        || ip == "::1"
        || ip == "::ffff:127.0.0.1"
        || ip.rfind("127.", 0) == 0;
}
