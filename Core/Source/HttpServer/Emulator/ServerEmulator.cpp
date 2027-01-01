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
// File: ServerEmulator.cpp
// Started by: Hattozo
// Started on: 9/2/2025
// Description:
#include <cpr/cpr.h>
#include <openssl/sha.h>

#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/PeFile.h>
#include <NoobWarrior/HttpServer/Emulator/ClientSettingsHandler.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/Registry.h>
#include <NoobWarrior/Macros.h>

#include "NoobWarrior/HttpServer/Emulator/RequestAuthHandler.h"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <ctime>
#include <format>
#include <future>
#include <limits>
#include <mutex>
#include <set>
#include <thread>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "FFlagJson/ClientAppSettings.json.inc.cpp"

using namespace NoobWarrior;
using json = nlohmann::json;

namespace {
std::string CreateEmulatorInstanceId(const void *object) {
    std::string id = AuthUtil::RandomHex(16);
    if (!id.empty())
        return id;

    // This identifier is for loop detection, not authentication. Keep the proxy safe even if the
    // platform random provider is temporarily unavailable during early startup.
    return "fallback-" +
        std::to_string(reinterpret_cast<uintptr_t>(object)) + "-" +
        std::to_string(static_cast<long long>(std::time(nullptr)));
}

#if defined(_WIN32)
std::optional<uint64_t> GetLiveLocalProcessStartToken(int pid) {
    if (pid <= 0)
        return std::nullopt;

    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE,
                                 FALSE, static_cast<DWORD>(pid));
    if (process == nullptr)
        return std::nullopt;

    // A signaled process handle represents an exited process even if its kernel object has not
    // disappeared yet. WAIT_FAILED is also indeterminate and must not extend the lease.
    if (WaitForSingleObject(process, 0) != WAIT_TIMEOUT) {
        CloseHandle(process);
        return std::nullopt;
    }

    FILETIME created {}, exited {}, kernel {}, user {};
    if (!GetProcessTimes(process, &created, &exited, &kernel, &user)
        || WaitForSingleObject(process, 0) != WAIT_TIMEOUT) {
        CloseHandle(process);
        return std::nullopt;
    }
    CloseHandle(process);

    ULARGE_INTEGER token {};
    token.LowPart = created.dwLowDateTime;
    token.HighPart = created.dwHighDateTime;
    return token.QuadPart;
}

bool IsVerifiedLocalInstance(const RunningInstance &instance) {
    return !instance.Ip.empty() && IsLoopbackOrEmpty(instance.Ip);
}
#endif
}

ServerEmulator::ServerEmulator(Core *core) : HttpServer(core, "ServerEmulator"),
    mProcessPingHandler(this),
    mServerConsoleHandler(this),
    mCreateAccountHandler(this),
    mEmuLoginHandler(this),
    mEmuLogoutHandler(this),
    mEmuIconHandler(this),
    mEmuDbGamesHandler(this),
    mLoginHandler(this),
    mRunningGameServersHandler(this),
    mEngineDownloadHandler(this),
    mTeleportAuthorizeHandler(this),
    mAssetHandler(this, mCore->GetEmuDbManager()),
    mVideoHandler(this),
    mAssetBatchHandler(this),
    mAssetThumbnailJsonHandler(this, mCore->GetEmuDbManager()),
    mClientSettingsHandler(this),
    mClientSettingsV2StudioHandler(this),
    mClientSettingsV2DesktopHandler(this),
    mNegotiateHandler(this),
    mPlaceLauncherHandler(this),
    mJoinScriptJsonHandler(this),
    mGameJoinHandler(this),
    mAuthTicketRedeemHandler(this),
    mAppBehaviorsHandler(),
    mAvatarRulesHandler(),
    mAvatarHandler(this),
    mAppLaunchInfoHandler(this),
    mRolesHandler(),
    mLocalesHandler(),
    mGamesHandler(mCore->GetEmuDbManager()),
    mGameStartInfoHandler(this, mCore->GetEmuDbManager()),
    mUserChannelHandler(),
    mUserProfilesHandler(this),
    mPlaceDetailsHandler(mCore->GetEmuDbManager()),
    mPlaceUniverseHandler(this, mCore->GetEmuDbManager()),
    mLegacyStudioHandler(this),
    mOpenCloudAssetHandler(this, mCore->GetEmuDbManager()),
    mMarketplaceProductInfoHandler(this, mCore->GetEmuDbManager()),
    mToolboxServiceHandler(this, mCore->GetEmuDbManager()),
    mIdeToolboxHandler(mCore->GetEmuDbManager()),
    mDevelopHandler(this, mCore->GetEmuDbManager()),
    mDataUploadHandler(mCore->GetEmuDbManager()),
    mIdePublishHandler(this),
    mThumbnailHandler(mCore->GetEmuDbManager()),
    mOmniRecHandler(),
    mGamesSortsHandler(),
    mGamesListHandler(),
    mAvatarFetchHandler(this),
    mAvatarOverrideHandler(this),
    mAuthInfoHandler(this),
    mUniversalAppConfigStudioHandler(),
    mMySettingsJsonHandler(this),
    mAuthenticatedUserHandler(this),
    mSessionCheckHandler(this),
    mGameDirectoryHandler(this),
    mAvatarSetHandler(this),
    mAvatarCatalogHandler(this),
    mAvatarThumbnailHandler(this),
    mRenderHandler(this),
    mLaunchTicketHandler(this),
    mCurrentUserHandler(this),
    mRequestAuthHandler(),
    mStudioEditHandler(),
    mGameIconHandler(this, mCore->GetEmuDbManager()),
    mOAuthDiscoveryHandler(),
    mOAuthAuthorizeHandler(),
    mOAuthTokenHandler(this),
    mClientAppSettingsHandler(ClientAppSettings_json),
    mOAuthUserInfoHandler(this),
    mStudioLoginHandler(this),
    mStudioOpenPlaceHandler(this),
    mDataStorePersistenceHandler(this, mCore->GetEmuDbManager()),
    mClientVersionStudioHandler(this),
    mStudioPbeHandler(),
    mTelemetryHandler(),
    mGuacBundlesStudioHandler(),
    mUserModerationHandler(),
    mVoiceChatHandler(this),
    mSignalRCoreHandler(mCore->GetRegistry()),
    mLegacySignalRHandler(this),
    mVoiceCallHandler(this, &mLegacySignalRHandler, &mVoiceChatHandler),
    mInstanceId(CreateEmulatorInstanceId(this)),
    mEmulatorProxy(this),
    mAssetEnricher(mCore),
    mVideoTranscoder(mCore)
{
    mAssetEnricher.Start();
    mVolunteerManager = std::make_unique<VolunteerManager>(this);
    StartAnnouncer();
}

ServerEmulator::~ServerEmulator() {
    mTunnelClient.Disconnect();
    mTunnelHost.StopRoom();
    if (mVolunteerManager)
        mVolunteerManager->Stop();
    StopAnnouncer();
    mAssetEnricher.Stop();
}

AssetEnricher* ServerEmulator::GetAssetEnricher() {
    return &mAssetEnricher;
}

VideoTranscoder* ServerEmulator::GetVideoTranscoder() {
    return &mVideoTranscoder;
}

void ServerEmulator::SetupHandlers() {
    HttpServer::SetupHandlers();

    // all exclusive to the server eumlator, not a roblox thing
    SetRequestHandler("/emu/v1/running-game-servers", &mRunningGameServersHandler);
    SetRequestHandler("/emu/v1/engine-download", &mEngineDownloadHandler);
    SetRequestHandler("/emu/v1/process-ping", &mProcessPingHandler);
    SetRequestHandler("/emu/v1/server-console", &mServerConsoleHandler);
    SetRequestHandler("/emu/v1/rcc-place", &mRccPlaceHandler);
    SetRequestHandler("/emu/v1/create-account", &mCreateAccountHandler);
    SetRequestHandler("/emu/v1/login", &mEmuLoginHandler);
    SetRequestHandler("/emu/v1/logout", &mEmuLogoutHandler);
    SetRequestHandler("/emu/v1/db-games", &mEmuDbGamesHandler);
    SetRequestHandler("/emu/icon", &mEmuIconHandler);

    SetRequestHandler("/v1/login", &mLoginHandler);
    SetRequestHandler("/v2/login", &mLoginHandler);
    SetRequestHandler("/v1/teleport/authorize", &mTeleportAuthorizeHandler);

    SetRequestHandler("/Asset", &mAssetHandler);
    SetRequestHandler("/Asset/", &mAssetHandler);
    SetRequestHandler("/asset", &mAssetHandler);
    SetRequestHandler("/asset/", &mAssetHandler);
    SetRequestHandler("/v1/asset", &mAssetHandler);
    SetRequestHandler("/v1/asset/", &mAssetHandler);
    SetRequestHandler("/v1/assets/batch", &mAssetBatchHandler);
    SetRequestHandler("/v1/assets/batch/", &mAssetBatchHandler);
    SetRequestHandler("/v2/assets/batch", &mAssetBatchHandler);
    SetRequestHandler("/v2/assets/batch/", &mAssetBatchHandler);
    SetRequestHandler("/v3/assets/batch", &mAssetBatchHandler);
    SetRequestHandler("/v3/assets/batch/", &mAssetBatchHandler);
    SetRequestHandler("/v3/assets/prewarm", &mTelemetryHandler);
    SetRequestHandler("/v1/traces", &mTelemetryHandler);
    SetRequestHandler("/pe", &mTelemetryHandler);
    SetRequestHandler("/user-heartbeats-api/pulse", &mTelemetryHandler);
    SetRequestHandler("/player-hydration-service/v1/players/signed", &mAppStubHandler, (void *)R"({})");

    SetRequestHandler("/video/v1/:assetId/:hash/:file", &mVideoHandler);

    SetRequestHandler("/asset-thumbnail/json", &mAssetThumbnailJsonHandler);

    SetRequestHandler("/v1/settings/application", &mClientSettingsHandler);
    SetRequestHandler("/Setting/QuietGet/ClientAppSettings", &mClientAppSettingsHandler);
    SetRequestHandler("/Setting/QuietGet/ClientAppSettings/", &mClientAppSettingsHandler);
    SetRequestHandler("/setting/quietget/clientappsettings", &mClientAppSettingsHandler);
    SetRequestHandler("/setting/quietget/clientappsettings/", &mClientAppSettingsHandler);
    SetRequestHandler("/v2/settings/application/PCDesktopClient", &mClientSettingsV2DesktopHandler);
    SetRequestHandler("/v2/settings/application/PCDesktopClient/bucket/:bucket", &mClientSettingsV2DesktopHandler);
    SetRequestHandler("/v2/settings-compressed/application/PCDesktopClient/:dictionary", &mClientSettingsV2DesktopHandler);
    SetRequestHandler("/v2/settings-compressed/application/PCDesktopClient/bucket/:bucket/:dictionary", &mClientSettingsV2DesktopHandler);
    SetRequestHandler("/v2/settings-compressed/application/PCDesktopClient.zst", &mClientSettingsV2DesktopHandler);
    SetRequestHandler("/v2/settings/application/AndroidApp", &mClientSettingsV2AndroidHandler);
    SetRequestHandler("/v2/settings/application/AndroidApp/bucket/:bucket", &mClientSettingsV2AndroidHandler);
    SetRequestHandler("/v2/settings-compressed/application/AndroidApp/:dictionary", &mClientSettingsV2AndroidHandler);
    SetRequestHandler("/v2/settings-compressed/application/AndroidApp/bucket/:bucket/:dictionary", &mClientSettingsV2AndroidHandler);
    SetRequestHandler("/v2/settings/application/PCStudioApp", &mClientSettingsV2StudioHandler);
    SetRequestHandler("/v2/settings/application/PCStudioApp/bucket/:bucket", &mClientSettingsV2StudioHandler);
    SetRequestHandler("/v2/settings/application/PCStudioAppCJV", &mClientSettingsV2StudioHandler);
    SetRequestHandler("/v2/settings/application/PCStudioAppCJV/bucket/:bucket", &mClientSettingsV2StudioHandler);
    SetRequestHandler("/v2/settings/application/WebClientApp", &mWasmClientHandler, (void *)"settings");
    SetRequestHandler("/v2/settings/application/WebClientApp/bucket/:bucket", &mWasmClientHandler, (void *)"settings");
    SetRequestHandler("/v2/settings/application/MacWebClientApp", &mWasmClientHandler, (void *)"settings");
    SetRequestHandler("/v2/settings/application/MacWebClientApp/bucket/:bucket", &mWasmClientHandler, (void *)"settings");
    SetRequestHandler("/v2/settings/application/WindowsWebClientApp", &mWasmClientHandler, (void *)"settings");
    SetRequestHandler("/v2/settings/application/WindowsWebClientApp/bucket/:bucket", &mWasmClientHandler, (void *)"settings");
    SetRequestHandler("/v2/settings/application/AndroidWebClientApp", &mWasmClientHandler, (void *)"settings");
    SetRequestHandler("/v2/settings/application/AndroidWebClientApp/bucket/:bucket", &mWasmClientHandler, (void *)"settings");
    SetRequestHandler("/v2/settings/application/iOSWebClientApp", &mWasmClientHandler, (void *)"settings");
    SetRequestHandler("/v2/settings/application/iOSWebClientApp/bucket/:bucket", &mWasmClientHandler, (void *)"settings");

    SetRequestHandler("/v2/client-version/WindowsStudio64", &mClientVersionStudioHandler);
    SetRequestHandler("/v2/client-version/WindowsPlayer", &mClientVersionStudioHandler);
    SetRequestHandler("/v2/client-version/WindowsPlayer/channel/:channel", &mClientVersionStudioHandler);
    SetRequestHandler("/studio/pbe", &mStudioPbeHandler);
    SetRequestHandler("/client/pbe", &mTelemetryHandler);
    // Fire-and-forget event sinks the modern app and Studio post to on startup.
    // They only need a 2xx; a 404 here surfaces as an unhandled promise
    // rejection in the app's Lua and can stall the page that triggered it.
    SetRequestHandler("/mobile/pbe", &mTelemetryHandler);
    SetRequestHandler("/timespent/pbe", &mTelemetryHandler);
    SetRequestHandler("/attribution/v1/events/post-authentication", &mTelemetryHandler);
    SetRequestHandler("/experience-signals-ingest/public/v1/events/single", &mTelemetryHandler);

    // Account and policy lookups the app makes before it will render a page.
    // noobWarrior has no opinion on any of them, so each answers with the
    // emptiest body of the right shape rather than a 404.
    SetRequestHandler("/v1/themes/User/:userId", &mAppStubHandler, (void *)R"({"themeType":"Dark"})");
    SetRequestHandler("/v1/reminder", &mAppStubHandler, (void *)R"({})");
    SetRequestHandler("/user-agreements/v1/agreements-resolution/Web", &mAppStubHandler, (void *)R"({"agreements":[]})");
    SetRequestHandler("/maintenance-status/v1/alerts/alert-info", &mAppStubHandler, (void *)R"({"alerts":[]})");
    SetRequestHandler("/product-experimentation-platform/v1/projects/1/values", &mAppStubHandler, (void *)R"({"values":[]})");
    SetRequestHandler("/browser-tracker-api/device/initialize", &mAppStubHandler, (void *)R"({})");
    SetRequestHandler("/user-blocking-api/v1/users/rcc/get-user-blocking-data", &mAppStubHandler,
        (void *)R"({"data":{"blockedUsersListIsComplete":true,"blockedByUsersListIsComplete":true,"reciprocalUserData":[]}})");
    for (const char *path : {"/access-management/v1/feature-access", "/access-management/v1/rcc-user-feature-access",
                             "/access-management/v2/rcc-user-feature-evaluation"})
        SetRequestHandler(path, &mAccessManagementHandler);
    for (const char *path : {"/v1/avatar-inventory", "/v2/search/items/details", "/v1/catalog/items/details",
                             "//v1/catalog/items/details", "/v1/catalog/sponsored-items"})
        SetRequestHandler(path, &mCatalogHandler);
    for (const char *path : {"/v1/users/:userId/friends", "/v1/users/:userId/friends/find", "/v1/users/:userId/friends/online",
                             "/v1/users/:userId/friends/count", "/v1/user/friend-requests/count",
                             "/v1/my/new-friend-requests/count", "/v1/presence/users", "/emu/v1/presence"})
        SetRequestHandler(path, &mFriendsHandler);
    SetRequestHandler("/v1/users/:userId/currency", &mAppStubHandler, (void *)R"({"robux":0})");
    SetRequestHandler("//v1/users/:userId/currency", &mAppStubHandler, (void *)R"({"robux":0})");
    SetRequestHandler("/v1/catalog/metadata", &mAppStubHandler, (void *)R"({})");
    SetRequestHandler("//v1/catalog/metadata", &mAppStubHandler, (void *)R"({})");
    SetRequestHandler("/v2/stream-notifications/unread-count", &mAppStubHandler,
        (void *)R"({"unreadNotifications":0,"statusMessage":null})");
    SetRequestHandler("/v1/messages/unread/count", &mAppStubHandler, (void *)R"({"count":0})");
    // The game page. Votes and media are never stored, and an age recommendation with no summary reads as unrated.
    SetRequestHandler("/v1/games/:universeId/votes/user", &mAppStubHandler,
        (void *)R"({"canVote":false,"userVote":null,"reasonForNotVoteable":"PlayGame"})");
    SetRequestHandler("/v2/games/:universeId/media", &mAppStubHandler, (void *)R"({"data":[]})");
    SetRequestHandler("/virtual-events/v1/universes/:universeId/virtual-events", &mAppStubHandler,
        (void *)R"({"data":[],"nextPageCursor":null})");
    SetRequestHandler("/experience-guidelines-api/experience-guidelines/get-age-recommendation", &mAppStubHandler,
        (void *)R"({"ageRecommendationDetails":{"summary":{}}})");
    SetRequestHandler("/v1.1/Counters/BatchIncrement", &mTelemetryHandler);
    SetRequestHandler("/v1.0/SequenceStatistics/BatchAddToSequencesV2", &mTelemetryHandler);
    SetRequestHandler("/guac-v2/v1/bundles/studio", &mGuacBundlesStudioHandler);
    SetRequestHandler("/guac-v2/v1/bundles/app-policy", &mGuacBundlesStudioHandler);
    SetRequestHandler("/guac-v2/v1/bundles/intl-auth-compliance", &mGuacBundlesStudioHandler);
    SetRequestHandler("/v1/not-approved", &mUserModerationHandler);
    SetRequestHandler("/v2/not-approved", &mUserModerationHandler);

    // Studio uses the voice API both from AvatarChatService in edit mode and from
    // the RCC-side VoiceChatService during a play session.
    SetRequestHandler("/v1/settings", &mVoiceChatHandler);
    SetRequestHandler("/v1/settings/user-opt-in", &mVoiceChatHandler);
    SetRequestHandler("/v1/settings/user-opt-in/avatarvideo", &mVoiceChatHandler);
    SetRequestHandler("/v1/settings/universe/:universeId", &mVoiceChatHandler);
    SetRequestHandler("/v1/settings/universe/avatarvideo/:universeId", &mVoiceChatHandler);
    SetRequestHandler("/v1/settings/verify/show-overlay", &mVoiceChatHandler);
    SetRequestHandler("/v1/settings/verify/show-age-verification-overlay/:universeId", &mVoiceChatHandler);
    SetRequestHandler("/v1/settings/record-user-seen-avatar-video-upsell-modal", &mVoiceChatHandler);
    SetRequestHandler("/v1/settings/record-user-seen-upsell-modal", &mVoiceChatHandler);
    SetRequestHandler("/v2/rccsettings/universe", &mVoiceChatHandler);
    SetRequestHandler("/v4/turn/all-regions", &mVoiceChatHandler);
    SetRequestHandler("/v4/turn/all-regions/", &mVoiceChatHandler);
    SetRequestHandler("/v2/rccsettings/user", &mVoiceChatHandler);
    // LocalRCC uses this loopback-only endpoint to obtain short-lived credentials
    // for the TURN address advertised to joining Players.
    SetRequestHandler("/emu/v1/voice/turn-auth", &mVoiceChatHandler);

    // The client connects directly to realtime-signalr.roblox.com/userhub over
    // WebSocket. Keep both slash variants because the engine has emitted each form.
    SetRequestHandler("/userhub", &mSignalRCoreHandler);
    SetRequestHandler("/userhub/", &mSignalRCoreHandler);
    SetRequestHandler("/userhub/negotiate", &mSignalRCoreHandler);

    SetRequestHandler("/signalr/negotiate", &mLegacySignalRHandler);
    SetRequestHandler("/signalr/connect", &mLegacySignalRHandler);
    SetRequestHandler("/signalr/reconnect", &mLegacySignalRHandler);
    SetRequestHandler("/signalr/start", &mLegacySignalRHandler);
    SetRequestHandler("/signalr/abort", &mLegacySignalRHandler);
    SetRequestHandler("/signalr/ping", &mLegacySignalRHandler);
    SetRequestHandler("/notifications/negotiate", &mLegacySignalRHandler);
    SetRequestHandler("/notifications/connect", &mLegacySignalRHandler);
    SetRequestHandler("/notifications/reconnect", &mLegacySignalRHandler);
    SetRequestHandler("/notifications/start", &mLegacySignalRHandler);
    SetRequestHandler("/notifications/abort", &mLegacySignalRHandler);
    SetRequestHandler("/notifications/ping", &mLegacySignalRHandler);

    SetRequestHandler("/v1/clientlog", &mVoiceCallHandler);
    SetRequestHandler("/v1/turn/auth", &mVoiceCallHandler);
    SetRequestHandler("/v1/calls/join", &mVoiceCallHandler);
    SetRequestHandler("/v2/calls/join", &mVoiceCallHandler);
    SetRequestHandler("/v1/calls/leave", &mVoiceCallHandler);
    SetRequestHandler("/v1/calls/:channelId/users", &mVoiceCallHandler);
    SetRequestHandler("/v1/calls/publish/start", &mVoiceCallHandler);
    SetRequestHandler("/v1/calls/publish/trickle", &mVoiceCallHandler);
    SetRequestHandler("/v1/calls/publish/pause", &mVoiceCallHandler);
    SetRequestHandler("/v1/calls/publish/resume", &mVoiceCallHandler);
    SetRequestHandler("/v3/calls/subscriptions/add/start", &mVoiceCallHandler);
    SetRequestHandler("/v3/calls/subscriptions/add/complete", &mVoiceCallHandler);
    SetRequestHandler("/v3/calls/subscriptions/remove/start", &mVoiceCallHandler);
    SetRequestHandler("/v3/calls/subscriptions/remove/complete", &mVoiceCallHandler);
    SetRequestHandler("/v3/calls/subscriptions/trickle", &mVoiceCallHandler);
    SetRequestHandler("/v3/calls/subscriptions/close", &mVoiceCallHandler);

    SetRequestHandler("/Login/Negotiate.ashx", &mNegotiateHandler);
    SetRequestHandler("/login/negotiate.ashx", &mNegotiateHandler);

    SetRequestHandler("/Game/PlaceLauncher.ashx", &mPlaceLauncherHandler);
    SetRequestHandler("/game/placelauncher.ashx", &mPlaceLauncherHandler);

    SetRequestHandler("/Game/Join.ashx", &mJoinScriptJsonHandler);
    SetRequestHandler("/game/join.ashx", &mJoinScriptJsonHandler);

    SetRequestHandler("/gamejoin/v1/join-game", &mGameJoinHandler);
    SetRequestHandler("/v1/join-game", &mGameJoinHandler);
    SetRequestHandler("/gamejoin/v2/join-game", &mGameJoinHandler);
    SetRequestHandler("/v2/join-game", &mGameJoinHandler);
    SetRequestHandler("/gamejoin/v1/join-game-instance", &mGameJoinHandler);
    SetRequestHandler("/v1/join-game-instance", &mGameJoinHandler);
    SetRequestHandler("/gamejoin/v2/join-game-instance", &mGameJoinHandler);
    SetRequestHandler("/v2/join-game-instance", &mGameJoinHandler);
    SetRequestHandler("/v1/games/multiget/thumbnails", &mAppStubHandler, (void *)R"({"data":[]})");
    SetRequestHandler("/universal-app-configuration/v1/behaviors/app-policy/content", &mAppBehaviorsHandler);
    SetRequestHandler("/universal-app-configuration/v1/behaviors/app-patch/content", &mAppBehaviorsHandler);
    SetRequestHandler("/v1/authentication-ticket/redeem", &mAuthTicketRedeemHandler);
    SetRequestHandler("/v1/avatar-rules", &mAvatarRulesHandler);
    SetRequestHandler("/v1/avatar", &mAvatarHandler);
    SetRequestHandler("/v2/avatar/avatar", &mAvatarHandler);
    SetRequestHandler("//v2/avatar/avatar", &mAvatarHandler);
    SetRequestHandler("/v1/users/authenticated/app-launch-info", &mAppLaunchInfoHandler);
    SetRequestHandler("/v1/users/authenticated/roles", &mRolesHandler);
    SetRequestHandler("/v1/locales/user-localization-locus-supported-locales", &mLocalesHandler);
    SetRequestHandler("/v1/games", &mGamesHandler);
    SetRequestHandler("/v1/games/votes", &mGamesHandler, (void *)"votes");
    SetRequestHandler("/v1/game-start-info", &mGameStartInfoHandler);
    SetRequestHandler("/v2/user-channel", &mUserChannelHandler);
    SetRequestHandler("/user-profile-api/v1/user/profiles/get-profiles", &mUserProfilesHandler);
    SetRequestHandler("/v1/games/multiget-place-details", &mPlaceDetailsHandler);
    SetRequestHandler("/v1/games/multiget-playability-status", &mPlaceDetailsHandler);
    SetRequestHandler("/universes/v1/places/:placeId/universe", &mPlaceUniverseHandler);
    SetRequestHandler("/v1/places/:placeId/universe", &mPlaceUniverseHandler);
    for (const char *path : { "/Asset/CharacterFetch.ashx", "/asset/characterfetch.ashx", "/Asset/CharacterFetch.ashx/" })
        SetRequestHandler(path, &mLegacyStudioHandler, (void *)LegacyStudioHandler::Kind::CharacterFetch);
    for (const char *path : { "/Asset/BodyColors.ashx", "/asset/bodycolors.ashx" })
        SetRequestHandler(path, &mLegacyStudioHandler, (void *)LegacyStudioHandler::Kind::BodyColors);
    SetRequestHandler("/universes/get-universe-containing-place", &mLegacyStudioHandler, (void *)LegacyStudioHandler::Kind::UniverseContainingPlace);
    SetRequestHandler("/universes/get-info", &mLegacyStudioHandler, (void *)LegacyStudioHandler::Kind::UniverseInfo);
    SetRequestHandler("/universes/:universeId/cloudeditenabled", &mLegacyStudioHandler, (void *)LegacyStudioHandler::Kind::CloudEditEnabled);
    for (const char *path : { "/game/logout.aspx", "/Game/Logout.aspx" })
        SetRequestHandler(path, &mLegacyStudioHandler, (void *)LegacyStudioHandler::Kind::Logout);
    for (const char *path : { "/GetAllowedSecurityVersions", "/GetAllowedSecurityVersions/" })
        SetRequestHandler(path, &mLegacyStudioHandler, (void *)LegacyStudioHandler::Kind::SecurityVersions);
    for (const char *path : { "/GetAllowedSecurityKeys", "/GetAllowedSecurityKeys/" })
        SetRequestHandler(path, &mLegacyStudioHandler, (void *)LegacyStudioHandler::Kind::SecurityKeys);
    for (const char *path : { "/GetAllowedMD5Hashes", "/GetAllowedMD5Hashes/" })
        SetRequestHandler(path, &mLegacyStudioHandler, (void *)LegacyStudioHandler::Kind::Md5Hashes);
    for (const char *path : { "/game/validate-machine", "/Game/validate-machine" })
        SetRequestHandler(path, &mLegacyStudioHandler, (void *)LegacyStudioHandler::Kind::ValidateMachine);
    // A 2016 game server asks this for each joining player, with a doubled slash.
    for (const char *path : { "/game/players/:userId", "/game/players/:userId/", "//game/players/:userId",
                              "//game/players/:userId/" })
        SetRequestHandler(path, &mAppStubHandler, (void *)R"({"ChatFilter":"blacklist","IsBanned":false})");
    // Checked by a 2016 game server before it spawns a joining player.
    SetRequestHandler("/universes/validate-place-join", &mAppStubHandler, (void *)"true");
    SetRequestHandler("/assets/user-auth/v1/assets/:assetId", &mOpenCloudAssetHandler);
    SetRequestHandler("/assets/v1/assets/:assetId", &mOpenCloudAssetHandler);

    // MarketplaceService:GetProductInfo used the api.roblox.com query endpoint in older scripts.
    // Studio's GetProductInfoV2 path requests the same response shape from economy.roblox.com.
    SetRequestHandler("/marketplace/productinfo", &mMarketplaceProductInfoHandler);
    SetRequestHandler("/marketplace/productInfo", &mMarketplaceProductInfoHandler);
    SetRequestHandler("/v2/assets/:assetId/details", &mMarketplaceProductInfoHandler);

    SetRequestHandler("/v1/search/universes", &mDevelopHandler);
    SetRequestHandler("/v1/gametemplates", &mDevelopHandler);
    SetRequestHandler("/v1/user/groups/canmanage", &mDevelopHandler);
    SetRequestHandler("/v1/user/:userId/canmanage/:placeId", &mDevelopHandler);
    SetRequestHandler("/v1/universes/multiget/teamcreate", &mDevelopHandler);
    SetRequestHandler("/v1/universes/:universeId/configuration", &mDevelopHandler);
    SetRequestHandler("/v2/universes/:universeId/configuration", &mDevelopHandler);

    SetRequestHandler("/toolbox-service/v1/home/:assetType/configuration", &mToolboxServiceHandler);
    SetRequestHandler("/toolbox-service/v1/home/:typeId/section/:sectionName/assets", &mToolboxServiceHandler);
    SetRequestHandler("/toolbox-service/v1/items/details", &mToolboxServiceHandler);
    SetRequestHandler("/toolbox-service/v1/marketplace/:categoryId", &mToolboxServiceHandler);
    SetRequestHandler("/toolbox-service/v1/:category", &mToolboxServiceHandler);
    
    SetRequestHandler("/asset-permissions-api/v1/assets/check-permissions", &mAssetPermissionsHandler);
    SetRequestHandler("/asset-permissions-api/v1/rcc/assets/check-permissions", &mAssetPermissionsHandler);
    SetRequestHandler("/asset-permissions-api/v1/assets/permissions", &mAssetPermissionsHandler);
    SetRequestHandler("/asset-permissions-api/v1/assets/:assetId/permissions", &mAssetPermissionsHandler);
    SetRequestHandler("/asset-permissions-api/v1/universes/:universeId/permissions:copyInto", &mAssetPermissionsHandler);
    SetRequestHandler("/asset-permissions-api/v1/operations/:operationId", &mAssetPermissionsHandler);

    SetRequestHandler("/IDE/Toolbox/Items.aspx", &mIdeToolboxHandler);
    SetRequestHandler("/ide/toolbox/items.aspx", &mIdeToolboxHandler);
    SetRequestHandler("/IDE/Toolbox/Items", &mIdeToolboxHandler);
    SetRequestHandler("/ide/toolbox/items", &mIdeToolboxHandler);
    
    SetRequestHandler("/v1/batch", &mThumbnailHandler);
    SetRequestHandler("/emu-thumbnail", &mThumbnailHandler);
    SetRequestHandler("/discovery-api/omni-recommendation", &mOmniRecHandler);
    SetRequestHandler("/search-api/omni-search", &mOmniSearchHandler);
    SetRequestHandler("/v1/games/sorts", &mGamesSortsHandler);
    SetRequestHandler("/v1/games/list", &mGamesListHandler);
    SetRequestHandler("/v2/avatar/avatar-fetch", &mAvatarFetchHandler);
    SetRequestHandler("/v2/avatar/avatar-fetch/", &mAvatarFetchHandler);
    SetRequestHandler("/v1/avatar-fetch", &mAvatarFetchHandler);
    SetRequestHandler("/v1/avatar-fetch/", &mAvatarFetchHandler);
    SetRequestHandler("/v1.1/avatar-fetch", &mAvatarFetchHandler);
    SetRequestHandler("/v1.1/avatar-fetch/", &mAvatarFetchHandler);

    // Internal: a joining client federates its avatar appearance to the host here (see AvatarOverrideHandler).
    SetRequestHandler("/emu/v1/avatar-override", &mAvatarOverrideHandler);

    SetRequestHandler("/emu/v1/auth-info", &mAuthInfoHandler);
    SetRequestHandler("/emu/v1/session-check", &mSessionCheckHandler);
    SetRequestHandler("/emu/v1/directory", &mGameDirectoryHandler);
    SetRequestHandler("/emu/v1/directory-icon", &mGameDirectoryHandler, (void *)"icon");
    SetRequestHandler("/emu/v1/avatar/mine", &mAvatarSetHandler);
    SetRequestHandler("/emu/v1/avatar/catalog", &mAvatarCatalogHandler);
    SetRequestHandler("/emu/v1/avatar/thumbnail", &mAvatarThumbnailHandler);
    SetRequestHandler("/emu/v1/render/avatar", &mRenderHandler);
    SetRequestHandler("/emu/v1/render/avatar-scene", &mRenderHandler);
    SetRequestHandler("/emu/v1/render/asset", &mRenderHandler);
    SetRequestHandler("/emu/v1/launch/redeem", &mLaunchTicketHandler);
    SetRequestHandler("/emu/v1/place-engine", &mLaunchTicketHandler);

    SetRequestHandler("/universal-app-configuration/v1/behaviors/studio/content", &mUniversalAppConfigStudioHandler);

    SetRequestHandler("/my/settings/json", &mMySettingsJsonHandler);

    SetRequestHandler("/v1/users/authenticated", &mAuthenticatedUserHandler);

    SetRequestHandler("/game/GetCurrentUser.ashx", &mCurrentUserHandler);

    SetRequestHandler("/Login/RequestAuth.ashx", &mRequestAuthHandler);
    SetRequestHandler("/login/RequestAuth.ashx", &mRequestAuthHandler);

    SetRequestHandler("/Game/Edit.ashx", &mStudioEditHandler);
    SetRequestHandler("/game/edit.ashx", &mStudioEditHandler);

    SetRequestHandler("/Thumbs/GameIcon.ashx", &mGameIconHandler);
    SetRequestHandler("/Thumbs/gameicon.ashx", &mGameIconHandler);
    SetRequestHandler("/v1/games/icons", &mGameIconHandler); // home-grid square icons (batch list)
    
    SetRequestHandler("/Data/Upload.ashx", &mDataUploadHandler);
    SetRequestHandler("/data/upload.ashx", &mDataUploadHandler);
    
    SetRequestHandler("/ide/publish/uploadnewasset", &mIdePublishHandler);
    SetRequestHandler("/ide/publish/uploadexistingasset", &mIdePublishHandler);
    SetRequestHandler("/IDE/Publish/UploadNewAsset", &mIdePublishHandler);
    SetRequestHandler("/IDE/Publish/UploadExistingAsset", &mIdePublishHandler);

    SetRequestHandler("/oauth/.well-known/openid-configuration", &mOAuthDiscoveryHandler);
    SetRequestHandler("/oauth/v1/authorize", &mOAuthAuthorizeHandler);
    SetRequestHandler("/oauth/v1/token", &mOAuthTokenHandler);
    SetRequestHandler("/oauth/v1/userinfo", &mOAuthUserInfoHandler);
    SetRequestHandler("/studio-login/v1/login", &mStudioLoginHandler);

    SetRequestHandler("/studio-open-place/v1/openplace", &mStudioOpenPlaceHandler);
    
    SetRequestHandler("/v2/persistence/:universeId/datastores/objects/object/versions/version", &mDataStorePersistenceHandler);
    SetRequestHandler("/v2/persistence/:universeId/datastores/objects/object/versions", &mDataStorePersistenceHandler);
    SetRequestHandler("/v2/persistence/:universeId/datastores/objects/object/increment", &mDataStorePersistenceHandler);
    SetRequestHandler("/v2/persistence/:universeId/datastores/objects/object", &mDataStorePersistenceHandler);
    SetRequestHandler("/v2/persistence/:universeId/datastores/objects", &mDataStorePersistenceHandler);
    SetRequestHandler("/v2/persistence/:universeId/datastores", &mDataStorePersistenceHandler);

    SetRequestHandler("/persistence/getV2", &mDataStorePersistenceHandler);
    SetRequestHandler("/persistence/getv2", &mDataStorePersistenceHandler);
    SetRequestHandler("/persistence/set", &mDataStorePersistenceHandler);
    SetRequestHandler("/persistence/increment", &mDataStorePersistenceHandler);
    SetRequestHandler("/persistence/remove", &mDataStorePersistenceHandler);
    SetRequestHandler("/persistence/getSortedValues", &mDataStorePersistenceHandler);
    SetRequestHandler("/persistence/getsortedvalues", &mDataStorePersistenceHandler);
}

int ServerEmulator::Start(uint16_t port) {
    mEngineDownloadHandler.Resume();
    mAssetHandler.ResumeProxy();
    mMarketplaceProductInfoHandler.ResumeProxy();
    mAuthTicketRedeemHandler.ResumeRedeems();
    mAvatarFetchHandler.ResumeFetches();
    mEmulatorProxy.Resume();
    const int result = HttpServer::Start(port);
    mVoiceChatHandler.StartTurnRelay();
    if (result != 0 && mVolunteerManager)
        mVolunteerManager->Start();
    return result;
}

int ServerEmulator::Stop() {
    mTunnelClient.Disconnect();
    mTunnelHost.StopRoom();
    {
        std::lock_guard lock(mVerifiedVouchersMutex);
        mVerifiedVouchers.clear();
    }

    // Must pause the proxy pools before HttpServer::Stop frees the evhttp, so no in-flight proxy
    // fetch/forward replies to a freed connection.
    if (mVolunteerManager)
        mVolunteerManager->Stop();
    mVoiceChatHandler.StopTurnRelay();
    mEngineDownloadHandler.Pause();
    mAssetHandler.PauseProxy();
    mMarketplaceProductInfoHandler.PauseProxy();
    mAuthTicketRedeemHandler.PauseRedeems();
    mAvatarFetchHandler.PauseFetches();
    mEmulatorProxy.Pause();
    return HttpServer::Stop();
}

void ServerEmulator::PushProxyLayer(const std::string &host, uint16_t port, const std::string &sessionToken) {
    mEmulatorProxy.PushLayer(host, port, sessionToken);
}

bool ServerEmulator::PopProxyLayer() {
    return mEmulatorProxy.PopLayer();
}

void ServerEmulator::RemoveProxyLayer(const std::string &host, uint16_t port) {
    mEmulatorProxy.RemoveLayer(host, port);
}

void ServerEmulator::RegisterTunneledPeerPort(uint16_t port) {
    const auto now = std::chrono::steady_clock::now();
    std::erase_if(mTunnelPorts, [now](const auto &entry) { return entry.second <= now; });
    mTunnelPorts[port] = std::chrono::steady_clock::time_point::max();
}

void ServerEmulator::UnregisterTunneledPeerPort(uint16_t port) {
    // Keep a brief grace window in case an evhttp request on the just-closed loopback socket
    // is still queued on the event loop, without holding ephemeral ports long enough to collide
    // with reused OS ports.
    mTunnelPorts[port] = std::chrono::steady_clock::now() + std::chrono::seconds(2);
}

bool ServerEmulator::IsTrustedLoopback(evhttp_request *req) const {
    auto *connection = evhttp_request_get_connection(req);
    if (!connection)
        return false;
    const char *address = nullptr;
    uint16_t port{};
    evhttp_connection_get_peer(connection, &address, &port);
    auto found = mTunnelPorts.find(port);
    return address && *address && IsLoopbackOrEmpty(address) &&
        (found == mTunnelPorts.end() || found->second <= std::chrono::steady_clock::now());
}

std::optional<uint16_t> ServerEmulator::GetActiveTunnelUdpPort(uint16_t tcpPort) const {
    return mTunnelClient.UdpPort(tcpPort);
}

void ServerEmulator::ClearProxyLayers(bool preserveTunnel) {
    if (!preserveTunnel)
        mTunnelClient.Disconnect();
    mEmulatorProxy.ClearLayers();
    // The joined place belongs to the join those layers represented, so it dies with them.
    SetJoinedPlaceId(std::nullopt);
}

void ServerEmulator::SetJoinedPlaceId(std::optional<int64_t> placeId) {
    std::lock_guard lock(mJoinedPlaceMutex);
    mJoinedPlaceId = (placeId.has_value() && placeId.value() > 0) ? placeId : std::nullopt;
}

std::optional<int64_t> ServerEmulator::GetJoinedPlaceId() const {
    std::lock_guard lock(mJoinedPlaceMutex);
    return mJoinedPlaceId;
}

std::vector<std::pair<std::string, uint16_t>> ServerEmulator::GetProxyLayers() const {
    std::vector<std::pair<std::string, uint16_t>> out;
    for (const auto &layer : mEmulatorProxy.GetLayers())
        out.emplace_back(layer.Host, layer.Port);
    return out;
}

bool ServerEmulator::TryProxyRequest(evhttp_request *req, std::function<void(evhttp_request *)> localFallback,
                                     EmulatorProxy::ResponseTransform responseTransform,
                                     EmulatorProxy::LayerPolicy layerPolicy) {
    // An inbound peer must not borrow this machine's session with another host.
    if (!IsTrustedLoopback(req))
        return false;
    return mEmulatorProxy.TryProxy(req, std::move(localFallback),
                                   std::move(responseTransform), layerPolicy);
}

void ServerEmulator::SetAvatarOverride(int64_t userId, const std::string &avatarFetchJson) {
    static constexpr size_t kMaxOverrideEntries = 4096;
    std::lock_guard lock(mAvatarOverridesMutex);
    if (mAvatarOverrides.size() >= kMaxOverrideEntries && !mAvatarOverrides.count(userId))
        return; // bound memory against a flood of new-user overrides
    mAvatarOverrides[userId] = avatarFetchJson;
    mCore->Out(mLogName, "Stored federated avatar override for userId={} ({} bytes)", userId, avatarFetchJson.size());
}

std::optional<std::string> ServerEmulator::GetAvatarOverride(int64_t userId) const {
    std::lock_guard lock(mAvatarOverridesMutex);
    if (auto it = mAvatarOverrides.find(userId); it != mAvatarOverrides.end())
        return it->second;
    return std::nullopt;
}

void ServerEmulator::ClearAvatarOverrides() {
    std::lock_guard lock(mAvatarOverridesMutex);
    mAvatarOverrides.clear();
}

void ServerEmulator::SetFederatedAvatarSource(int64_t userId, const std::string &sourceUrl, const std::string &baseUrl) {
    if (sourceUrl.empty())
        return;
    static constexpr size_t kMaxEntries = 4096;
    std::lock_guard lock(mFederatedAvatarsMutex);
    if (mFederatedAvatars.size() >= kMaxEntries && !mFederatedAvatars.count(userId))
        return;
    mFederatedAvatars[userId] = { sourceUrl, baseUrl, "" }; // fresh source: drop any stale cached body
}

bool ServerEmulator::HasFederatedOrigins() const {
    {
        std::lock_guard lock(mRemoteGamesMutex);
        if (!mPrimaryAssetUrl.empty())
            return true;
    }
    std::lock_guard lock(mFederatedAvatarsMutex);
    for (const auto &[uid, fa] : mFederatedAvatars) {
        if (!fa.BaseUrl.empty())
            return true;
    }
    return false;
}

bool ServerEmulator::TryFetchFederatedAsset(int64_t id, std::vector<unsigned char> *dataOut, std::string *hashOut) {
    // Where joined federated players' worn items live (their home masters, deduped), and your own primary
    // account's. A miss on a worn item (or a mesh/texture the engine fetches for it) is served from one of these.
    std::vector<std::string> origins;
    {
        std::lock_guard lock(mFederatedAvatarsMutex);
        for (const auto &[uid, fa] : mFederatedAvatars) {
            const std::string prefix = fa.BaseUrl + "/fed/v1/asset?id=";
            if (!fa.BaseUrl.empty() && std::find(origins.begin(), origins.end(), prefix) == origins.end())
                origins.push_back(prefix);
        }
    }
    {
        std::lock_guard lock(mRemoteGamesMutex);
        if (!mPrimaryAssetUrl.empty() && std::find(origins.begin(), origins.end(), mPrimaryAssetUrl) == origins.end())
            origins.push_back(mPrimaryAssetUrl);
    }
    if (origins.empty())
        return false;

    for (const std::string &base : origins) {
        // A primary emulator may be this very server. A miss must not
        // enqueue another proxy job that waits on the original fetch.
        cpr::Response res = cpr::Get(cpr::Url{base + std::to_string(id) + "&localOnly=true"},
                                     cpr::Timeout{std::chrono::milliseconds(3000)}, cpr::VerifySsl{false});
        if (res.error.code != cpr::ErrorCode::OK || res.status_code >= 400 || res.text.empty())
            continue;
        std::vector<unsigned char> bytes(res.text.begin(), res.text.end());
        GetCore()->GetEmuDbManager()->CacheAssetInTemporary(id, bytes); // so the next fetch is local
        if (dataOut) *dataOut = std::move(bytes);
        if (hashOut) hashOut->clear();
        mCore->Out(mLogName, "Fetched federated asset {} from {}", id, base);
        return true;
    }
    return false;
}

std::optional<std::string> ServerEmulator::PeekFederatedAvatar(int64_t userId) const {
    std::lock_guard lock(mFederatedAvatarsMutex);
    auto it = mFederatedAvatars.find(userId);
    if (it == mFederatedAvatars.end() || it->second.CachedJson.empty())
        return std::nullopt;
    return it->second.CachedJson;
}

bool ServerEmulator::IsFederatedJoiner(int64_t userId) const {
    std::lock_guard lock(mFederatedAvatarsMutex);
    return mFederatedAvatars.find(userId) != mFederatedAvatars.end();
}

std::optional<std::string> ServerEmulator::GetFederatedAvatar(int64_t userId) {
    std::string sourceUrl;
    {
        std::lock_guard lock(mFederatedAvatarsMutex);
        auto it = mFederatedAvatars.find(userId);
        if (it == mFederatedAvatars.end())
            return std::nullopt; // not a federated joiner
        if (!it->second.CachedJson.empty())
            return it->second.CachedJson;
        sourceUrl = it->second.SourceUrl;
    }
    // Pull the avatar from the home master once, then cache it. Fetched outside the lock.
    cpr::Response res = cpr::Get(cpr::Url{sourceUrl}, cpr::Timeout{std::chrono::milliseconds(5000)},
                                 cpr::VerifySsl{false});
    if (res.error.code != cpr::ErrorCode::OK || res.status_code >= 400 || res.text.empty())
        return std::nullopt; // fall through to the local default avatar
    std::lock_guard lock(mFederatedAvatarsMutex);
    if (auto it = mFederatedAvatars.find(userId); it != mFederatedAvatars.end())
        it->second.CachedJson = res.text;
    return res.text;
}

bool ServerEmulator::BindFederatedHandle(int64_t userId, const std::string &handle) {
    static constexpr size_t kMaxEntries = 4096;
    std::lock_guard lock(mFederatedHandlesMutex);
    if (auto it = mFederatedHandles.find(userId); it != mFederatedHandles.end())
        return it->second == handle; // an id must always resolve to the same handle
    if (mFederatedHandles.size() >= kMaxEntries)
        return true; // never refuse a join just because the guard table filled up
    mFederatedHandles[userId] = handle;
    return true;
}

void ServerEmulator::SetCurrentLaunchUser(const AuthUtil::SessionUser &user) {
    std::lock_guard lock(mCurrentLaunchUserMutex);
    mCurrentLaunchUser = user;
}

std::optional<AuthUtil::SessionUser> ServerEmulator::GetCurrentLaunchUser() const {
    std::lock_guard lock(mCurrentLaunchUserMutex);
    return mCurrentLaunchUser;
}

void ServerEmulator::SetCurrentLaunchEra(int era) {
    std::lock_guard lock(mCurrentLaunchUserMutex);
    mCurrentLaunchEra = era;
}

int ServerEmulator::GetCurrentLaunchEra() const {
    std::lock_guard lock(mCurrentLaunchUserMutex);
    return mCurrentLaunchEra;
}

std::optional<AuthUtil::SessionUser> ServerEmulator::ResolveJoiningUser(evhttp_request *req) {
    if (IsTrustedLoopback(req)) {
        if (auto launchUser = GetCurrentLaunchUser())
            return launchUser;
    }

    const char *cookie = evhttp_find_header(evhttp_request_get_input_headers(req), "Cookie");
    std::string session = AuthUtil::ExtractCookieValue(cookie, ".ROBLOSECURITY");

    // A remote joiner from a federated master forwards a voucher instead of a local session token.
    if (session.rfind("fedvoucher.", 0) == 0)
        return ResolveFederatedVoucher(session);

    EmuDb *master = mCore->GetEmuDbManager()->GetMasterDatabase();
    Registry *reg = mCore->GetRegistry();
    int64_t ttlSeconds = reg != nullptr
        ? reg->GetKeyValue<int64_t>("emu.auth.session_ttl_days").value_or(30) * 86400
        : 0;
    return AuthUtil::ResolveSessionUser(master, session, ttlSeconds);
}

std::optional<AuthUtil::SessionUser> ServerEmulator::ResolveFederatedVoucher(const std::string &cookieValue) {
    Registry *reg = mCore->GetRegistry();
    if (reg == nullptr)
        return std::nullopt;
    if (reg->GetKeyValue<std::string>("emu.auth.type").value_or("master") != "slave")
        return std::nullopt;
    std::string masterUrl = reg->GetKeyValue<std::string>("emu.auth.master").value_or("");
    if (masterUrl.empty())
        return std::nullopt;
    while (masterUrl.back() == '/')
        masterUrl.pop_back();
    // Our master accepts our own users always; only foreign federated masters are gated by this flag.
    bool allowForeign = reg->GetKeyValue<bool>("emu.auth.federated_login").value_or(true);

    // Master servers mark each join voucher single-use on the first /v1/join/verify-federated call,
    // while a single client join sends that same cookie across waiting polls, Join.ashx, and voice.
    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard lock(mVerifiedVouchersMutex);
        std::erase_if(mVerifiedVouchers, [now](const auto &entry) { return entry.second.ExpiresAt <= now; });
        if (auto it = mVerifiedVouchers.find(cookieValue); it != mVerifiedVouchers.end()) {
            if (it->second.MasterUrl == masterUrl && (allowForeign || it->second.IsLocal))
                return it->second.User;
        }
    }

    // cookieValue = "fedvoucher.<b64url identity>.<actionId>.<b64url body>.<signature hex>"
    std::vector<std::string> parts;
    size_t start = 0;
    for (size_t dot = cookieValue.find('.'); dot != std::string::npos; dot = cookieValue.find('.', start)) {
        parts.push_back(cookieValue.substr(start, dot - start));
        start = dot + 1;
    }
    parts.push_back(cookieValue.substr(start));
    // 5 = signed (current); 4 = legacy unsigned, forwarded so the master returns a clear rejection.
    if (parts.size() != 5 && parts.size() != 4) {
        mCore->Out("ResolveFederatedVoucher", "Malformed voucher ({} segments, expected 5)", parts.size());
        return std::nullopt;
    }

    std::optional<std::string> identity = AuthUtil::Base64UrlDecode(parts[1]);
    std::optional<std::string> body = AuthUtil::Base64UrlDecode(parts[3]);
    if (!identity || !body) {
        mCore->Out("ResolveFederatedVoucher", "Voucher identity/body failed to base64url-decode");
        return std::nullopt;
    }

    json payload;
    payload["identity"] = *identity;
    payload["actionId"] = parts[2];
    payload["body"] = *body;
    payload["signature"] = parts.size() == 5 ? parts[4] : "";
    payload["allowForeign"] = allowForeign;

    cpr::Response res = cpr::Post(
        cpr::Url{masterUrl + "/v1/join/verify-federated"},
        cpr::Header{{"Content-Type", "application/json"}},
        cpr::Body{payload.dump()},
        cpr::Timeout{std::chrono::milliseconds(5000)},
        cpr::VerifySsl{false});
    if (res.error.code != cpr::ErrorCode::OK || res.status_code >= 400) {
        std::string reason;
        try { reason = json::parse(res.text).value("Error", ""); } catch (...) {}
        mCore->Out("ResolveFederatedVoucher", "Master {} refused {} (HTTP {}{}): {}", masterUrl,
            identity.value_or("?"), static_cast<long>(res.status_code),
            res.error.code != cpr::ErrorCode::OK ? " / network error" : "",
            reason.empty() ? res.error.message : reason);
        return std::nullopt;
    }

    try {
        json j = json::parse(res.text);
        if (!j.value("ok", false) || !j.contains("user")) {
            mCore->Out("ResolveFederatedVoucher", "Master {} did not confirm {}: {}", masterUrl,
                identity.value_or("?"), j.value("Error", "no user in response"));
            return std::nullopt;
        }
        const json &u = j["user"];
        AuthUtil::SessionUser user;
        // id arrives as a string (full-precision OnlineUserId) but tolerate a JSON number too.
        if (const json &idVal = u.value("id", json()); idVal.is_string()) {
            const std::string &s = idVal.get_ref<const std::string &>();
            std::from_chars(s.data(), s.data() + s.size(), user.id);
        } else if (idVal.is_number_integer()) {
            user.id = idVal.get<int64_t>();
        } else if (idVal.is_number_float()) {
            user.id = static_cast<int64_t>(idVal.get<double>());
        }
        user.name = u.value("name", "");
        user.displayName = u.value("displayName", "");
        if (user.displayName.empty())
            user.displayName = user.name;
        user.isFederated = true;
        if (user.id <= 0 || user.name.empty())
            return std::nullopt;

        // Reject if this OnlineUserId is already held by a different handle this run (identity collision).
        if (!BindFederatedHandle(user.id, user.name)) {
            mCore->Out("ServerEmulator", "Refused federated join: OnlineUserId {} already bound to a different handle (got \"{}\")",
                user.id, user.name);
            return std::nullopt;
        }

        // Remember where to pull this user's avatar from their home master, so AvatarFetchHandler can
        // serve it instead of the local default. When the home master IS our own master, prefer the URL we
        // already reached it at (masterUrl == emu.auth.master) over its self-reported homeBaseUrl, which may
        // be unset/misconfigured (e.g. an identity-only domain like "a" that isn't a reachable host).
        const bool isLocal = u.value("isLocal", false);
        std::string avatarBase = isLocal ? masterUrl : u.value("homeBaseUrl", "");
        while (!avatarBase.empty() && avatarBase.back() == '/')
            avatarBase.pop_back();
        if (!avatarBase.empty())
            SetFederatedAvatarSource(user.id, avatarBase + "/fed/v1/avatar?handle=" + cpr::util::urlEncode(user.name), avatarBase);

        {
            static constexpr size_t kMaxCachedVouchers = 256;
            static constexpr auto kVoucherCacheTtl = std::chrono::minutes(30);
            const auto cacheNow = std::chrono::steady_clock::now();
            std::lock_guard lock(mVerifiedVouchersMutex);
            std::erase_if(mVerifiedVouchers, [cacheNow](const auto &entry) { return entry.second.ExpiresAt <= cacheNow; });
            if (mVerifiedVouchers.size() >= kMaxCachedVouchers) {
                auto oldest = std::min_element(mVerifiedVouchers.begin(), mVerifiedVouchers.end(),
                    [](const auto &a, const auto &b) { return a.second.ExpiresAt < b.second.ExpiresAt; });
                if (oldest != mVerifiedVouchers.end())
                    mVerifiedVouchers.erase(oldest);
            }
            mVerifiedVouchers[cookieValue] = VerifiedVoucher{user, masterUrl, isLocal, cacheNow + kVoucherCacheTtl};
        }
        return user;
    } catch (json::exception &) {
        return std::nullopt;
    }
}

void ServerEmulator::SetActiveEditDbFile(const std::string &dbFileName) {
    std::lock_guard lock(mActiveEditDbMutex);
    mActiveEditDbFile = dbFileName;
}

std::string ServerEmulator::GetActiveEditDbFile() const {
    std::lock_guard lock(mActiveEditDbMutex);
    return mActiveEditDbFile;
}

void ServerEmulator::SetActiveEditPlaceId(int64_t placeId) {
    std::lock_guard lock(mActiveEditDbMutex);
    mActiveEditPlaceId = placeId > 0 ? std::optional<int64_t>(placeId) : std::nullopt;
}

std::optional<int64_t> ServerEmulator::GetActiveEditPlaceId() const {
    std::lock_guard lock(mActiveEditDbMutex);
    return mActiveEditPlaceId;
}

std::optional<int64_t> ServerEmulator::GetCurrentPlaceId() const {
    // game servers know exactly what place is running so just base it off that
    std::vector<RunningInstance> instances = GetRunningInstances();
    const RunningInstance *best = nullptr;
    for (const auto &inst : instances) {
        if (!inst.PlaceId.has_value() || inst.PlaceId.value() <= 0)
            continue;
        if (best == nullptr) {
            best = &inst;
            continue;
        }

        bool instIsServer = inst.Side == EngineSide::Server;
        bool bestIsServer = best->Side == EngineSide::Server;
        if (instIsServer != bestIsServer) {
            if (instIsServer)
                best = &inst;
        } else if (inst.FirstSeen > best->FirstSeen) {
            best = &inst;
        }
    }
    if (best != nullptr && best->Side == EngineSide::Server)
        return best->PlaceId;

    // if no game server is running then check if we are joined to a remote host and base it off that instead.
    if (std::optional<int64_t> joined = GetJoinedPlaceId())
        return joined;

    if (best != nullptr)
        return best->PlaceId;

    // nothing is playing so just check the place Studio has open for editing
    for (const auto &inst : instances)
        if (inst.Side != EngineSide::Studio)
            return std::nullopt;
    return GetActiveEditPlaceId();
}

void ServerEmulator::SetMode(Mode mode) {
}

ServerEmulator::Mode ServerEmulator::GetMode() {
    return mMode;
}

void ServerEmulator::SweepStaleInstancesLocked() {
    const bool hadInstances = !mInstances.empty();
    time_t now = std::time(nullptr);
    auto it = std::remove_if(mInstances.begin(), mInstances.end(),
        [&](const RunningInstance &inst) {
            bool stale = inst.LastSeen > 0 && (now - inst.LastSeen) > kStaleInstanceThresholdSecs;
#if defined(_WIN32)
            if (stale && IsVerifiedLocalInstance(inst) && inst.ProcessStartToken.has_value()) {
                std::optional<uint64_t> liveToken = GetLiveLocalProcessStartToken(inst.Pid);
                if (liveToken.has_value() && liveToken.value() == inst.ProcessStartToken.value())
                    return false;
            }
#endif
            if (stale)
                mCore->Out(mLogName, "Reaping stale instance pid={} side={} (last seen {}s ago)",
                    inst.Pid, EngineSideAsString(inst.Side), static_cast<long long>(now - inst.LastSeen));
            return stale;
        });
    mInstances.erase(it, mInstances.end());

    // Clear-when-empty eviction: once the last game instance is gone, the scratch db's materialized
    // (federated player) assets exist only to serve a running game, so drop them instead of leaking RAM.
    if (hadInstances && mInstances.empty())
        if (Core *core = GetCore())
            if (EmuDbManager *mgr = core->GetEmuDbManager())
                mgr->ClearTemporaryDatabase();
}

void ServerEmulator::RegisterInstance(const RunningInstance &instance) {
    std::lock_guard lock(mInstancesMutex);
    SweepStaleInstancesLocked();
    time_t now = std::time(nullptr);
    RunningInstance copy = instance;
#if defined(_WIN32)
    if (IsVerifiedLocalInstance(copy))
        copy.ProcessStartToken = GetLiveLocalProcessStartToken(copy.Pid);
#endif
    for (auto &existing : mInstances) {
        if (existing.Pid == copy.Pid) {
#if defined(_WIN32)
            // A transient query failure must not erase an identity captured earlier. It still
            // cannot extend a lease while access is denied: the sweep requires a fresh live token.
            if (IsVerifiedLocalInstance(existing) && IsVerifiedLocalInstance(copy)
                && !copy.ProcessStartToken.has_value())
                copy.ProcessStartToken = existing.ProcessStartToken;
#endif
            bool sameProcess = existing.ProcessStartToken.has_value()
                && copy.ProcessStartToken.has_value()
                && existing.ProcessStartToken.value() == copy.ProcessStartToken.value();
            time_t firstSeen = sameProcess ? existing.FirstSeen : now;
            if (sameProcess && !copy.PlayerIds.has_value()) {
                copy.PlayerIds = existing.PlayerIds;
                copy.LastOccupied = existing.LastOccupied;
            }
            existing = copy;
            existing.FirstSeen = firstSeen;
            existing.LastSeen = now;
            return;
        }
    }
    if (copy.FirstSeen == 0) copy.FirstSeen = now;
    copy.LastSeen = now;
    mInstances.push_back(copy);
    mCore->Out(mLogName, "Registered instance pid={} side={} version={}",
        copy.Pid, EngineSideAsString(copy.Side), copy.Version);
}

void ServerEmulator::UnregisterInstance(int pid) {
    std::lock_guard lock(mInstancesMutex);
    SweepStaleInstancesLocked();
    auto it = std::find_if(mInstances.begin(), mInstances.end(),
        [pid](const RunningInstance &i) { return i.Pid == pid; });
    if (it != mInstances.end()) {
        mCore->Out(mLogName, "Unregistered instance pid={} side={}", it->Pid, EngineSideAsString(it->Side));
        mInstances.erase(it);
    }
}

bool ServerEmulator::TouchInstance(int pid) {
    std::lock_guard lock(mInstancesMutex);
    SweepStaleInstancesLocked();
    auto it = std::find_if(mInstances.begin(), mInstances.end(),
        [pid](const RunningInstance &i) { return i.Pid == pid; });
    if (it == mInstances.end())
        return false;
    it->LastSeen = std::time(nullptr);
    return true;
}

std::vector<RunningInstance> ServerEmulator::GetRunningInstances() const {
    std::lock_guard lock(mInstancesMutex);
    const_cast<ServerEmulator*>(this)->SweepStaleInstancesLocked();
    return mInstances;
}

std::vector<RunningInstance> ServerEmulator::GetRunningGameServers() const {
    std::lock_guard lock(mInstancesMutex);
    const_cast<ServerEmulator*>(this)->SweepStaleInstancesLocked();
    std::vector<RunningInstance> servers;
    for (const auto &inst : mInstances) {
        if (inst.Side == EngineSide::Server)
            servers.push_back(inst);
    }
    return servers;
}

const std::string &ServerEmulator::GetInstanceId() const {
    return mInstanceId;
}

void ServerEmulator::SetLaunchedStudioVersion(const std::string &version, const std::string &hash) {
    std::lock_guard lock(mLaunchedStudioMutex);
    mLaunchedStudioVersion = version;
    mLaunchedStudioHash = hash;
}

std::pair<std::string, std::string> ServerEmulator::GetLaunchedStudioVersion() const {
    std::lock_guard lock(mLaunchedStudioMutex);
    return { mLaunchedStudioVersion, mLaunchedStudioHash };
}

namespace {
std::mutex gPublicIpMtx;
std::string gPublicIp; // last successfully detected WAN IP
time_t gPublicIpFetchedAt = 0;
std::atomic<bool> gPublicIpFetching{false};

std::string DetectPublicIpBlocking() {
    cpr::Session session;
    session.SetUrl(cpr::Url{"https://api.ipify.org"});
    session.SetTimeout(cpr::Timeout{ 3000 });
    curl_easy_setopt(session.GetCurlHolder()->handle, CURLOPT_SSL_OPTIONS, (long)CURLSSLOPT_NATIVE_CA);
    cpr::Response r = session.Get();
    if (r.error.code != cpr::ErrorCode::OK || r.status_code != 200)
        return "";
    std::string ip = r.text;
    ip.erase(0, ip.find_first_not_of(" \t\r\n"));
    if (auto end = ip.find_last_not_of(" \t\r\n"); end != std::string::npos)
        ip.erase(end + 1);
    return ip;
}

std::string CachedPublicIp() {
    std::string current;
    bool needRefresh;
    {
        std::lock_guard<std::mutex> lock(gPublicIpMtx);
        current = gPublicIp;
        needRefresh = gPublicIp.empty() || std::time(nullptr) - gPublicIpFetchedAt > 3600;
    }
    if (needRefresh && !gPublicIpFetching.exchange(true)) {
        std::thread([] {
            std::string detected = DetectPublicIpBlocking();
            if (!detected.empty()) {
                std::lock_guard<std::mutex> lock(gPublicIpMtx);
                gPublicIp = detected;
                gPublicIpFetchedAt = std::time(nullptr);
            }
            gPublicIpFetching = false;
        }).detach();
    }
    return current;
}
}

std::string ServerEmulator::ResolveAdvertisedAddress(
    const std::string &localAddr, bool waitForDetection) {
    std::string advertised = mCore->GetRegistry()
        ->GetKeyValue<std::string>("emu.public_ip").value_or("");
    if (advertised.empty() && waitForDetection) {
        advertised = DetectPublicIpBlocking();
        if (!advertised.empty()) {
            std::lock_guard<std::mutex> lock(gPublicIpMtx);
            gPublicIp = advertised;
            gPublicIpFetchedAt = std::time(nullptr);
        }
    }
    if (advertised.empty()) advertised = CachedPublicIp();
    if (advertised.empty()) advertised = localAddr;
    return advertised;
}

void ServerEmulator::StartAnnouncer() {
    if (mAnnouncerRunning.exchange(true))
        return;
    mAnnouncerThread = std::thread(&ServerEmulator::AnnouncerLoop, this);
}

void ServerEmulator::StopAnnouncer() {
    {
        std::lock_guard lock(mAnnouncerMutex);
        if (!mAnnouncerRunning)
            return;
        mAnnouncerRunning = false;
    }
    mAnnouncerCv.notify_all();
    if (mAnnouncerThread.joinable())
        mAnnouncerThread.join();

    // Best-effort farewell so we drop off the master list promptly instead of
    // waiting for the master's stale-server sweep.
    if (mAnnouncedToMaster || mPublishedDirectory) {
        const MasterAnnounce settings = ReadMasterAnnounce();
        if (mAnnouncedToMaster)
            SendMasterPing("Goodbye", settings);
        if (mPublishedDirectory)
            SendGameDirectoryGoodbye(settings);
        mAnnouncedToMaster = false;
        mPublishedDirectory = false;
    }
}

std::optional<ServerEmulator::PublicEndpoint> ServerEmulator::ParsePublicEndpoint(const std::string &publicUrl) {
    auto trim = [](std::string_view sv) -> std::string_view {
        while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front())))
            sv.remove_prefix(1);
        while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back())))
            sv.remove_suffix(1);
        return sv;
    };

    std::string_view s = trim(publicUrl);
    if (s.empty())
        return std::nullopt;

    uint16_t defaultPort = 443;
    if (const size_t schemePos = s.find("://"); schemePos != std::string_view::npos) {
        std::string scheme(s.substr(0, schemePos));
        std::transform(scheme.begin(), scheme.end(), scheme.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (scheme == "http")
            defaultPort = 80;
        else if (scheme == "https")
            defaultPort = 443;
        else
            return std::nullopt;
        s.remove_prefix(schemePos + 3);
    }

    if (const size_t cut = s.find_first_of("/?#"); cut != std::string_view::npos)
        s = s.substr(0, cut);
    if (const size_t at = s.rfind('@'); at != std::string_view::npos)
        s.remove_prefix(at + 1);
    s = trim(s);
    if (s.empty())
        return std::nullopt;

    std::string host;
    std::string_view portStr;
    if (s.front() == '[') {
        const size_t close = s.find(']');
        if (close == std::string_view::npos || close <= 1)
            return std::nullopt;
        host.assign(s.substr(0, close + 1));
        std::string_view rest = s.substr(close + 1);
        if (!rest.empty()) {
            if (rest.front() != ':')
                return std::nullopt;
            portStr = rest.substr(1);
        }
    } else {
        const size_t colon = s.rfind(':');
        if (colon != std::string_view::npos && s.find(':') == colon) {
            host.assign(s.substr(0, colon));
            portStr = s.substr(colon + 1);
        } else {
            host.assign(s);
        }
    }

    if (host.empty() || host.size() > 253)
        return std::nullopt;
    for (unsigned char c : host) {
        if (std::isspace(c) || c == '/' || c == '?' || c == '#')
            return std::nullopt;
    }

    uint16_t port = defaultPort;
    if (!portStr.empty()) {
        uint32_t parsed = 0;
        for (unsigned char c : portStr) {
            if (!std::isdigit(c))
                return std::nullopt;
            parsed = parsed * 10 + static_cast<uint32_t>(c - '0');
            if (parsed > 65535)
                return std::nullopt;
        }
        if (parsed == 0)
            return std::nullopt;
        port = static_cast<uint16_t>(parsed);
    }

    return PublicEndpoint{std::move(host), port};
}

ServerEmulator::MasterAnnounce ServerEmulator::ReadMasterAnnounce() {
    MasterAnnounce settings;
    Registry* reg = mCore->GetRegistry();
    if (reg == nullptr)
        return settings;
    settings.Enabled = reg->GetKeyValue<bool>("emu.master.announce").value_or(false);
    settings.Url = reg->GetKeyValue<std::string>("emu.auth.master").value_or("");
    settings.Port = static_cast<uint16_t>(reg->GetKeyValue<int>("emu.https_port").value_or(53640));
    if (auto endpoint = ParsePublicEndpoint(reg->GetKeyValue<std::string>("emu.public_url").value_or(""))) {
        settings.PublicHost = std::move(endpoint->Host);
        settings.PublicPort = endpoint->Port;
    }
    settings.Name = reg->GetKeyValue<std::string>("emu.branding.title").value_or("noobWarrior Server Emulator");
    settings.PrimaryUrl = reg->GetKeyValue<std::string>("emu.primary_server").value_or("");
    // Some masters only list servers from signed-in hosts.
    if (Account *account = mCore->GetMasterKeychain()->FindAccountByUrl(settings.Url); account != nullptr)
        settings.Cookie = ".ROBLOSECURITY=" + account->Token;
    return settings;
}

void ServerEmulator::AnnouncerLoop() {
    while (true) {
        {
            std::unique_lock lock(mAnnouncerMutex);
            mAnnouncerCv.wait_for(lock, std::chrono::seconds(kAnnounceIntervalSecs),
                [this] { return !mAnnouncerRunning.load() || mPrimaryRefreshRequested.load(); });
            if (!mAnnouncerRunning)
                return;
        }

        // The registry is Lua, so read it on the event loop. Reading it here crashed the app.
        auto promise = std::make_shared<std::promise<MasterAnnounce>>();
        std::future<MasterAnnounce> future = promise->get_future();
        mCore->RunOnEventLoop([this, promise] { promise->set_value(ReadMasterAnnounce()); });
        if (future.wait_for(std::chrono::seconds(2)) != std::future_status::ready)
            continue;
        const MasterAnnounce settings = future.get();
        const auto now = std::chrono::steady_clock::now();
        if (settings.PrimaryUrl.empty()) {
            mPrimaryRefreshRequested = false;
            if (mLastRemoteRefresh.has_value()) {
                std::lock_guard lock(mRemoteGamesMutex);
                mRemoteGames.clear();
                mRemoteGameIcons.clear();
                mPrimaryIsEmulator = false;
                mPrimaryAccount.reset();
                mPrimaryFriends.clear();
                mPrimaryAvatarJson.clear();
                mPrimaryAssetUrl.clear();
                mPrimaryHeadshotOwner.clear();
                mPrimaryHeadshots.clear();
                mLastRemoteRefresh.reset();
            }
        } else if (mPrimaryRefreshRequested.exchange(false) || !mLastRemoteRefresh.has_value()
                   || now - *mLastRemoteRefresh >= std::chrono::seconds(kRemoteRefreshSecs)) {
            mLastRemoteRefresh = now;
            RefreshRemoteGames(settings);
        }

        if (!settings.Enabled || settings.Url.empty()) {
            // If announcing was just turned off while we were live, say Goodbye once.
            if (mAnnouncedToMaster) {
                SendMasterPing("Goodbye", settings);
                mAnnouncedToMaster = false;
            }
            if (mPublishedDirectory) {
                SendGameDirectoryGoodbye(settings);
                mPublishedDirectory = false;
            }
            continue;
        }

        bool hasServers = !GetRunningGameServers().empty();
        if (hasServers) {
            SendMasterPing(mAnnouncedToMaster ? "Heartbeat" : "Hello", settings);
            mAnnouncedToMaster = true;
        } else if (mAnnouncedToMaster) {
            SendMasterPing("Goodbye", settings);
            mAnnouncedToMaster = false;
        }

        std::map<int64_t, std::size_t> playerCounts;
        for (const RunningInstance &server : GetRunningGameServers())
            if (server.PlaceId.has_value() && server.PlayerIds.has_value())
                playerCounts[*server.PlaceId] += server.PlayerIds->size();
        if (mPublishedDirectory && playerCounts == mPublishedPlayerCounts
            && now - mLastDirectoryPublish < std::chrono::seconds(kDirectoryIntervalSecs))
            continue;
        auto dirPromise = std::make_shared<std::promise<GameDirectory>>();
        std::future<GameDirectory> dirFuture = dirPromise->get_future();
        mCore->RunOnEventLoop([this, dirPromise] { dirPromise->set_value(ReadGameDirectory()); });
        if (dirFuture.wait_for(std::chrono::seconds(10)) != std::future_status::ready)
            continue;
        const GameDirectory directory = dirFuture.get();
        mLastDirectoryPublish = now;
        mPublishedPlayerCounts = std::move(playerCounts);
        std::set<int64_t> published;
        for (const DirectoryGame &game : directory.Games)
            published.insert(game.UniverseId);
        // The primary's directory may list our own games, which RefreshRemoteGames skips by this set.
        if (published != mPublishedUniverseIds)
            mLastRemoteRefresh.reset();
        mPublishedUniverseIds = std::move(published);
        if (!directory.Games.empty()) {
            SendGameDirectory(settings, directory);
            mPublishedDirectory = true;
        } else if (mPublishedDirectory) {
            SendGameDirectoryGoodbye(settings);
            mPublishedDirectory = false;
        }
    }
}

void ServerEmulator::SendMasterPing(const std::string &event, const MasterAnnounce &settings) {
    std::string url = settings.Url;
    if (url.empty())
        return;
    if (url.back() == '/')
        url.pop_back();

    auto servers = GetRunningGameServers();

    json body;
    body["Event"] = event;
    body["Port"] = settings.Port;
    if (!settings.PublicHost.empty())
        body["PublicHost"] = settings.PublicHost;
    if (settings.PublicPort != 0)
        body["PublicPort"] = settings.PublicPort;
    body["Name"] = settings.Name;
    body["Version"] = NOOBWARRIOR_VERSION;
    body["ServerCount"] = static_cast<int>(servers.size());
    body["InstanceId"] = GetInstanceId();
    // Surface the first server's placeId so the master can show a "Game" column.
    if (!servers.empty() && servers.front().PlaceId.has_value())
        body["PlaceId"] = servers.front().PlaceId.value();
    
    json serverArr = json::array();
    for (const auto &s : servers) {
        json sj;
        sj["Pid"] = s.Pid;
        sj["Version"] = s.Version;
        sj["PlaceId"] = s.PlaceId.has_value() ? json(s.PlaceId.value()) : json(nullptr);
        sj["Port"] = s.Port.has_value() ? json(s.Port.value()) : json(nullptr);
        sj["Players"] = s.PlayerIds.has_value() ? json(s.PlayerIds->size()) : json(nullptr);
        serverArr.push_back(std::move(sj));
    }
    body["Servers"] = std::move(serverArr);

    cpr::Header headers {{"Content-Type", "application/json"}};
    if (!settings.Cookie.empty())
        headers["Cookie"] = settings.Cookie;

    // Synchronous on purpose: this already runs on the announcer thread, never the event loop, and
    // StopAnnouncer's farewell ping must land before the process exits.
    cpr::Response res = cpr::Post(
        cpr::Url{url + "/v1/emu-ping"},
        headers,
        cpr::Body{body.dump()},
        cpr::Timeout{std::chrono::milliseconds(5000)},
        cpr::VerifySsl{false}
    );
    if (res.error.code != cpr::ErrorCode::OK)
        mCore->Out(mLogName, "Master announce ({}) to {} failed: {}", event, url, res.error.message);
    else if (res.status_code == 401 || res.status_code == 403)
        mCore->Out(mLogName, "Master {} refused the announce ({}). Sign in to it on the Online window's "
                      "Profile page, or turn off master.auth.require_for_hosting on that master.",
            url, event);
    else if (res.status_code >= 400)
        mCore->Out(mLogName, "Master announce ({}) to {} got HTTP {}", event, url, static_cast<long>(res.status_code));
}

namespace {
constexpr uint16_t kFirstAutomaticGamePort = 53640;
constexpr uint16_t kFirstEphemeralGamePort = 49152;
constexpr std::chrono::seconds kPendingLaunchTimeout {120};

bool CanHostGameServer(const Engine &engine) {
    return engine.Side == EngineSide::Server ||
        (engine.Side == EngineSide::Studio && ParseEraVersion(engine.Version) >= 574);
}

std::optional<Engine> SelectServerEngine(Core *core,
                                         const std::vector<RunningInstance> &servers,
                                         const std::pair<std::string, std::string> &launchedStudio,
                                         std::optional<int> serverEra) {
    if (core == nullptr)
        return std::nullopt;

    const std::vector<Engine> installed = core->GetInstalledEngines();
    auto findMatch = [&](const auto &predicate) -> std::optional<Engine> {
        auto found = std::find_if(installed.begin(), installed.end(),
            [&](const Engine &engine) { return CanHostGameServer(engine) && predicate(engine); });
        return found == installed.end() ? std::nullopt : std::optional<Engine>(*found);
    };

    if (serverEra.has_value())
        return findMatch([&](const Engine &engine) { return ParseEraVersion(engine.Version) == *serverEra; });

    for (auto server = servers.rbegin(); server != servers.rend(); ++server) {
        if (!server->Hash.empty()) {
            if (auto match = findMatch([&](const Engine &engine) {
                    return engine.Hash == server->Hash;
                })) {
                return match;
            }
        }
    }
    for (auto server = servers.rbegin(); server != servers.rend(); ++server) {
        if (!server->Version.empty()) {
            if (auto match = findMatch([&](const Engine &engine) {
                    return engine.Version == server->Version;
                })) {
                return match;
            }
        }
    }

    if (!launchedStudio.second.empty()) {
        if (auto match = findMatch([&](const Engine &engine) {
                return engine.Hash == launchedStudio.second;
            })) {
            return match;
        }
    }
    if (!launchedStudio.first.empty()) {
        if (auto match = findMatch([&](const Engine &engine) {
                return engine.Version == launchedStudio.first;
            })) {
            return match;
        }
    }

    if (auto server = findMatch([](const Engine &engine) {
            return engine.Side == EngineSide::Server;
        })) {
        return server;
    }
    return findMatch([](const Engine &engine) {
        return engine.Side == EngineSide::Studio;
    });
}
}

bool ServerEmulator::EnsureGameServer(int64_t placeId, std::string *error, std::optional<int> serverEra,
                                      bool onDemand) {
    Core *core = mCore;
    const std::vector<RunningInstance> servers = GetRunningGameServers();
    const bool alreadyRunning = std::any_of(servers.begin(), servers.end(),
        [placeId](const RunningInstance &server) {
            return server.PlaceId == placeId && server.Port.has_value() && *server.Port != 0;
        });
    if (alreadyRunning) {
        std::lock_guard lock(mPendingLaunchesMutex);
        mPendingLaunches.erase(placeId);
        return true;
    }

    EmuDbManager *databases = core->GetEmuDbManager();
    if (databases == nullptr ||
        databases->GetFirstDbWhereItemExists(ItemType::Asset, placeId) == nullptr) {
        if (error != nullptr)
            *error = "Destination place is not installed";
        return false;
    }

    const auto now = std::chrono::steady_clock::now();
    uint16_t port = 0;
    {
        std::lock_guard lock(mPendingLaunchesMutex);
        for (auto pending = mPendingLaunches.begin(); pending != mPendingLaunches.end();) {
            if (now - pending->second.StartedAt >= kPendingLaunchTimeout)
                pending = mPendingLaunches.erase(pending);
            else
                ++pending;
        }

        if (mPendingLaunches.contains(placeId))
            return true;

        std::set<uint16_t> usedPorts;
        for (const RunningInstance &server : servers) {
            if (server.Port.has_value() && *server.Port != 0)
                usedPorts.insert(*server.Port);
        }
        for (const auto &[pendingPlaceId, pendingLaunch] : mPendingLaunches) {
            (void)pendingPlaceId;
            usedPorts.insert(pendingLaunch.Port);
        }

        auto selectPort = [&](uint32_t first, uint32_t last) {
            for (uint32_t candidate = first; candidate <= last; ++candidate) {
                const uint16_t candidatePort = static_cast<uint16_t>(candidate);
                if (!usedPorts.contains(candidatePort)) {
                    port = candidatePort;
                    break;
                }
            }
        };
        selectPort(kFirstAutomaticGamePort, std::numeric_limits<uint16_t>::max());
        if (port == 0)
            selectPort(kFirstEphemeralGamePort, kFirstAutomaticGamePort - 1);
        if (port == 0) {
            if (error != nullptr)
                *error = "No game server port is available";
            return false;
        }

        mPendingLaunches[placeId] = {port, now};
        if (onDemand)
            mOnDemandPorts.insert(port);
    }

    const std::optional<Engine> engine =
        SelectServerEngine(core, servers, GetLaunchedStudioVersion(), serverEra);
    if (!engine.has_value()) {
        std::lock_guard lock(mPendingLaunchesMutex);
        mPendingLaunches.erase(placeId);
        mOnDemandPorts.erase(port);
        if (error != nullptr)
            *error = "No installed engine can host the destination place";
        return false;
    }

    mCore->Out(mLogName,
        "No server is running for place {}; starting {} {} on port {}",
        placeId, EngineSideAsString(engine->Side), engine->Version, port);
    const EngineStartParameters launchParams {
        .Engine = *engine,
        .Port = port,
        .PlaceId = placeId,
        .LaunchSide = EngineSide::Server,
    };
    // This runs inside a request handler, so the place is prepared off the event loop first. Done
    // inline, a large place stalled every server in the process until it was ready.
    core->PrepareServerPlaceAsync(launchParams, [this, core, launchParams, placeId, port]() {
        const EngineLaunchResponse launch = core->LaunchEngine(launchParams);
        if (launch == EngineLaunchResponse::Success) {
            // Preparing took some of the pending window; the engine gets all of it to start.
            std::lock_guard lock(mPendingLaunchesMutex);
            if (auto pending = mPendingLaunches.find(placeId); pending != mPendingLaunches.end())
                pending->second.StartedAt = std::chrono::steady_clock::now();
            return;
        }
        mCore->Out(mLogName, "Could not start the game server for place {} (error {})", placeId,
                   static_cast<int>(launch));
        std::lock_guard lock(mPendingLaunchesMutex);
        mPendingLaunches.erase(placeId);
        mOnDemandPorts.erase(port);
    }, true);

    return true;
}

void ServerEmulator::ReportGameServerPlayers(int64_t placeId, const std::vector<int64_t> &playerIds) {
    int64_t idleSecs = 300;
    if (Registry *reg = mCore->GetRegistry()) {
        if (auto wide = reg->GetKeyValue<int64_t>("emu.servers.idle_shutdown_secs"))
            idleSecs = *wide;
        else if (auto narrow = reg->GetKeyValue<int>("emu.servers.idle_shutdown_secs"))
            idleSecs = *narrow;
    }
    std::set<uint16_t> onDemandPorts;
    {
        std::lock_guard lock(mPendingLaunchesMutex);
        onDemandPorts = mOnDemandPorts;
    }

    const time_t now = std::time(nullptr);
    std::vector<RunningInstance> idle;
    {
        std::lock_guard lock(mInstancesMutex);
        for (RunningInstance &inst : mInstances) {
            if (inst.Side != EngineSide::Server || inst.PlaceId != placeId)
                continue;
            if (!inst.PlayerIds.has_value() || !playerIds.empty())
                inst.LastOccupied = now;
            if (!inst.PlayerIds.has_value() || inst.PlayerIds->size() != playerIds.size())
                mCore->Out(mLogName, "Server for place {} (pid {}) has {} player(s)", placeId, inst.Pid, playerIds.size());
            inst.PlayerIds = playerIds;
            if (idleSecs > 0 && playerIds.empty() && inst.Port.has_value() && onDemandPorts.contains(*inst.Port)
                && now - inst.LastOccupied >= idleSecs)
                idle.push_back(inst);
        }
    }

    for (const RunningInstance &inst : idle) {
        if (!StopGameServer(inst.Pid))
            continue;
        mCore->Out(mLogName, "Stopped the server for place {} (pid {}) after {} seconds with nobody in it",
            placeId, inst.Pid, static_cast<long long>(now - inst.LastOccupied));
        std::lock_guard lock(mPendingLaunchesMutex);
        mOnDemandPorts.erase(*inst.Port);
    }
}

bool ServerEmulator::StopGameServer(int pid) {
    std::optional<RunningInstance> inst;
    {
        std::lock_guard lock(mInstancesMutex);
        for (const RunningInstance &candidate : mInstances)
            if (candidate.Pid == pid)
                inst = candidate;
    }
#if defined(_WIN32)
    // Only a process we can prove is the one that registered, never a reused PID.
    if (!inst.has_value() || !IsVerifiedLocalInstance(*inst) || !inst->ProcessStartToken.has_value()
        || GetLiveLocalProcessStartToken(inst->Pid) != inst->ProcessStartToken)
        return false;
    HANDLE process = OpenProcess(PROCESS_TERMINATE, FALSE, static_cast<DWORD>(inst->Pid));
    if (process == nullptr)
        return false;
    const bool stopped = TerminateProcess(process, 0) != 0;
    CloseHandle(process);
    if (stopped)
        UnregisterInstance(inst->Pid);
    return stopped;
#else
    // Under Wine the pid is Wine's own, not the host's, so only Wine can end the process.
    if (!inst.has_value() || inst->Ip.empty() || !IsLoopbackOrEmpty(inst->Ip))
        return false;
    if (!mCore->EndWineProcess(pid))
        return false;
    UnregisterInstance(pid);
    return true;
#endif
}

int64_t ServerEmulator::CountStartingGameServers() {
    const auto now = std::chrono::steady_clock::now();
    std::set<int64_t> running;
    for (const RunningInstance &server : GetRunningGameServers())
        if (server.PlaceId.has_value())
            running.insert(*server.PlaceId);
    std::lock_guard lock(mPendingLaunchesMutex);
    return std::count_if(mPendingLaunches.begin(), mPendingLaunches.end(), [&](const auto &pending) {
        return now - pending.second.StartedAt < kPendingLaunchTimeout && !running.contains(pending.first);
    });
}

bool ServerEmulator::IsGameServerStarting(int64_t placeId) {
    std::lock_guard lock(mPendingLaunchesMutex);
    auto pending = mPendingLaunches.find(placeId);
    return pending != mPendingLaunches.end()
        && std::chrono::steady_clock::now() - pending->second.StartedAt < kPendingLaunchTimeout;
}

namespace {
std::string Sha256Hex(const void *data, size_t size) {
    unsigned char digest[SHA256_DIGEST_LENGTH];
    SHA256(static_cast<const unsigned char *>(data), size, digest);
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    for (unsigned char b : digest) {
        out += kHex[b >> 4];
        out += kHex[b & 0xF];
    }
    return out;
}
}

ServerEmulator::GameDirectory ServerEmulator::ReadGameDirectory() {
    GameDirectory directory;
    Registry *reg = mCore->GetRegistry();
    EmuDbManager *dbm = mCore->GetEmuDbManager();
    if (reg == nullptr || dbm == nullptr)
        return directory;

    std::set<int64_t> unlisted;
    if (const std::optional<sol::table> list = reg->GetKeyValue<sol::table>("emu.master.unlisted_games"))
        for (std::size_t index = 1; index <= list->size(); ++index)
            if (const sol::optional<double> id = list->get<sol::optional<double>>(index))
                unlisted.insert(static_cast<int64_t>(*id));

    const int64_t selfUserId = reg->GetKeyValue<int64_t>("user.id").value_or(1);
    const std::string selfUserName = AuthUtil::LocalPlayer(mCore).name;
    const std::map<int64_t, int64_t> players = CountPlayersByUniverse(mCore);
    // The master knows the offline player by their account there, if they have one.
    int64_t selfOnlineId = selfUserId;
    if (Account *account = mCore->GetMasterKeychain()->FindAccountByUrl(reg->GetKeyValue<std::string>("emu.auth.master").value_or(""));
        account != nullptr && account->Id > 0)
        selfOnlineId = account->Id;
    std::map<int64_t, std::vector<int64_t>> playerIds;
    for (const RunningInstance &server : GetRunningGameServers())
        if (server.PlaceId.has_value() && server.PlayerIds.has_value())
            for (const int64_t id : *server.PlayerIds)
                playerIds[dbm->GetUniverseIdForPlace(*server.PlaceId).value_or(*server.PlaceId)]
                    .push_back(id == selfUserId ? selfOnlineId : id);

    std::set<int64_t> seen;
    std::vector<int64_t> universeIds;
    for (const bool groupOwned : {false, true})
        for (const int64_t id : dbm->ListUniverseIds(groupOwned, std::numeric_limits<int>::max(), 0))
            if (!unlisted.contains(id) && seen.insert(id).second)
                universeIds.push_back(id);

    for (const int64_t universeId : universeIds) {
        const std::optional<EmuDb::UniverseSummary> summary = dbm->GetUniverseSummary(universeId);
        if (!summary.has_value())
            continue;
        const std::vector<int64_t> placeIds = dbm->ListUniversePlaceIds(universeId);
        const int64_t rootPlaceId = summary->StartPlaceId.value_or(placeIds.empty() ? 0 : placeIds.front());
        if (rootPlaceId == 0)
            continue;

        DirectoryGame game;
        game.UniverseId = universeId;
        game.RootPlaceId = rootPlaceId;
        game.Updated = summary->Updated;
        if (const auto count = players.find(universeId); count != players.end())
            game.Players = count->second;
        if (const auto ids = playerIds.find(universeId); ids != playerIds.end())
            game.PlayerIds = ids->second;
        game.Name = !summary->Name.empty() ? summary->Name
            : dbm->GetItemName(ItemType::Asset, rootPlaceId).value_or("noobWarrior Place");
        if (summary->GroupId.value_or(0) != 0) {
            game.CreatorType = "Group";
            game.CreatorName = dbm->GetItemName(ItemType::Group, *summary->GroupId).value_or("Group");
        } else {
            game.CreatorType = "User";
            game.CreatorName = dbm->GetItemName(ItemType::User, summary->UserId.value_or(selfUserId)).value_or(selfUserName);
        }

        std::string placeHash;
        if (dbm->RetrieveAssetDataHash(rootPlaceId, 0, &placeHash) == SqlDb::Response::Success &&
            placeHash.size() == 64)
            game.PlaceHash = std::move(placeHash);

        std::vector<unsigned char> icon = dbm->RetrieveImageData(ItemType::Universe, universeId);
        if (!icon.empty()) {
            game.IconHash = Sha256Hex(icon.data(), icon.size());
            directory.Icons.try_emplace(game.IconHash, std::move(icon));
        }
        directory.Games.push_back(std::move(game));
    }
    return directory;
}

void ServerEmulator::SendGameDirectory(const MasterAnnounce &settings, const GameDirectory &directory) {
    std::string url = settings.Url;
    while (!url.empty() && url.back() == '/')
        url.pop_back();

    json games = json::array();
    for (const DirectoryGame &game : directory.Games)
        games.push_back({
            {"UniverseId", game.UniverseId},
            {"RootPlaceId", game.RootPlaceId},
            {"Name", game.Name},
            {"CreatorName", game.CreatorName},
            {"CreatorType", game.CreatorType},
            {"Updated", game.Updated},
            {"IconHash", game.IconHash},
            {"PlaceHash", game.PlaceHash},
            {"Players", game.Players},
            {"PlayerIds", game.PlayerIds},
        });
    json body {
        {"Event", "Publish"},
        {"Port", settings.Port},
        {"Name", settings.Name},
        {"Version", NOOBWARRIOR_VERSION},
        {"Games", std::move(games)},
    };
    if (!settings.PublicHost.empty())
        body["PublicHost"] = settings.PublicHost;
    if (settings.PublicPort != 0)
        body["PublicPort"] = settings.PublicPort;

    cpr::Header headers {{"Content-Type", "application/json"}};
    if (!settings.Cookie.empty())
        headers["Cookie"] = settings.Cookie;
    cpr::Response res = cpr::Post(cpr::Url{url + "/v1/emu-games"}, headers, cpr::Body{body.dump()},
        cpr::Timeout{std::chrono::milliseconds(5000)}, cpr::VerifySsl{false});
    if (res.error.code != cpr::ErrorCode::OK || res.status_code >= 400) {
        mCore->Out(mLogName, "Publishing the game directory to {} failed: {}", url,
            res.error.code != cpr::ErrorCode::OK ? res.error.message : std::to_string(res.status_code));
        return;
    }

    const json reply = json::parse(res.text, nullptr, false);
    if (!reply.is_object() || !reply.contains("MissingIcons") || !reply["MissingIcons"].is_array())
        return;
    for (const json &hash : reply["MissingIcons"]) {
        if (!hash.is_string())
            continue;
        const auto icon = directory.Icons.find(hash.get<std::string>());
        if (icon == directory.Icons.end())
            continue;
        cpr::Header iconHeaders {{"Content-Type", "application/octet-stream"}};
        if (!settings.Cookie.empty())
            iconHeaders["Cookie"] = settings.Cookie;
        cpr::Response iconRes = cpr::Post(cpr::Url{url + "/v1/emu-game-icon"},
            cpr::Parameters{{"hash", icon->first}, {"port", std::to_string(settings.Port)}}, iconHeaders,
            cpr::Body{reinterpret_cast<const char *>(icon->second.data()), icon->second.size()},
            cpr::Timeout{std::chrono::milliseconds(10000)}, cpr::VerifySsl{false});
        if (iconRes.error.code != cpr::ErrorCode::OK || iconRes.status_code >= 400)
            mCore->Out(mLogName, "Uploading game icon {} to {} failed", icon->first, url);
    }
}

void ServerEmulator::SendGameDirectoryGoodbye(const MasterAnnounce &settings) {
    std::string url = settings.Url;
    while (!url.empty() && url.back() == '/')
        url.pop_back();
    if (url.empty())
        return;
    cpr::Header headers {{"Content-Type", "application/json"}};
    if (!settings.Cookie.empty())
        headers["Cookie"] = settings.Cookie;
    const json body {{"Event", "Goodbye"}, {"Port", settings.Port}};
    cpr::Post(cpr::Url{url + "/v1/emu-games"}, headers, cpr::Body{body.dump()},
        cpr::Timeout{std::chrono::milliseconds(5000)}, cpr::VerifySsl{false});
}

namespace {
int64_t RemoteId(const ServerEmulator::RemoteGame &game, char kind, int64_t id) {
    const std::string key = std::format("{}|{}|{}|{}|{}", game.PeerDomain, game.EmulatorIp, game.EmulatorPort, kind, id);
    uint64_t hash = 14695981039346656037ull;
    for (const unsigned char c : key) {
        hash ^= c;
        hash *= 1099511628211ull;
    }
    return ServerEmulator::kRemoteIdBase + static_cast<int64_t>(hash & ((uint64_t{1} << 44) - 1));
}
}

void ServerEmulator::RefreshRemoteGames(const MasterAnnounce &settings) {
    std::string url = settings.PrimaryUrl;
    while (!url.empty() && url.back() == '/')
        url.pop_back();

    const std::optional<EmulatorProbe> emulator = ProbeEmulator(url);
    const std::string emulatorHost = emulator ? UrlHost(url) : std::string();
    // Your account on the primary lives on the primary itself, or on the master it trusts.
    struct Login {
        std::string HostToken;
        std::string MasterUrl;
        std::string MasterToken;
        std::string MasterIdentity;
        std::optional<AuthUtil::SessionUser> MasterUser;
        int64_t LocalId {0};
        std::string LocalGame; // a game of ours the offline player is in
    };
    std::optional<AuthUtil::SessionUser> account;
    std::vector<PrimaryFriend> friends;
    std::string avatarJson, assetUrl, headshotOwner;
    std::map<int64_t, std::vector<unsigned char>> headshots;
    if (!emulator || emulator->AuthEnabled) {
        auto promise = std::make_shared<std::promise<Login>>();
        std::future<Login> future = promise->get_future();
        mCore->RunOnEventLoop([this, promise, host = emulatorHost, url, emulator] {
            Login login;
            if (emulator && !emulator->TrustsMaster) {
                login.HostToken = mCore->GetCachedRemoteHostToken(host, emulator->HttpsPort);
            } else {
                login.MasterUrl = emulator ? emulator->MasterUrl : url;
                if (Account *master = mCore->GetMasterKeychain()->FindAccountByUrl(login.MasterUrl)) {
                    login.MasterToken = master->Token;
                    login.MasterIdentity = master->Name;
                    login.MasterUser = AuthUtil::MasterAccountUser(*master);
                }
            }
            login.LocalId = mCore->GetRegistry()->GetKeyValue<int64_t>("user.id").value_or(1);
            const Presence here = GetHostPresence(login.LocalId);
            if (here.Type == 2 && here.UniverseId != 0)
                login.LocalGame = here.Location;
            promise->set_value(std::move(login));
        });
        if (future.wait_for(std::chrono::seconds(2)) == std::future_status::ready) {
            Login login = future.get();
            account = login.MasterUser;
            const std::string hostBase = "https://" + emulatorHost + ":" + std::to_string(emulator ? emulator->HttpsPort : 0);
            std::string masterBase = login.MasterUrl;
            while (!masterBase.empty() && masterBase.back() == '/')
                masterBase.pop_back();
            auto get = [](const std::string &target, const std::string &token) {
                cpr::Header header;
                if (!token.empty())
                    header["Cookie"] = ".ROBLOSECURITY=" + token;
                return cpr::Get(cpr::Url{target}, header, cpr::Timeout{std::chrono::milliseconds(5000)}, cpr::VerifySsl{false});
            };
            auto post = [](const std::string &target, const std::string &token, const json &body) {
                return cpr::Post(cpr::Url{target}, cpr::Header{{"Cookie", ".ROBLOSECURITY=" + token}, {"Content-Type", "application/json"}},
                    cpr::Body{body.dump()}, cpr::Timeout{std::chrono::milliseconds(5000)}, cpr::VerifySsl{false});
            };
            auto parse = [](const cpr::Response &res) {
                return res.status_code == 200 ? json::parse(res.text, nullptr, false) : json();
            };
            if (!login.HostToken.empty()) {
                const json who = parse(get(hostBase + "/emu/v1/session-check", login.HostToken));
                if (who.is_object() && who.contains("id") && who["id"].is_number_integer()) {
                    AuthUtil::SessionUser user;
                    user.id = who["id"].get<int64_t>();
                    user.name = who.value("name", std::string("Player"));
                    user.displayName = who.value("displayName", user.name);
                    account = std::move(user);
                }
            }

            // Ids in a presence are the host's; ours for that game are hashed from where it lives.
            auto locate = [](Presence &now, const std::string &peerDomain, const std::string &ip, int64_t port,
                             int64_t universeId, int64_t rootPlaceId) {
                if (ip.empty() || port <= 0 || rootPlaceId == 0)
                    return;
                RemoteGame where;
                where.PeerDomain = peerDomain;
                where.EmulatorIp = ip;
                where.EmulatorPort = static_cast<uint16_t>(port);
                now.PlaceId = RemoteId(where, 'p', rootPlaceId);
                now.UniverseId = RemoteId(where, 'u', universeId != 0 ? universeId : rootPlaceId);
            };
            const json beat {{"Game", login.LocalGame.empty() ? json(nullptr) : json {{"Name", login.LocalGame}}}};

            if (!login.MasterToken.empty()) {
                post(masterBase + "/v1/presence", login.MasterToken, beat);
                const json reply = parse(get(masterBase + "/v1/friends", login.MasterToken));
                // An empty Lua table encodes as {}, so only an array holds anyone.
                if (reply.is_object() && reply.contains("Friends") && reply["Friends"].is_array()) {
                    for (const json &person : reply["Friends"]) {
                        if (!person.is_object() || !person.contains("OnlineUserId") || !person["OnlineUserId"].is_number_integer())
                            continue;
                        PrimaryFriend pal;
                        pal.User.id = person["OnlineUserId"].get<int64_t>();
                        pal.User.name = person.value("Name", std::string("Player"));
                        pal.User.displayName = person.value("DisplayName", pal.User.name);
                        pal.Identity = person.value("Identity", std::string());
                        if (person.contains("Presence") && person["Presence"].is_object()) {
                            const json &now = person["Presence"];
                            pal.Now.Type = now.value("Type", 0);
                            if (now.contains("Game") && now["Game"].is_object()) {
                                const json &game = now["Game"];
                                pal.Now.Location = game.value("Name", std::string());
                                locate(pal.Now, game.value("PeerDomain", std::string()), game.value("EmulatorIp", std::string()),
                                    game.value("EmulatorPort", int64_t{0}), game.value("UniverseId", int64_t{0}),
                                    game.value("RootPlaceId", int64_t{0}));
                            }
                        }
                        friends.push_back(std::move(pal));
                    }
                }
                const std::string handle = cpr::util::urlEncode(login.MasterIdentity);
                const cpr::Response avatar = get(masterBase + "/fed/v1/avatar?handle=" + handle, "");
                if (parse(avatar).is_object())
                    avatarJson = avatar.text;
                assetUrl = masterBase + "/fed/v1/asset?id=";
                headshotOwner = masterBase + "|" + login.MasterIdentity;
            } else if (!login.HostToken.empty() && account.has_value()) {
                post(hostBase + "/emu/v1/presence", login.HostToken, beat);
                const json reply = parse(get(hostBase + "/v1/users/" + std::to_string(account->id) + "/friends", ""));
                if (reply.is_object() && reply.contains("data") && reply["data"].is_array()) {
                    for (const json &person : reply["data"]) {
                        if (!person.is_object() || !person.contains("id") || !person["id"].is_number_integer())
                            continue;
                        PrimaryFriend pal;
                        pal.User.id = person["id"].get<int64_t>();
                        pal.User.name = person.value("name", std::string("Player"));
                        pal.User.displayName = person.value("displayName", pal.User.name);
                        friends.push_back(std::move(pal));
                    }
                }
                if (!friends.empty()) {
                    json ids = json::array();
                    for (const PrimaryFriend &pal : friends)
                        ids.push_back(pal.User.id);
                    const cpr::Response res = cpr::Post(cpr::Url{hostBase + "/v1/presence/users"},
                        cpr::Header{{"Content-Type", "application/json"}}, cpr::Body{json {{"userIds", ids}}.dump()},
                        cpr::Timeout{std::chrono::milliseconds(5000)}, cpr::VerifySsl{false});
                    const json presences = parse(res);
                    if (presences.is_object() && presences.contains("userPresences") && presences["userPresences"].is_array()) {
                        for (const json &now : presences["userPresences"]) {
                            if (!now.is_object() || !now.contains("userId") || !now["userId"].is_number_integer())
                                continue;
                            for (PrimaryFriend &pal : friends) {
                                if (pal.User.id != now["userId"].get<int64_t>())
                                    continue;
                                pal.Now.Type = now.value("userPresenceType", 0);
                                if (now.contains("lastLocation") && now["lastLocation"].is_string())
                                    pal.Now.Location = now["lastLocation"].get<std::string>();
                                const int64_t root = now.contains("rootPlaceId") && now["rootPlaceId"].is_number_integer()
                                    ? now["rootPlaceId"].get<int64_t>() : 0;
                                const int64_t universe = now.contains("universeId") && now["universeId"].is_number_integer()
                                    ? now["universeId"].get<int64_t>() : 0;
                                locate(pal.Now, "", emulatorHost, emulator->HttpsPort, universe, root);
                            }
                        }
                    }
                }
                const cpr::Response avatar = get(hostBase + "/v1.1/avatar-fetch?userId=" + std::to_string(account->id), "");
                if (parse(avatar).is_object())
                    avatarJson = avatar.text;
                assetUrl = hostBase + "/asset?id=";
                headshotOwner = hostBase + "|" + std::to_string(account->id);
            }

            // Headshots only exist for accounts that have one stored, so each is asked for once.
            if (!headshotOwner.empty()) {
                {
                    std::lock_guard lock(mRemoteGamesMutex);
                    if (mPrimaryHeadshotOwner == headshotOwner)
                        headshots = mPrimaryHeadshots;
                }
                auto fetchHeadshot = [&](int64_t key, const std::string &target) {
                    if (headshots.contains(key))
                        return;
                    const cpr::Response res = get(target, "");
                    headshots[key] = res.status_code == 200 ? std::vector<unsigned char>(res.text.begin(), res.text.end())
                                                            : std::vector<unsigned char>();
                };
                if (!login.MasterToken.empty()) {
                    fetchHeadshot(login.LocalId, masterBase + "/fed/v1/headshot?handle=" + cpr::util::urlEncode(login.MasterIdentity));
                    for (const PrimaryFriend &pal : friends)
                        if (!pal.Identity.empty())
                            fetchHeadshot(pal.User.id, masterBase + "/fed/v1/headshot?handle=" + cpr::util::urlEncode(pal.Identity));
                } else if (account.has_value()) {
                    auto headshotUrl = [&](int64_t id) {
                        return hostBase + "/emu-thumbnail?assetId=" + std::to_string(id) + "&type=AvatarHeadShot";
                    };
                    fetchHeadshot(login.LocalId, headshotUrl(account->id));
                    for (const PrimaryFriend &pal : friends)
                        fetchHeadshot(pal.User.id, headshotUrl(pal.User.id));
                }
            }
        }
    }
    {
        std::lock_guard lock(mRemoteGamesMutex);
        mPrimaryIsEmulator = emulator.has_value();
        mPrimaryAccount = std::move(account);
        mPrimaryFriends = std::move(friends);
        mPrimaryAvatarJson = std::move(avatarJson);
        mPrimaryAssetUrl = std::move(assetUrl);
        mPrimaryHeadshotOwner = std::move(headshotOwner);
        mPrimaryHeadshots = std::move(headshots);
        // A primary pointed back at ourselves would only list our own games again.
        if (emulator && !emulator->InstanceId.empty() && emulator->InstanceId == GetInstanceId()) {
            mRemoteGames.clear();
            mRemoteGameIcons.clear();
            return;
        }
    }

    cpr::Response res = cpr::Get(cpr::Url{url + (emulator ? "/emu/v1/directory" : "/v1/games")},
        cpr::Timeout{std::chrono::milliseconds(10000)}, cpr::VerifySsl{false});
    const json list = res.status_code == 200 ? json::parse(res.text, nullptr, false) : json();
    if (!list.is_array()) {
        mCore->Out(mLogName, "Could not read the game directory of primary server {}: {}", url,
            res.error.code != cpr::ErrorCode::OK ? res.error.message : std::to_string(res.status_code));
        return;
    }

    auto str = [](const json &j, const char *key) {
        return j.contains(key) && j[key].is_string() ? j[key].get<std::string>() : std::string();
    };
    auto num = [](const json &j, const char *key) {
        return j.contains(key) && j[key].is_number() ? j[key].get<int64_t>() : int64_t{0};
    };

    std::vector<RemoteGame> games;
    for (const json &entry : list) {
        if (!entry.is_object())
            continue;
        RemoteGame game;
        game.OriginUniverseId = num(entry, "UniverseId");
        game.OriginRootPlaceId = num(entry, "RootPlaceId");
        game.Name = str(entry, "Name");
        game.CreatorName = str(entry, "CreatorName");
        game.CreatorType = str(entry, "CreatorType") == "Group" ? "Group" : "User";
        game.EmulatorName = str(entry, "EmulatorName");
        game.EmulatorIp = str(entry, "EmulatorIp");
        game.EmulatorPort = static_cast<uint16_t>(num(entry, "EmulatorPort"));
        game.PeerDomain = str(entry, "PeerDomain");
        game.IconHash = str(entry, "IconHash");
        game.Updated = num(entry, "Updated");
        game.Players = std::max<int64_t>(0, num(entry, "Players"));
        if (game.OriginUniverseId == 0 || game.OriginRootPlaceId == 0)
            continue;
        if (emulator) {
            if (game.EmulatorIp.empty())
                game.EmulatorIp = emulatorHost;
            if (game.EmulatorPort == 0)
                game.EmulatorPort = emulator->HttpsPort;
            if (game.EmulatorName.empty())
                game.EmulatorName = emulator->Title;
        } else if (game.PeerDomain.empty() && game.EmulatorPort == settings.Port
                   && mPublishedUniverseIds.contains(game.OriginUniverseId)) {
            continue;
        }
        game.UniverseId = RemoteId(game, 'u', game.OriginUniverseId);
        game.RootPlaceId = RemoteId(game, 'p', game.OriginRootPlaceId);
        games.push_back(std::move(game));
    }

    std::map<std::string, std::vector<unsigned char>> icons;
    {
        std::lock_guard lock(mRemoteGamesMutex);
        for (const RemoteGame &game : games)
            if (auto it = mRemoteGameIcons.find(game.IconHash); it != mRemoteGameIcons.end())
                icons.insert(*it);
    }
    for (const RemoteGame &game : games) {
        if (game.IconHash.empty() || icons.contains(game.IconHash))
            continue;
        cpr::Parameters params {{"hash", game.IconHash}};
        if (!game.PeerDomain.empty())
            params.Add({"domain", game.PeerDomain});
        cpr::Response icon = cpr::Get(cpr::Url{url + (emulator ? "/emu/v1/directory-icon" : "/fed/v1/game-icon")}, params,
            cpr::Timeout{std::chrono::milliseconds(10000)}, cpr::VerifySsl{false});
        if (icon.status_code == 200 && Sha256Hex(icon.text.data(), icon.text.size()) == game.IconHash)
            icons.emplace(game.IconHash, std::vector<unsigned char>(icon.text.begin(), icon.text.end()));
    }

    std::lock_guard lock(mRemoteGamesMutex);
    mRemoteGames = std::move(games);
    mRemoteGameIcons = std::move(icons);
}

std::vector<ServerEmulator::RemoteGame> ServerEmulator::GetRemoteGames() const {
    std::lock_guard lock(mRemoteGamesMutex);
    return mRemoteGames;
}

std::optional<ServerEmulator::RemoteGame> ServerEmulator::FindRemoteGame(int64_t universeId) const {
    std::lock_guard lock(mRemoteGamesMutex);
    for (const RemoteGame &game : mRemoteGames)
        if (game.UniverseId == universeId)
            return game;
    return std::nullopt;
}

std::optional<ServerEmulator::RemoteGame> ServerEmulator::FindRemoteGameByPlace(int64_t placeId) const {
    std::lock_guard lock(mRemoteGamesMutex);
    for (const RemoteGame &game : mRemoteGames)
        if (game.RootPlaceId == placeId)
            return game;
    return std::nullopt;
}

std::vector<unsigned char> ServerEmulator::GetRemoteGameIcon(int64_t universeId) const {
    std::lock_guard lock(mRemoteGamesMutex);
    for (const RemoteGame &game : mRemoteGames)
        if (game.UniverseId == universeId)
            if (auto it = mRemoteGameIcons.find(game.IconHash); it != mRemoteGameIcons.end())
                return it->second;
    return {};
}

std::string ServerEmulator::GetGameDirectoryJson() {
    GameDirectory directory = ReadGameDirectory();
    Registry *reg = mCore->GetRegistry();
    const int port = reg != nullptr ? reg->GetKeyValue<int>("emu.https_port").value_or(53640) : 53640;
    const std::string name = reg != nullptr
        ? reg->GetKeyValue<std::string>("emu.branding.title").value_or("noobWarrior Server Emulator")
        : "noobWarrior Server Emulator";

    // The caller fills in EmulatorIp from the address it reached us at.
    json games = json::array();
    for (const DirectoryGame &game : directory.Games)
        games.push_back({
            {"UniverseId", game.UniverseId},
            {"RootPlaceId", game.RootPlaceId},
            {"Name", game.Name},
            {"CreatorName", game.CreatorName},
            {"CreatorType", game.CreatorType},
            {"Updated", game.Updated},
            {"IconHash", game.IconHash},
            {"Players", game.Players},
            {"EmulatorName", name},
            {"EmulatorIp", ""},
            {"EmulatorPort", port},
            {"PeerDomain", ""},
        });
    mServedDirectoryIcons = std::move(directory.Icons);
    return games.dump();
}

std::optional<std::vector<unsigned char>> ServerEmulator::GetGameDirectoryIcon(const std::string &hash) {
    if (!mServedDirectoryIcons.contains(hash))
        mServedDirectoryIcons = ReadGameDirectory().Icons;
    if (const auto it = mServedDirectoryIcons.find(hash); it != mServedDirectoryIcons.end())
        return it->second;
    return std::nullopt;
}

bool ServerEmulator::IsPrimaryEmulator() const {
    std::lock_guard lock(mRemoteGamesMutex);
    return mPrimaryIsEmulator;
}

std::optional<AuthUtil::SessionUser> ServerEmulator::GetPrimaryAccount() const {
    std::lock_guard lock(mRemoteGamesMutex);
    return mPrimaryAccount;
}

std::vector<ServerEmulator::PrimaryFriend> ServerEmulator::GetPrimaryFriends() const {
    std::lock_guard lock(mRemoteGamesMutex);
    return mPrimaryFriends;
}

std::optional<std::string> ServerEmulator::GetPrimaryAvatar() const {
    std::lock_guard lock(mRemoteGamesMutex);
    if (mPrimaryAvatarJson.empty())
        return std::nullopt;
    return mPrimaryAvatarJson;
}

std::optional<int> ServerEmulator::ChooseEraForPlace(int64_t placeId, int64_t date, bool preferNativeClient) {
    if (date <= 0) {
        EmuDb *db = mCore->GetEmuDbManager()->GetFirstDbWhereItemExists(ItemType::Asset, placeId);
        if (db == nullptr)
            return std::nullopt;
        Statement stmt = db->PrepareStatement(
            "SELECT a.EngineDate, u.EngineDate, a.Updated, a.Created FROM Asset a "
            "LEFT JOIN Universe u ON u.Id = (SELECT Id FROM UniversePlace WHERE PlaceId = a.Id LIMIT 1) "
            "OR u.StartPlaceId = a.Id WHERE a.Id = ? LIMIT 1;");
        if (stmt.Fail())
            return std::nullopt;
        stmt.Bind(1, placeId);
        if (stmt.Step() != SQLITE_ROW)
            return std::nullopt;
        for (int col : {0, 1, 2, 3}) {
            if (!stmt.IsColumnIndexNull(col) && stmt.GetInt64FromColumnIndex(col) > 0) {
                date = stmt.GetInt64FromColumnIndex(col);
                break;
            }
        }
    }

#if defined(__ANDROID__)
    constexpr EngineOs kNativeClientOs = EngineOs::Android;
#else
    constexpr EngineOs kNativeClientOs = EngineOs::Windows;
#endif
    std::set<int> nativeEras;
    for (const Engine &engine : mCore->GetInstalledEngines()) {
        if (engine.Side == EngineSide::Client && engine.Os == kNativeClientOs)
            nativeEras.insert(ParseEraVersion(engine.Version));
    }

    // Newer clients keep old APIs far longer than old clients gain new ones, so the oldest engine
    // that is at least as new as the game is the safest pick.
    auto choose = [&](bool nativeOnly) -> std::optional<int> {
        std::optional<std::pair<int64_t, int>> newEnough, newest;
        for (const Engine &engine : mCore->GetInstalledEngines()) {
            if (!CanHostGameServer(engine) || !FindSupportedEngine(engine))
                continue;
            const int era = ParseEraVersion(engine.Version);
            const int64_t built = Pe::ReadBuildTime(engine.FilePath);
            if (era < 0 || built <= 0 || (nativeOnly && !nativeEras.contains(era)))
                continue;
            if (date > 0 && built >= date && (!newEnough || built < newEnough->first))
                newEnough = std::make_pair(built, era);
            if (!newest || built > newest->first)
                newest = std::make_pair(built, era);
        }
        if (newEnough)
            return newEnough->second;
        if (newest)
            return newest->second;
        return std::nullopt;
    };
    if (preferNativeClient) {
        if (std::optional<int> era = choose(true))
            return era;
    }
    return choose(false);
}

std::string ServerEmulator::MintLaunchTicket(int64_t userId, int64_t placeId) {
    return mLaunchTicketHandler.Mint(userId, placeId);
}

std::vector<unsigned char> ServerEmulator::GetPrimaryHeadshot(int64_t userId) const {
    std::lock_guard lock(mRemoteGamesMutex);
    const auto it = mPrimaryHeadshots.find(userId);
    return it != mPrimaryHeadshots.end() ? it->second : std::vector<unsigned char>();
}

ServerEmulator::Presence ServerEmulator::GetHostPresence(int64_t userId) {
    Presence now;
    EmuDbManager *dbm = mCore->GetEmuDbManager();
    for (const RunningInstance &server : GetRunningGameServers()) {
        if (!server.PlaceId.has_value() || !server.PlayerIds.has_value()
            || std::find(server.PlayerIds->begin(), server.PlayerIds->end(), userId) == server.PlayerIds->end())
            continue;
        now.Type = 2;
        now.UniverseId = dbm->GetUniverseIdForPlace(*server.PlaceId).value_or(*server.PlaceId);
        now.PlaceId = dbm->GetStartPlaceIdForUniverse(now.UniverseId).value_or(*server.PlaceId);
        now.Location = dbm->GetItemName(ItemType::Universe, now.UniverseId)
            .value_or(dbm->GetItemName(ItemType::Asset, *server.PlaceId).value_or("a game"));
        return now;
    }
    std::lock_guard lock(mPresenceMutex);
    if (const auto beat = mHeartbeats.find(userId); beat != mHeartbeats.end() && std::time(nullptr) - beat->second.first <= 90) {
        now.Type = beat->second.second.empty() ? 1 : 2;
        now.Location = beat->second.second;
    }
    return now;
}

void ServerEmulator::RecordPresenceHeartbeat(int64_t userId, const std::string &game) {
    std::lock_guard lock(mPresenceMutex);
    if (mHeartbeats.size() > 4096)
        mHeartbeats.clear();
    mHeartbeats[userId] = {std::time(nullptr), game.substr(0, 200)};
}

void ServerEmulator::RequestPrimaryRefresh() {
    mPrimaryRefreshRequested = true;
    mAnnouncerCv.notify_all();
}

std::string ServerEmulator::UrlHost(const std::string &url) {
    std::string_view rest = url;
    if (const size_t scheme = rest.find("://"); scheme != std::string_view::npos)
        rest.remove_prefix(scheme + 3);
    rest = rest.substr(0, rest.find_first_of("/?#"));
    if (const size_t at = rest.rfind('@'); at != std::string_view::npos)
        rest.remove_prefix(at + 1);
    if (!rest.empty() && rest.front() == '[')
        return std::string(rest.substr(1, rest.find(']') - 1));
    return std::string(rest.substr(0, rest.find(':')));
}

std::optional<ServerEmulator::EmulatorProbe> ServerEmulator::ProbeEmulator(const std::string &url) {
    std::string base = url;
    while (!base.empty() && base.back() == '/')
        base.pop_back();
    if (base.empty())
        return std::nullopt;
    cpr::Response res = cpr::Get(cpr::Url{base + "/emu/v1/auth-info"},
        cpr::Timeout{std::chrono::milliseconds(8000)}, cpr::VerifySsl{false});
    const json info = res.status_code == 200 ? json::parse(res.text, nullptr, false) : json();
    if (!info.is_object() || !info.contains("authEnabled"))
        return std::nullopt;

    EmulatorProbe probe;
    // Emulators older than httpsPort in auth-info are on the default port.
    if (info.contains("httpsPort") && info["httpsPort"].is_number_integer())
        probe.HttpsPort = static_cast<uint16_t>(info["httpsPort"].get<int>());
    if (info.contains("branding") && info["branding"].is_object())
        probe.Title = info["branding"].value("title", std::string());
    probe.InstanceId = info.value("instanceId", std::string());
    probe.AuthEnabled = info.value("authEnabled", false);
    probe.TrustsMaster = info.value("authType", std::string("master")) == "slave";
    probe.MasterUrl = info.value("authMasterUrl", std::string());
    return probe;
}
