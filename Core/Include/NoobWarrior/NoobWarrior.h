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
// File: NoobWarrior.h
// Started by: Hattozo
// Started on: 12/15/2024
// Description: Core of the library
#pragma once
#include "Macros.h"
#include "Log.h"
#include "Paths.h"
#include "Lua/LuaState.h"
#include "EmuDb/EmuDb.h"
#include "Registry.h"
#include "Language.h"
#include "NoobWarrior/Keychain/RbxKeychain.h"
#include "PluginManager.h"
#include "EmuDb/EmuDb.h"
#include "RccServiceManager.h"
#include "Engine.h"
#include "HttpServer/Emulator/ServerEmulator.h"
#include "Roblox/FileFormat/RobloxFile.h"
#include "Roblox/FileFormat/BinaryFormat/BinaryRobloxFile.h"
#include "Roblox/Api/Asset.h"
#include "Roblox/DataType/Color3.h"
#include "Roblox/DataType/BrickColor.h"
#include "Engine.h"
#include "Keychain/MasterKeychain.h"
#include "Keychain/EmuKeychain.h"
#include "Keychain/RbxKeychain.h"
#include "Url.h"
#include "FileSystem/VirtualFileSystem.h"
#include "Backup.h"
#include "Console/Console.h"
#include "Console/Command/Command.h"
#include "Lua/LuaSignal.h"

#include <event.h>
#include <lua.h>
#include <curl/curl.h>

#include <string_view>

#include <atomic>
#include <functional>
#include <thread>
#include <vector>
#include <map>
#include <ctime>
#include <memory>
#include <mutex>

namespace NoobWarrior {
class SshServer;
class WebShell;
class McpServer;
class ChatHub;
class TunnelRelayHub;
class TaskScheduler;
namespace Render { class RenderService; }
class EmailSender;
struct Init {
    int         ArgCount        {};
    char**      ArgVec          {};
    bool        AutocreateStandardUserDataDirectories { true };
    bool        Portable                              { true };
    bool        EnableKeychain                        { true };
    bool        AutocreateCert                        { true };
    bool        LoadPlugins                           { true };
    bool        AutoStartServerEmulator               { true };
    /* noobWarrior will try to find its installation files in this directory name, relative to the executable location
       If you are not using noobWarrior as a simple library, you should probably just set this to an empty string
       so that it uses the root directory of the executable. */
    std::string InstallDataRelativePath               { "noobwarrior" };
    /* Absolute path to the user-data directory. If non-empty, GetUserDataDir() returns this verbatim
       instead of deriving a path from the OS. Required on platforms where argv[0] isn't meaningful
       and there's no $HOME (e.g. Android, where Java must hand us the app's filesDir). */
    std::string UserDataDir                           {};
    /* Absolute path to the install-data directory. If non-empty, GetInstallDataDir() returns this
       verbatim and skips the argv[0] derivation. Required on platforms with no argv[0] (Android). */
    std::string InstallDataDir                        {};
};

enum class AssetFileNameStyle {
    Raw, // File name is retrieved from the server that is hosting the file. In this case you will get a MD5 hash, since that is how Roblox indexes files.
    AssetId,
    AssetName
};

enum AssetFlags {
    DA_PRESERVE_AUTHORS = 1 << 0, // Sets the Authors metadata to be the name of the Asset's creator
    DA_PRESERVE_DATECREATED = 1 << 1, // Sets the Date Created metadata to be the Asset's time of creation.
    DA_PRESERVE_DATEMODIFIED = 1 << 2, // Sets the Date Modified metadata to be the time the Asset was last updated.
    DA_FIND_ASSET_IDS_IN_MODEL = 1 << 3, // If the Asset is a Model or a Place, it parses the file and checks for any asset URLs/IDs located within scripts and any properties.
    DA_DISABLE_TEMP_DIR = 1 << 4 // Prevents noobWarrior from temporarily storing the downloaded assets in a temp directory, instead it will just always store them in the output directory from the get-go.
};

struct DownloadAssetArgs {
    int                     Flags {};
    AssetFileNameStyle      FileNameStyle {};
    std::ostream*           OutStream {};
    std::string             OutDir {};
    std::vector<int64_t>    Id {};
    std::vector<uint64_t>   Version {};
};

struct BackupArgs {
    int                                         Flags {};
    AssetFileNameStyle                          FileNameStyle {};
    std::ostream*                               OutStream {};
    std::vector<std::pair<int64_t, int64_t>>    IdAndVersion {};
};

enum class ServerEmulatorConnectFailReason {
    None,
    Unknown,
    TimedOut,
    EndpointNotFound,
    JsonFailed
};

// A game server whose place is being prepared on a worker thread (Core::PrepareServerPlaceAsync).
struct PreparingServerPlace {
    int64_t PlaceId {0};
    time_t StartedAt {0};
    // Started by a player joining or teleporting, rather than from this app.
    bool Remote {false};
};

// An engine process noobWarrior started that is still running.
struct ChildProcess {
    int Pid {0};
    std::string Name;
};

std::string WideCharToUTF8(wchar_t* wc);
bool IsLoopbackOrEmpty(const std::string &ip);
int ParseEraVersion(const std::string &version);
class Core {
public:
    enum class Response {
        Failed,
        Success,
        RegistryFailed
    };

    Core(Init init = {});
    ~Core();

    bool Fail();
    static Core *GetSingleton();

    std::filesystem::path GetLogPath();

    template <typename... Args>
    void OutEx(std::ostream *stream, std::string_view category, std::string_view fmt, Args...args) {
        NoobWarrior::OutTo(stream, GetLogPath(), category, fmt, std::forward<Args>(args)...);
    }

    template <typename... Args>
    void Out(std::string_view category, std::string_view fmt, Args...args) {
        OutEx(&std::cerr, category, fmt, std::forward<Args>(args)...);
    }


    /**
     * @brief Must be called in order to poll async I/O events, like for HTTP requests.
     * The HTTP server will not work without this.
     */
    int ProcessEvents(bool block = false);

    RegistryResponse RegistryReturnCode;

    event_base *GetEventBase();

    /**
     * @brief Schedules fn to run on the event-loop thread (the thread that calls ProcessEvents).
     * Safe to call from any thread. Used by background workers to hand results back to the
     * thread that owns libevent/SQLite state (e.g. to send an HTTP reply after an off-thread fetch).
     */
    void RunOnEventLoop(std::function<void()> fn);

    LuaState *GetLuaState();
    Registry *GetRegistry();
    Language *GetLanguage();
    EmuDbManager *GetEmuDbManager();
    PluginManager *GetPluginManager();

    ServerEmulator *GetServerEmulator();
    // Players, Studios, RCCServices and Android runtimes started from this machine that still run.
    std::vector<ChildProcess> GetRunningChildProcesses();
    // Ends one of them; false if pid is not one of them or would not end.
    bool EndChildProcess(int pid);
    // Ends a process running under Wine by its Wine pid, without waiting. False where there is no Wine.
    bool EndWineProcess(int pid);
    // Where a headless RCCService's prepared place is kept; /emu/v1/rcc-place serves it.
    std::filesystem::path GetRccServerPlacePath(int64_t placeId);
    // nullptr in builds without SSH, like Android's.
    SshServer *GetSshServer();
    WebShell *GetWebShell();
    McpServer *GetMcpServer();
    ChatHub *GetChatHub();
    TunnelRelayHub *GetTunnelRelayHub();
    TaskScheduler *GetTaskScheduler();
    Render::RenderService *GetRenderService();
    EmailSender *GetEmailSender();

    MasterKeychain* GetMasterKeychain();
    EmuKeychain* GetEmuKeychain();
    RbxKeychain* GetRbxKeychain();

    const Init& GetInit();

    std::filesystem::path GetInstallDataDir() const;

    /**
     * @brief Warning: Any call to this function will automatically create a directory if it does not exist.
     */
    std::filesystem::path GetUserDataDir();

    void CreateStandardUserDataDirectories();

    VirtualFileSystem* GetFileVfs();
    VirtualFileSystem* GetInstallDataVfs();
    VirtualFileSystem* GetUserDataVfs();
    VirtualFileSystem* GetPluginDataVfs();

    int StartServerEmulator();
    int StopServerEmulator();
    void RestartServerEmulator();
    bool IsServerEmulatorRunning();
    
    /**
     * @brief Lets you download a batch of Roblox assets to a directory.
     */
    int DownloadAssets(DownloadAssetArgs args);
    // std::future<char*> DownloadAssetAsync(DownloadAssetArgs);

    int GetAssetDetails(int64_t id, Roblox::AssetDetails *details);

    //////////////// Engine Related Functions ////////////////
    std::vector<Engine> GetInstalledEngines();
    std::vector<Engine> GetAllEngines();
    std::filesystem::path GetEngineDirectory(const Engine &client);
    // Returns the directory containing an installed Roblox WASM WebClient build (WebClient.wasm + WasmPlayer.js),
    // checking registry "wasm.client_dir" first and then scanning <UserDataDir>/engines/.
    std::optional<std::filesystem::path> GetWasmClientDir();

    // Ensures a short-lived (<= 14 day) self-signed ECDSA P-256 certificate exists for Studio's
    // RbxTransport WebTransport listener, and returns its combined cert+key PEM or base64 SHA-256 hash.
    bool EnsureWebTransportCert();
    std::string GetWebTransportCertPem();
    std::string GetWebTransportCertHashBase64();
    // Resolve an engine specification (side + version, hash optional) to the best-matching installed engine,
    // using the same matcher as GetEngineDirectory. Lets callers adopt the real installed version
    // instead of a requested one that may not exist as an installed build. std::nullopt if none match.
    std::optional<Engine> ResolveInstalledEngine(const Engine &want);
    std::optional<Engine> ImportEngine(const std::filesystem::path &source, std::string &error,
                                       const std::function<void(double)> &progress = {});
    bool UninstallEngine(const Engine &engine, std::string &error);

    /* This searches your engine manifest file, finds engines from master servers you have added, and compiles a list of usable engines */
    void DiscoverEngines();

    bool IsEngineInManifest(const Engine &client);

    /* Returns true on macOS/Linux when bundled Wine, DXVK, or WebView2 still need to be
     * downloaded or installed before launching a Windows engine. */
    bool NeedsWineUpdate();

    /* Updates local Wine installation in user data directory and also pulls in DXVK and WebView2.
     * Runs asynchronously on a worker thread; the callback may be invoked from that thread.
     * The callback needs to return a boolean. If it returns true, the update function continues. If it
     * returns false, any downloads are aborted and the function is cancelled.
     * WineUpdateState is the stage (downloading, installing), the 2nd double parameter is a
     * decimal percentage from 0 to 1 (or < 0 for indeterminate progress). */
    void UpdateWine(std::function<bool(WineUpdateState, double)> callback);
    void CancelWineUpdate();

    /* Downloads a client from the host named by client.RemoteUrl, extracts and imports it.
     * Runs asynchronously on a worker thread; callback receives the result (including whether it
     * was cancelled and the installed Engine on success). progress runs on the worker thread and
     * may return false to abort the download; its double is a fraction from 0 to 1 (or < 0 for
     * indeterminate). */
    void DownloadAndInstallEngine(const Engine &client,
                                  std::function<void(const EngineDownloadResult &)> callback,
                                  std::function<bool(EngineInstallState, double)> progress = {},
                                  bool allowUnverified = false);
    void DownloadAndInstallEngine(const Engine &client, std::function<void()> callback) {
        DownloadAndInstallEngine(client, [callback = std::move(callback)](const EngineDownloadResult &res) {
            if (res.Ok && callback)
                callback();
        });
    }
    void CancelEngineDownloads();
    EngineLaunchResponse LaunchEngine(
        EngineStartParameters params,
        const EngineLaunchProgressCallback& progressCallback = {});
    // Builds a game server's prepared place into the cache on a worker thread, so a following
    // LaunchEngine with the same parameters finds it ready. Preparing a large place takes long, and
    // the event loop serves every server in the process meanwhile. done runs on the event loop,
    // also when there was nothing to prepare or preparing failed (LaunchEngine then reports it).
    void PrepareServerPlaceAsync(EngineStartParameters params, std::function<void()> done, bool remote = false);
    std::vector<PreparingServerPlace> GetPreparingServerPlaces();
    bool IsPreparingServerPlace(int64_t placeId);

    /* This is a two-part flow.
     * Whenever callback is fired, the first parameter indicates if the request succeeded or not, and the second parameter is the response if successful.
     * The vector part contains start parameters for each server containing their respective IP addresses, ports, and what version of Roblox they use.
     * This response should be passed to LaunchEngine, which will promptly start the game.
     */
    // Event-loop thread. Routes the emulator to a remote host for one join: replaces the proxy
    // layers with this host and sends our avatar to it.
    void EnterRemoteHost(const std::string &host, uint16_t port, const std::string &sessionToken,
                         std::optional<int64_t> placeId);

    void ConnectToServerEmulator(const std::string &ip, uint16_t port, std::function<void(ServerEmulatorConnectFailReason, std::vector<EngineStartParameters>)> callback, const std::string &sessionToken = "");
    /* Gets ready to join one place on an emulator: its running server for the place if there is one,
     * otherwise a Player launch for the place, whose join makes the emulator start a server on demand.
     * callback gets an error message, or the parameters for LaunchEngine. Runs off the calling thread.
     * serverPort picks one of the place's servers by its game port, as a website's per-server Join does;
     * if that server is gone, any server for the place is used. */
    void PrepareJoin(const std::string &ip, uint16_t port, int64_t placeId, const std::string &sessionToken,
                     std::function<void(std::string, std::optional<EngineStartParameters>)> callback,
                     std::optional<uint16_t> serverPort = std::nullopt);
    /* Trades a website's one-time launch ticket for a login session on that emulator (see
     * LaunchTicketHandler). Blocking, so call it off the event loop. */
    std::optional<std::string> RedeemLaunchTicket(const std::string &ip, uint16_t port, const std::string &ticket,
                                                  std::string *error = nullptr);

    /* Logs into a remote host emulator's website (POST /v1/login) and returns the .ROBLOSECURITY token
     * from the Set-Cookie response, or std::nullopt on failure. Used before ConnectToServerEmulator
     * when the host has master authentication enabled, so the resulting token can be forwarded on join.
     * On success the session is cached in the Emu keychain (see CacheRemoteHostLogin). */
    std::optional<std::string> LoginToRemoteHost(const std::string &ip, uint16_t port,
                                                 const std::string &username, const std::string &password);

    /* Cached master-auth logins for server emulators, so a repeat connect can skip the login prompt.
     * Cached per host (ip:port) in the Emu keychain. GetCachedRemoteHostToken returns "" when none;
     * ValidateRemoteHostSession confirms a cached token is still live (drop it and re-prompt if not). */
    void CacheRemoteHostLogin(const std::string &ip, uint16_t port, const std::string &username,
                              const std::string &token);
    std::string GetCachedRemoteHostToken(const std::string &ip, uint16_t port);
    void ForgetRemoteHostLogin(const std::string &ip, uint16_t port);
    bool ValidateRemoteHostSession(const std::string &ip, uint16_t port, const std::string &token);

    /* Signs in to a home master server (POST <masterUrl>/v1/login), resolves the online identity via
     * <masterUrl>/fed/v1/users/<name>, and stores it as the active account in the Master keychain.
     * Returns true on success. This active identity is reused to join federated slave servers. */
    bool LoginToMaster(const std::string &masterUrl, const std::string &username, const std::string &password);

    /* Signs in to the primary server at url, whichever kind it is: a master (LoginToMaster), an emulator with its
     * own accounts (LoginToRemoteHost on its HTTPS port) or an emulator that trusts a master (that master).
     * primaryUrl gets the address to keep as emu.primary_server: an emulator's HTTPS address, which its saved
     * login is keyed on. On failure, error says why in words meant for the user. Blocks; call it off the event loop. */
    bool LoginToPrimary(const std::string &url, const std::string &username, const std::string &password,
                        std::string *error = nullptr, std::string *primaryUrl = nullptr);

    /* Signs out of the active master identity (Master keychain), keeping it cached for re-activation. */
    void LogoutFromMaster();

    /* Mints a one-time join voucher on the home master (POST <masterUrl>/v1/join/mint-voucher, authed
     * by sessionToken) bound to the target slave's master (targetMasterUrl). Returns a compact
     * "fedvoucher." credential string to forward on join, or std::nullopt on failure. */
    std::optional<std::string> MintJoinVoucher(const std::string &masterUrl, const std::string &sessionToken,
                                               const std::string &targetMasterUrl, std::string *outError = nullptr);

    Backup::Process* CreateBackupProcess(const Backup::ProcessOptions options);

    LuaSignal* GetConsoleAddedSignal();
protected:
    std::string GetWinePath(const std::filesystem::path &path);
    // placeFetchUrl replaces the place's own /asset URL, such as for a place prepared for a headless server.
    bool WriteGameServerConfig(const std::filesystem::path &engineDir, const EngineStartParameters &params,
                               const std::string &placeFetchUrl = {});
    bool WriteServerRbxl(int64_t placeId, int version = 0,
                         const StudioServerBootstrap& serverBootstrap = {},
                         const EngineLaunchProgressCallback& progressCallback = {},
                         std::string_view studioFingerprint = {},
                         std::optional<std::filesystem::path> outputPath = std::nullopt);
    std::filesystem::path FindEngineExecutable(const std::filesystem::path &engineDir);
    EngineLaunchResponse LaunchEngineInner(EngineStartParameters params,
                                           const EngineLaunchProgressCallback& progressCallback);
    // The place a game server launch prepares: plugin content for Studio, the console bridge for a
    // headless RCCService. nullopt when the launch prepares none.
    struct ServerPlacePlan {
        int64_t PlaceId {0};
        StudioServerBootstrap Bootstrap;
        std::string Fingerprint;
        std::optional<std::filesystem::path> OutputPath; // unset: Studio's server.rbxl
    };
    void ResolveHeadless(EngineStartParameters &params, const std::filesystem::path &exe);
    std::optional<ServerPlacePlan> PlanServerPlace(const EngineStartParameters &params,
                                                   const std::filesystem::path &engineDir,
                                                   const std::filesystem::path &exe);
    EngineLaunchResponse LaunchProcessThroughInjector(EngineArchitecture arch, const std::filesystem::path &filePath, EngineStartParameters params);
    EngineLaunchResponse LaunchAndroidEngine(const std::filesystem::path &engineDir, const std::filesystem::path &library,
                                             const EngineStartParameters &params);
    void AutocreateCert();
private:
    // The game servers an emulator lists, as launch parameters for a Player. Blocking.
    ServerEmulatorConnectFailReason QueryGameServers(const std::string &ip, uint16_t port, const std::string &sessionToken,
                                                     std::vector<EngineStartParameters> &paramsList, bool &connectedToSelf);
    Response                        mInitResponse;

    std::thread                     mWineUpdateThread;
    std::atomic<bool>               mWineUpdateRunning {false};
    std::atomic<bool>               mWineUpdateCancel {false};
    struct EngineDownloadWorker {
        std::thread Thread;
        std::shared_ptr<std::atomic<bool>> Done;
    };
    std::mutex                      mEngineDownloadThreadsMutex;
    std::vector<EngineDownloadWorker> mEngineDownloadThreads;
    std::atomic<bool>               mEngineDownloadCancel {false};
    std::mutex                      mEngineInstallMutex;

    event_base*                     mEventBase;

    Init                            mInit;
    LuaState*                       mLuaState;
    Registry*                       mRegistry;
    Language*                       mLanguage;
    EmuDbManager                    mEmuDbManager;
    PluginManager                   mPluginManager;

    VirtualFileSystem*              mFileVfs;
    VirtualFileSystem*              mInstallDataVfs;
    VirtualFileSystem*              mUserDataVfs;
    VirtualFileSystem*              mPluginDataVfs;

    ServerEmulator*                 mServerEmulator;
    SshServer*                      mSshServer { nullptr };
    WebShell*                       mWebShell { nullptr };
    McpServer*                      mMcpServer { nullptr };
    ChatHub*                        mChatHub { nullptr };
    TunnelRelayHub*                 mTunnelRelayHub { nullptr };
    TaskScheduler*                  mTaskScheduler { nullptr };
    Render::RenderService*          mRenderService { nullptr };
    EmailSender*                    mEmailSender { nullptr };

    MasterKeychain*                 mMasterKeychain;
    EmuKeychain*                    mEmuKeychain;
    RbxKeychain*                    mRbxKeychain;
    std::vector<RccServiceManager*> mRccServiceManagers;

    // Android runtimes load no hook, so they never ping the emulator; their handles are kept here.
    struct AndroidProcess {
        int Pid {0};
        std::string Name;
        void *Handle {nullptr};                         // Windows process HANDLE
        std::shared_ptr<std::atomic<bool>> Exited;      // elsewhere, set by its waitpid thread
    };
    std::mutex                      mAndroidProcessesMutex;
    std::vector<AndroidProcess>     mAndroidProcesses;
    std::vector<PreparingServerPlace> mPreparingPlaces; // event-loop thread only

    LuaSignal                       mConsoleAddedSignal;
    std::filesystem::path           mLogPath;
};
}
