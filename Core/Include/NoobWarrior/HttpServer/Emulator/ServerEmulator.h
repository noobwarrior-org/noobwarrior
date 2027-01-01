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
// File: ServerEmulator.h
// Started by: Hattozo
// Started on: 9/2/2025
// Description:
#pragma once
#include <NoobWarrior/HttpServer/Base/HttpServer.h>
#include <NoobWarrior/Engine.h>
#include <NoobWarrior/Url.h>
#include <NoobWarrior/EmuDb/AssetEnricher.h>

#include "ProcessPingHandler.h"
#include "ServerConsole.h"
#include "ServerConsoleHandler.h"
#include "RccPlaceHandler.h"
#include "CreateAccountHandler.h"
#include "EmuLoginHandler.h"
#include "EmuLogoutHandler.h"
#include "EmuIconHandler.h"
#include "EmuDbGamesHandler.h"
#include "LoginHandler.h"
#include "RunningGameServersHandler.h"
#include "EngineDownloadHandler.h"
#include "TeleportAuthorizeHandler.h"
#include "ClientSettingsHandler.h"
#include "AccessManagementHandler.h"
#include "CatalogHandler.h"
#include "FriendsHandler.h"
#include "AppStubHandler.h"
#include "ClientSettingsV2AndroidHandler.h"
#include "ClientSettingsV2StudioHandler.h"
#include "NegotiateHandler.h"
#include "PlaceLauncherHandler.h"
#include "JoinScriptJsonHandler.h"
#include "GameJoinHandler.h"
#include "MySettingsJsonHandler.h"
#include "AuthenticatedUserHandler.h"
#include "SessionCheckHandler.h"
#include "GameDirectoryHandler.h"
#include "AvatarSetHandler.h"
#include "AvatarCatalogHandler.h"
#include "AvatarThumbnailHandler.h"
#include "RenderHandler.h"
#include "LaunchTicketHandler.h"
#include "CurrentUserHandler.h"
#include "RequestAuthHandler.h"
#include "StudioEditHandler.h"
#include "AssetHandler.h"
#include "VideoHandler.h"
#include "AssetBatchHandler.h"
#include "AssetThumbnailJsonHandler.h"
#include "GameIconHandler.h"
#include "UniversalAppConfigStudioHandler.h"
#include "AppBehaviorsHandler.h"
#include "AvatarHandler.h"
#include "AvatarRulesHandler.h"
#include "AppLaunchInfoHandler.h"
#include "RolesHandler.h"
#include "LocalesHandler.h"
#include "GamesHandler.h"
#include "GameStartInfoHandler.h"
#include "UserChannelHandler.h"
#include "UserProfilesHandler.h"
#include "PlaceDetailsHandler.h"
#include "PlaceUniverseHandler.h"
#include "LegacyStudioHandler.h"
#include "OpenCloudAssetHandler.h"
#include "MarketplaceProductInfoHandler.h"
#include "ToolboxServiceHandler.h"
#include "IdeToolboxHandler.h"
#include "DevelopHandler.h"
#include "DataUploadHandler.h"
#include "IdePublishHandler.h"
#include "DataStorePersistenceHandler.h"
#include "ThumbnailHandler.h"
#include "AssetPermissionsHandler.h"
#include "OmniRecHandler.h"
#include "OmniSearchHandler.h"
#include "GamesListHandler.h"
#include "GamesSortsHandler.h"
#include "ClientSettingsV2DesktopHandler.h"
#include "OAuthDiscoveryHandler.h"
#include "OAuthTokenHandler.h"
#include "StaticJsonHandler.h"
#include "OAuthUserInfoHandler.h"
#include "StudioLoginHandler.h"
#include "ClientVersionStudioHandler.h"
#include "StudioPbeHandler.h"
#include "TelemetryHandler.h"
#include "GuacBundlesStudioHandler.h"
#include "UserModerationHandler.h"
#include "VoiceChatHandler.h"
#include "SignalRCoreHandler.h"
#include "LegacySignalRHandler.h"
#include "VoiceCallHandler.h"
#include "OAuthAuthorizeHandler.h"
#include "StudioOpenPlaceHandler.h"
#include "AuthTicketRedeemHandler.h"
#include "AvatarFetchHandler.h"
#include "AvatarOverrideHandler.h"
#include "AuthInfoHandler.h"
#include "AuthUtil.h"
#include "EmulatorProxy.h"
#include "VolunteerManager.h"

#include <NoobWarrior/Video/VideoTranscoder.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include <NoobWarrior/Net/PeerTunnel.h>

namespace NoobWarrior {
class Core;
class VolunteerManager;
struct RunningInstance {
    int Pid {0};
    EngineSide Side {};
    std::string Version {};
    std::string Hash {};  // engine folder ("version-<hash>"); the client-version upload id
    std::string Ip {};
    std::optional<uint16_t> Port {std::nullopt};
    std::optional<int64_t> PlaceId {std::nullopt};
    // Windows FILETIME creation value captured for loopback processes. It distinguishes the
    // registered process from a later process that happens to reuse the same PID.
    std::optional<uint64_t> ProcessStartToken {std::nullopt};
    time_t FirstSeen {0};
    time_t LastSeen {0};
    // Reported by the game server itself through the server-status plugin; unset until it does.
    std::optional<std::vector<int64_t>> PlayerIds {std::nullopt};
    time_t LastOccupied {0}; // last report with players in it, or the first report
    // Hosted by Studio, whose place carries the overlay plugin's player reports. Its first report
    // means the game is running; before that, the default player scripts may not exist yet.
    bool StudioHosted {false};
};

class ServerEmulator : public HttpServer {
public:
    static constexpr const char *kIdentityHeader = "X-NoobWarrior-Emulator-Id";
    static constexpr const char *kProxyChainHeader = "X-NoobWarrior-Proxy-Chain";
    static constexpr uint16_t kRbxTransportPortOffset = 1000;

    enum class Mode {
        Local,
        Online
    };

    ServerEmulator(Core *core);
    ~ServerEmulator();

    void RegisterTunneledPeerPort(uint16_t port);
    void UnregisterTunneledPeerPort(uint16_t port);
    bool IsTrustedLoopback(evhttp_request *req) const;
    PeerTunnelHost *GetPeerTunnelHost() { return &mTunnelHost; }
    PeerTunnelClient *GetPeerTunnelClient() { return &mTunnelClient; }
    std::optional<uint16_t> GetActiveTunnelUdpPort(uint16_t tcpPort = 0) const;

    int Start(uint16_t port) override;
    int Stop() override;

    void SetMode(Mode mode);
    Mode GetMode();

    /* Lifecycle tracking driven by /emu/v1/process-ping.
     * Hello/Goodbye are the primary signals, but processes can die without firing Goodbye
     * (TerminateProcess, crashes, network blips). Heartbeats from noobHook bump LastSeen;
     * SweepStaleInstances drops rows that haven't been heard from in a while. */
    void RegisterInstance(const RunningInstance &instance);
    void UnregisterInstance(int pid);
    bool TouchInstance(int pid); // returns false if the PID isn't tracked
    std::vector<RunningInstance> GetRunningInstances() const;
    std::vector<RunningInstance> GetRunningGameServers() const; // Side == Server subset

    /* Games from the primary server (emu.primary_server), a master or emulator whose games are shown
     * beside our own games. Universe and place ids from different emulators collide, so each
     * remote game gets ids of its own, hashed from where it lives and starting at kRemoteIdBase.
     * The ids stay the same across restarts so the app's caches keep working. */
    struct RemoteGame {
        int64_t UniverseId {0};
        int64_t RootPlaceId {0};
        int64_t OriginUniverseId {0};
        int64_t OriginRootPlaceId {0};
        std::string Name;
        std::string CreatorName;
        std::string CreatorType;
        std::string EmulatorName;
        std::string EmulatorIp;
        uint16_t EmulatorPort {0};
        std::string PeerDomain;
        std::string IconHash;
        int64_t Updated {0};
        int64_t Players {0};
    };
    /* Starts a game server for an installed place unless one is running or already starting.
     * serverEra picks an engine the joining client can play on (463, 574 or 749); without it
     * the engine of a running server or the launched Studio is preferred. Event-loop thread. */
    bool EnsureGameServer(int64_t placeId, std::string *error, std::optional<int> serverEra = std::nullopt,
                          bool onDemand = false);
    bool IsGameServerStarting(int64_t placeId);
    int64_t CountStartingGameServers();

    /* A game server's player list, from the server-status plugin. A server started on demand that
     * has been empty for emu.servers.idle_shutdown_secs is stopped here. Event-loop thread. */
    void ReportGameServerPlayers(int64_t placeId, const std::vector<int64_t> &playerIds);

    /* Ends a local engine process of any side, but only the one that registered under this pid. */
    bool StopGameServer(int pid);

    /* Output, players and commands of game servers launched headless (engine.headless_servers). */
    ServerConsole *GetServerConsole() { return &mServerConsole; }

    /* A one-time ticket the website hands to the desktop app in a noobwarrior:// link, which the app
     * trades at /emu/v1/launch/redeem for a login session as this account. "" if the account has too
     * many unused ones. See LaunchTicketHandler. */
    std::string MintLaunchTicket(int64_t userId, int64_t placeId);

    // Resolve an optional Workshop date, then place/universe metadata, against installed server builds.
    // preferNativeClient keeps to eras a player installed here can join, so the WebClient is only a
    // last resort. Hosting for other people's clients (volunteering) passes false.
    std::optional<int> ChooseEraForPlace(int64_t placeId, int64_t date = 0, bool preferNativeClient = true);

    static constexpr int64_t kRemoteIdBase = int64_t{1} << 52;
    static bool IsRemoteId(int64_t id) { return id >= kRemoteIdBase; }
    std::vector<RemoteGame> GetRemoteGames() const;
    std::optional<RemoteGame> FindRemoteGame(int64_t universeId) const;
    std::optional<RemoteGame> FindRemoteGameByPlace(int64_t placeId) const;
    std::vector<unsigned char> GetRemoteGameIcon(int64_t universeId) const;

    /* The primary server can also be another emulator, which serves its own games at /emu/v1/directory
     * in the shape of a master's /v1/games. Your name there comes from the saved login for that emulator
     * (the Emu keychain), checked against its /emu/v1/session-check on every refresh. */
    std::string GetGameDirectoryJson(); // event-loop thread
    std::optional<std::vector<unsigned char>> GetGameDirectoryIcon(const std::string &hash); // event-loop thread
    bool IsPrimaryEmulator() const;
    std::optional<AuthUtil::SessionUser> GetPrimaryAccount() const;
    /* Presence: 0 offline, 1 online, 2 in a game. For a game this emulator lists from its primary, PlaceId and
     * UniverseId are our remote ids for it, so the app can join; otherwise they're 0 or this emulator's own. */
    struct Presence {
        int Type {0};
        std::string Location;
        int64_t PlaceId {0};
        int64_t UniverseId {0};
    };
    // Your friends on the primary, as of the last refresh. Their ids are the primary's (a master's OnlineUserId).
    struct PrimaryFriend {
        AuthUtil::SessionUser User;
        std::string Identity; // name@domain, for a master's accounts
        Presence Now;
    };
    std::vector<PrimaryFriend> GetPrimaryFriends() const;
    // Your primary account's /v1.1/avatar-fetch body, and stored headshots for you and your friends.
    std::optional<std::string> GetPrimaryAvatar() const;
    std::vector<unsigned char> GetPrimaryHeadshot(int64_t userId) const;
    // Where this emulator's own players are: in one of its game servers, or wherever their last heartbeat said.
    Presence GetHostPresence(int64_t userId); // event-loop thread
    void RecordPresenceHeartbeat(int64_t userId, const std::string &game);
    void RequestPrimaryRefresh();
    // What /emu/v1/auth-info says about url, or std::nullopt when it isn't an emulator (or can't be reached). Blocks.
    struct EmulatorProbe {
        uint16_t HttpsPort {53640};
        std::string Title;
        std::string InstanceId;
        bool AuthEnabled {false};
        bool TrustsMaster {false};
        std::string MasterUrl;
    };
    static std::optional<EmulatorProbe> ProbeEmulator(const std::string &url);
    static std::string UrlHost(const std::string &url);

    struct PublicEndpoint {
        std::string Host;
        uint16_t Port {0};
    };
    // Parses emu.public_url (e.g. "https://emu.example.com", "https://emu.example.com:8443",
    // "emu.example.com", or "[2001:db8::1]:443") into a host and port suitable for master announcements.
    static std::optional<PublicEndpoint> ParsePublicEndpoint(const std::string &publicUrl);

    // Random for each Core run. The server-list handshake uses this to recognize the same emulator
    // reached through its public address, while the proxy chain uses it to terminate routing loops.
    const std::string &GetInstanceId() const;

    // Version/hash of the most recently launched Studio engine.
    // This function is called so ClientVersionStudioHandler always has reliable results on what Studio version is running.
    void SetLaunchedStudioVersion(const std::string &version, const std::string &hash);
    std::pair<std::string, std::string> GetLaunchedStudioVersion() const;
    
    std::string ResolveAdvertisedAddress(const std::string &localAddr,
                                         bool waitForDetection = false);

    void PushProxyLayer(const std::string &host, uint16_t port, const std::string &sessionToken = "");
    bool PopProxyLayer();
    void RemoveProxyLayer(const std::string &host, uint16_t port);
    void ClearProxyLayers(bool preserveTunnel = false);
    std::vector<std::pair<std::string, uint16_t>> GetProxyLayers() const;

    /* The place we joined on a remote host, recorded when that join's proxy layer is pushed and
     * cleared with the layers. A joining client never reports a place id of its own (noobhook only
     * reads one on the server side), so this is our only record of what the user is playing. */
    void SetJoinedPlaceId(std::optional<int64_t> placeId);
    std::optional<int64_t> GetJoinedPlaceId() const;
    
    bool TryProxyRequest(evhttp_request *req,
                         std::function<void(evhttp_request *)> localFallback = {},
                         EmulatorProxy::ResponseTransform responseTransform = {},
                         EmulatorProxy::LayerPolicy layerPolicy =
                             EmulatorProxy::LayerPolicy::FirstSuccessful);

    /* Avatar appearance federation. A joining client only knows its own appearance (it lives in that
     * client's local registry), so on join it POSTs that appearance to the host it's joining, keyed
     * by its user id. The host caches it here; AvatarFetchHandler then serves the cached appearance
     * when its game server asks for that user id, so the joining player's character is built with
     * their own look instead of the host's. avatarFetchJson is the /v1.1/avatar-fetch response body. */
    void SetAvatarOverride(int64_t userId, const std::string &avatarFetchJson);
    std::optional<std::string> GetAvatarOverride(int64_t userId) const;
    void ClearAvatarOverrides();

    /* A federated joiner's avatar lives on their home master, not in our DB. On join we record where to
     * fetch it (keyed by their OnlineUserId); GetFederatedAvatar pulls it once and caches it, so
     * AvatarFetchHandler serves the home-master look instead of the local default. baseUrl is the home
     * master's base (for pulling the joiner's worn assets on demand, see TryFetchFederatedAsset). */
    void SetFederatedAvatarSource(int64_t userId, const std::string &sourceUrl, const std::string &baseUrl);
    std::optional<std::string> GetFederatedAvatar(int64_t userId);
    /* Cache-only companions to GetFederatedAvatar, for callers running on the event-loop thread.
     * GetFederatedAvatar blocks on an HTTP call to the joiner's home master, and every HTTP server
     * in this process shares one event base pumped by one thread — so calling it from a handler
     * deadlocks against a master hosted in this same program. Peek first; only hand a miss to a
     * worker. */
    std::optional<std::string> PeekFederatedAvatar(int64_t userId) const;
    bool IsFederatedJoiner(int64_t userId) const;

    /* On-demand asset proxy: a federated player's worn items (and the mesh/texture deps the engine fetches
     * for them) live on their home master. When an asset id misses locally, this tries every joined
     * federated player's home master's /fed/v1/asset, caches a hit in the temporary db (so the engine's
     * next fetch resolves locally), and returns the bytes. false if no federated origin has it. */
    bool TryFetchFederatedAsset(int64_t id, std::vector<unsigned char> *dataOut, std::string *hashOut);
    /* Whether any federated joiner's home master is known. Lets a caller on the event-loop thread
     * decide whether to involve TryFetchFederatedAsset (which blocks) without calling it. */
    bool HasFederatedOrigins() const;

    /* Records that OnlineUserId is held by handle this run. Returns false if that id is already bound to
     * a different handle (an identity collision/spoof), so the join can be refused. */
    bool BindFederatedHandle(int64_t userId, const std::string &handle);

    // File name of the database holding the place currently open for editing (set by
    // StudioOpenPlaceHandler). Lets descendant-asset publishing land in the same .nwdb as the game.
    void SetActiveEditDbFile(const std::string &dbFileName);
    std::string GetActiveEditDbFile() const;

    // Id of that same place (also set by StudioOpenPlaceHandler).
    void SetActiveEditPlaceId(int64_t placeId);
    std::optional<int64_t> GetActiveEditPlaceId() const;

    /* The place noobWarrior currently has loaded, i.e. what a request served right now belongs to:
     * the running game server's place (from the gameserver.json it was launched with), else any other
     * running instance that reported one (a Studio team-test host gets it from the injector's
     * --placeid), else the place Studio has open for editing. nullopt when nothing is loaded. */
    std::optional<int64_t> GetCurrentPlaceId() const;

    // Identity from the most recent launch-ticket redemption. A launched client redeems its -t ticket
    // to authenticate, then joins; the local join reads this instead of the client's persistence-prone
    // .ROBLOSECURITY cookie. Assumes one local launch at a time.
    void SetCurrentLaunchUser(const AuthUtil::SessionUser &user);
    std::optional<AuthUtil::SessionUser> GetCurrentLaunchUser() const;
    // Era (second version number) of the Player launched most recently, -1 before any. A 2016
    // Player builds its character from a CharacterFetch.ashx URL in the join script.
    void SetCurrentLaunchEra(int era);
    int GetCurrentLaunchEra() const;

    // The identity joining this server: the just-launched local client's identity (from its redeemed
    // launch ticket), else the joiner's forwarded .ROBLOSECURITY cookie (a remote proxied join). The
    // single source of truth for who is joining; nullopt when nobody is identified.
    std::optional<AuthUtil::SessionUser> ResolveJoiningUser(evhttp_request *req);

    // Slave mode: verifies a "fedvoucher." credential with our configured master (emu.auth.master),
    // which vouches for the federated identity over federation. nullopt if invalid/refused. Public so a
    // loopback join (where the voucher rides the -t launch ticket, not a cookie) can redeem it too.
    std::optional<AuthUtil::SessionUser> ResolveFederatedVoucher(const std::string &cookieValue);

    // Background worker that fills in metadata + thumbnails for assets captured by assetGrabMode.
    AssetEnricher* GetAssetEnricher();

    // Shared by AssetHandler (which redirects video requests) and VideoHandler (which segments and
    // serves them). Owned here so both see the same resolved ffmpeg paths and the same cache layout.
    VideoTranscoder* GetVideoTranscoder();
private:
    std::map<uint16_t, std::chrono::steady_clock::time_point> mTunnelPorts;
    PeerTunnelHost mTunnelHost{this};
    PeerTunnelClient mTunnelClient{this};
    Mode mMode {Mode::Local};
    std::optional<Engine> mCurrentEngine;

    //////////////// Handlers ////////////////
    ProcessPingHandler mProcessPingHandler;
    ServerConsoleHandler mServerConsoleHandler;
    RccPlaceHandler mRccPlaceHandler;
    CreateAccountHandler mCreateAccountHandler;
    EmuLoginHandler mEmuLoginHandler;
    EmuLogoutHandler mEmuLogoutHandler;
    EmuIconHandler mEmuIconHandler;
    EmuDbGamesHandler mEmuDbGamesHandler;
    LoginHandler mLoginHandler;
    RunningGameServersHandler mRunningGameServersHandler;
    EngineDownloadHandler mEngineDownloadHandler;
    TeleportAuthorizeHandler mTeleportAuthorizeHandler;
    AssetHandler mAssetHandler;
    VideoHandler mVideoHandler;
    AssetBatchHandler mAssetBatchHandler;
    AssetThumbnailJsonHandler mAssetThumbnailJsonHandler;
    ClientSettingsHandler mClientSettingsHandler;
    ClientSettingsV2StudioHandler mClientSettingsV2StudioHandler;
    ClientSettingsV2AndroidHandler mClientSettingsV2AndroidHandler;
    AppStubHandler mAppStubHandler;
    AccessManagementHandler mAccessManagementHandler;
    CatalogHandler mCatalogHandler;
    FriendsHandler mFriendsHandler;
    ClientSettingsV2DesktopHandler mClientSettingsV2DesktopHandler;
    NegotiateHandler mNegotiateHandler;
    PlaceLauncherHandler mPlaceLauncherHandler;
    JoinScriptJsonHandler mJoinScriptJsonHandler;
    GameJoinHandler mGameJoinHandler;
    AuthTicketRedeemHandler mAuthTicketRedeemHandler;
    AppBehaviorsHandler mAppBehaviorsHandler;
    AvatarRulesHandler mAvatarRulesHandler;
    AvatarHandler mAvatarHandler;
    AppLaunchInfoHandler mAppLaunchInfoHandler;
    RolesHandler mRolesHandler;
    LocalesHandler mLocalesHandler;
    GamesHandler mGamesHandler;
    GameStartInfoHandler mGameStartInfoHandler;
    UserChannelHandler mUserChannelHandler;
    UserProfilesHandler mUserProfilesHandler;
    PlaceDetailsHandler mPlaceDetailsHandler;
    PlaceUniverseHandler mPlaceUniverseHandler;
    LegacyStudioHandler mLegacyStudioHandler;
    OpenCloudAssetHandler mOpenCloudAssetHandler;
    MarketplaceProductInfoHandler mMarketplaceProductInfoHandler;
    ToolboxServiceHandler mToolboxServiceHandler;
    IdeToolboxHandler mIdeToolboxHandler;
    DevelopHandler mDevelopHandler;
    DataUploadHandler mDataUploadHandler;
    IdePublishHandler mIdePublishHandler;
    ThumbnailHandler mThumbnailHandler;
    AssetPermissionsHandler mAssetPermissionsHandler;
    OmniRecHandler mOmniRecHandler;
    OmniSearchHandler mOmniSearchHandler;
    GamesSortsHandler mGamesSortsHandler;
    AvatarFetchHandler mAvatarFetchHandler;
    AvatarOverrideHandler mAvatarOverrideHandler;
    AuthInfoHandler mAuthInfoHandler;
    GamesListHandler mGamesListHandler;
    UniversalAppConfigStudioHandler mUniversalAppConfigStudioHandler;
    MySettingsJsonHandler mMySettingsJsonHandler;
    AuthenticatedUserHandler mAuthenticatedUserHandler;
    SessionCheckHandler mSessionCheckHandler;
    GameDirectoryHandler mGameDirectoryHandler;
    AvatarSetHandler mAvatarSetHandler;
    AvatarCatalogHandler mAvatarCatalogHandler;
    AvatarThumbnailHandler mAvatarThumbnailHandler;
    RenderHandler mRenderHandler;
    LaunchTicketHandler mLaunchTicketHandler;
    CurrentUserHandler mCurrentUserHandler;
    RequestAuthHandler mRequestAuthHandler;
    StudioEditHandler mStudioEditHandler;
    GameIconHandler mGameIconHandler;
    OAuthDiscoveryHandler mOAuthDiscoveryHandler;
    OAuthAuthorizeHandler mOAuthAuthorizeHandler;
    OAuthTokenHandler mOAuthTokenHandler;
    StaticJsonHandler mClientAppSettingsHandler;
    OAuthUserInfoHandler mOAuthUserInfoHandler;
    StudioLoginHandler mStudioLoginHandler;
    StudioOpenPlaceHandler mStudioOpenPlaceHandler;
    DataStorePersistenceHandler mDataStorePersistenceHandler;

    // Studio 0.729 boot endpoints. client-version reports the running version so Studio
    // never tries to update; /studio/pbe returns an empty list. Own classes (rather than
    // canned StaticJsonHandler) so they can be made data-driven later.
    ClientVersionStudioHandler mClientVersionStudioHandler;
    StudioPbeHandler mStudioPbeHandler;
    TelemetryHandler mTelemetryHandler;
    GuacBundlesStudioHandler mGuacBundlesStudioHandler;
    UserModerationHandler mUserModerationHandler;
    VoiceChatHandler mVoiceChatHandler;
    SignalRCoreHandler mSignalRCoreHandler;
    LegacySignalRHandler mLegacySignalRHandler;
    VoiceCallHandler mVoiceCallHandler;

    std::string mInstanceId;

    // Layered reverse proxy to the remote emulator(s) the local client is currently joined to.
    EmulatorProxy mEmulatorProxy;

    void SetupHandlers() override;
    void SweepStaleInstancesLocked();

    static constexpr int kStaleInstanceThresholdSecs = 30;

    ServerConsole mServerConsole;

    mutable std::mutex mInstancesMutex;
    std::vector<RunningInstance> mInstances;

    mutable std::mutex mLaunchedStudioMutex;
    std::string mLaunchedStudioVersion {};
    std::string mLaunchedStudioHash {};

    // Avatar appearances federated from joining clients, keyed by their user id (see the public
    // Set/Get/ClearAvatarOverride methods). Each value is a /v1.1/avatar-fetch response body.
    mutable std::mutex mAvatarOverridesMutex;
    std::map<int64_t, std::string> mAvatarOverrides;

    // Federated joiners' avatars, keyed by OnlineUserId: where to fetch (SourceUrl) and, once pulled,
    // the cached /v1.1/avatar-fetch body (see Set/GetFederatedAvatar).
    struct FederatedAvatar { std::string SourceUrl; std::string BaseUrl; std::string CachedJson; };
    mutable std::mutex mFederatedAvatarsMutex;
    std::map<int64_t, FederatedAvatar> mFederatedAvatars;

    // Which handle first claimed each federated OnlineUserId this run. An OnlineUserId is a hash of the
    // handle, so the same id under a different handle means a collision/spoof attempt (see BindFederatedHandle).
    mutable std::mutex mFederatedHandlesMutex;
    std::map<int64_t, std::string> mFederatedHandles;

    // Master servers treat each fedvoucher. as single-use, while a single join presents the same
    // cookie across multiple endpoints (waiting polls, PlaceLauncher -> Join.ashx, voice/SignalR).
    // Once verified with the master, cache the resolved identity locally so retries don't demote to guest.
    struct VerifiedVoucher {
        AuthUtil::SessionUser User;
        std::string MasterUrl;
        bool IsLocal {false};
        std::chrono::steady_clock::time_point ExpiresAt;
    };
    mutable std::mutex mVerifiedVouchersMutex;
    std::unordered_map<std::string, VerifiedVoucher> mVerifiedVouchers;

    // Database file name and id of the place currently open for editing (see Set/GetActiveEditDbFile).
    mutable std::mutex mActiveEditDbMutex;
    std::string mActiveEditDbFile;
    std::optional<int64_t> mActiveEditPlaceId;

    // Place joined on a remote host (see Set/GetJoinedPlaceId).
    mutable std::mutex mJoinedPlaceMutex;
    std::optional<int64_t> mJoinedPlaceId;

    mutable std::mutex mCurrentLaunchUserMutex;
    std::optional<AuthUtil::SessionUser> mCurrentLaunchUser;
    int mCurrentLaunchEra = -1;

    AssetEnricher mAssetEnricher;
    VideoTranscoder mVideoTranscoder;
    std::unique_ptr<VolunteerManager> mVolunteerManager;

    /* Master-list announcer. When emu.master.announce is enabled, a background
     * thread periodically POSTs a Hello/Heartbeat to emu.auth.master/v1/emu-ping
     * for as long as there is at least one running game server (Side == Server), and
     * a Goodbye once there are none (or on shutdown). This is the outbound counterpart
     * to ProcessPingHandler's inbound process-pings. */
    void StartAnnouncer();
    void StopAnnouncer();
    void AnnouncerLoop();

    // Only the event-loop thread may read the registry and keychains.
    struct MasterAnnounce {
        bool Enabled {false};
        std::string Url;
        std::string Name;
        std::string Cookie;
        uint16_t Port {53640};
        std::string PublicHost;
        uint16_t PublicPort {0};
        std::string PrimaryUrl;
    };
    MasterAnnounce ReadMasterAnnounce();
    void SendMasterPing(const std::string &event, const MasterAnnounce &settings);

    /* Game directory. Every mounted game except those in emu.master.unlisted_games is
     * sent to the master every kDirectoryIntervalSecs, even with no server running. Icons go by hash,
     * and only the ones the master reports missing are uploaded, so it never connects back to us.
     * Player counts ride along, and a change in them publishes early. */
    struct DirectoryGame {
        int64_t UniverseId {0};
        int64_t RootPlaceId {0};
        std::string Name;
        std::string CreatorName;
        std::string CreatorType;
        int64_t Updated {0};
        std::string IconHash;
        // AssetData.DataHash of the root place; the master matches it against Workshop uploads.
        std::string PlaceHash;
        int64_t Players {0};
        std::vector<int64_t> PlayerIds; // the offline player goes by their account id on emu.auth.master
    };
    struct GameDirectory {
        std::vector<DirectoryGame> Games;
        std::map<std::string, std::vector<unsigned char>> Icons;
    };
    GameDirectory ReadGameDirectory();
    void SendGameDirectory(const MasterAnnounce &settings, const GameDirectory &directory);
    void SendGameDirectoryGoodbye(const MasterAnnounce &settings);

    static constexpr int kAnnounceIntervalSecs = 10;
    static constexpr int kDirectoryIntervalSecs = 60;

    std::thread mAnnouncerThread;
    std::atomic<bool> mAnnouncerRunning {false};
    std::condition_variable mAnnouncerCv;
    std::mutex mAnnouncerMutex;
    bool mAnnouncedToMaster {false};
    bool mPublishedDirectory {false};
    std::chrono::steady_clock::time_point mLastDirectoryPublish {};
    std::set<int64_t> mPublishedUniverseIds;
    std::map<int64_t, std::size_t> mPublishedPlayerCounts; // place id -> players, as of the last publish

    struct PendingLaunch {
        uint16_t Port {0};
        std::chrono::steady_clock::time_point StartedAt;
    };
    std::mutex mPendingLaunchesMutex;
    std::map<int64_t, PendingLaunch> mPendingLaunches;
    std::set<uint16_t> mOnDemandPorts; // game ports of servers started on demand; under mPendingLaunchesMutex

    void RefreshRemoteGames(const MasterAnnounce &settings);
    static constexpr int kRemoteRefreshSecs = 30;
    std::optional<std::chrono::steady_clock::time_point> mLastRemoteRefresh;
    mutable std::mutex mRemoteGamesMutex;
    std::vector<RemoteGame> mRemoteGames;
    std::map<std::string, std::vector<unsigned char>> mRemoteGameIcons;
    bool mPrimaryIsEmulator {false}; // under mRemoteGamesMutex
    std::optional<AuthUtil::SessionUser> mPrimaryAccount; // under mRemoteGamesMutex
    std::vector<PrimaryFriend> mPrimaryFriends; // under mRemoteGamesMutex
    std::string mPrimaryAvatarJson; // under mRemoteGamesMutex
    std::string mPrimaryAssetUrl; // under mRemoteGamesMutex; an asset id is appended
    std::string mPrimaryHeadshotOwner; // under mRemoteGamesMutex; whose headshots mPrimaryHeadshots holds
    std::map<int64_t, std::vector<unsigned char>> mPrimaryHeadshots; // under mRemoteGamesMutex; empty = none there
    mutable std::mutex mPresenceMutex;
    std::map<int64_t, std::pair<time_t, std::string>> mHeartbeats; // user id -> (when, game), under mPresenceMutex
    std::atomic<bool> mPrimaryRefreshRequested {false};
    std::map<std::string, std::vector<unsigned char>> mServedDirectoryIcons; // event-loop thread
};
}
