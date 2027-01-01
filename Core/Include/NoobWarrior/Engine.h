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
// File: Engine.h
// Started by: Hattozo
// Started on: 8/8/2025
// Description:
#pragma once
#include <NoobWarrior/Url.h>

#include <atomic>
#include <string>
#include <ctime>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <vector>

namespace NoobWarrior {
enum class EngineSource {
    Local,
    Remote
};

enum class EngineOs {
    Windows,
    Mac,
    Linux,
    Android,
    Ios,
    Web
};

enum class EngineArchitecture {
    x86,
    x86_64,
    arm64,
    wasm32
};

constexpr int EngineTypeCount = 1;
enum class EngineType {
    Roblox
};

constexpr int EngineSideCount = 3;
enum class EngineSide {
    Client,
    Server,
    Studio
};

inline std::string EngineTypeAsString(EngineType side) {
    switch (side) {
    case EngineType::Roblox: return "Roblox";
    }
    return "None";
}

inline std::string EngineSideAsString(EngineSide side) {
    switch (side) {
    case EngineSide::Client: return "Client";
    case EngineSide::Server: return "Server";
    case EngineSide::Studio: return "Studio";
    }
    return "None";
}

struct Engine {
    EngineSource            Source          {};
    EngineOs                Os              {};
    EngineArchitecture      Architecture    {};
    EngineType              Type            {};
    EngineSide              Side            {};
    std::string             Hash            {};
    std::string             Version         {};
    std::filesystem::path   FilePath        {}; // local only
    Url                     RemoteUrl       {}; // remote only
    time_t                  Date            {};
};

struct EngineStartParameters {
    NoobWarrior::Engine Engine {};
    std::string Ip {};
    std::optional<uint16_t> Port { std::nullopt };
    std::optional<int64_t> PlaceId { std::nullopt };
    std::optional<EngineSide> LaunchSide {};
    std::optional<std::string> RemoteEmulatorHost { std::nullopt };
    std::optional<uint16_t> RemoteEmulatorPort { std::nullopt };
    // The joiner's .ROBLOSECURITY on the remote host (obtained at connect time when the host requires
    // auth). Forwarded as a Cookie on proxied requests so the host can identify the joining player.
    std::optional<std::string> RemoteEmulatorSessionToken { std::nullopt };
    // The .ROBLOSECURITY for the account the user logged in as at connect time. For a local launch it
    // decides which account the launch ticket is minted for (else the registry user.id is used).
    std::optional<std::string> SessionToken { std::nullopt };
    // A one-time launch authentication ticket minted for the LOCAL user when launching a client in
    // auth mode. Passed to the injector as -t; the client presents it (rbx-authentication-ticket
    // header) to PlaceLauncher, which redeems it into a session. Empty on a non-auth launch.
    std::optional<std::string> LaunchTicket { std::nullopt };
    // Reserved for launch-scoped Studio server data. The current implementation embeds the
    // bootstrap in server.rbxl so the edit-mode DataModel never receives it.
    std::optional<std::filesystem::path> StudioServerBootstrap { std::nullopt };
    // Start a Studio or RCCService game server hidden, with its console in a server status window.
    // Unset follows emu.servers.headless.
    std::optional<bool> Headless { std::nullopt };
    // Fast flags for this process alone, merged by the hook into what Studio reads from
    // ClientSettings/ClientAppSettings.json. Set by LaunchEngine.
    std::optional<std::filesystem::path> FlagsFile { std::nullopt };
};

enum class EngineInstallState {
    Failed,
    Success,
    RetrievingIndex,
    DownloadingFiles,
    ExtractingFiles
};

enum class EngineLaunchResponse {
    Success,
    Failed,
    NotInstalled,
    NoValidExecutable,
    FailedToCreateProcess,
    InjectFailed,
    InjectDllMissing,
    InjectCannotAccessProcess,
    InjectWrongArchitecture,
    InjectCannotWriteToProcessMemory,
    InjectFailedToGetModuleHandle,
    InjectFailedToGetFunctionAddress,
    InjectCannotCreateThreadInProcess,
    InjectThreadTimedOut,
    InjectCouldNotGetReturnValueOfLoadLibrary,
    InjectFailedToLoadLibrary,
    InjectFailedToResumeProcess,
    WineMissing,
    FailedToLoadPlace
};

enum class EngineLaunchStage {
    PreparingStudioServerPlace,
    LoadingStudioServerPlace,
    MutatingStudioServerPlace,
    WritingStudioServerPlace,
    StartingEngine
};

struct EngineLaunchProgress {
    EngineLaunchStage Stage {};
    // Overall launch-preparation progress in the range [0, 1].
    double Progress {};
    // Current serialized place size, or zero before the place has been loaded.
    uint64_t PlaceBytes {};
};

using EngineLaunchProgressCallback = std::function<void(const EngineLaunchProgress&)>;

enum class WineUpdateState {
    Failed,
    Success,
    DownloadingWine,
    InstallingWine,
    DownloadingDxvk,
    InstallingDxvk,
    DownloadingWebView2,
    InstallingWebView2
};

std::string GetEngineVersion(const Engine &engine);

struct SupportedEngine {
    EngineSide  Side;
    const char *Version;
    const char *Hash;
    EngineOs    Os = EngineOs::Windows;
};

extern const SupportedEngine kSupportedEngines[];
extern const size_t kSupportedEngineCount;

const SupportedEngine *FindSupportedEngine(const Engine &engine);
bool IsSupportedEngineDownload(const Engine &engine);
const char *FindSupportedEngineCodeDigest(const Engine &engine);
std::optional<std::string> ComputeEngineCodeDigest(const std::filesystem::path &dir, std::string &error);
bool VerifyDownloadedEngine(const std::filesystem::path &dir, const Engine &detected,
                            bool allowUnverified, std::string &error,
                            std::string *actualDigestOut = nullptr);
std::optional<Engine> InspectEngineDirectory(const std::filesystem::path &dir);

struct EngineDownloadResult {
    bool Ok { false };
    bool Cancelled { false };
    std::optional<Engine> Installed {};
    std::string Error {};
};

struct DownloadableEngineInfo {
    EngineSide Side { EngineSide::Client };
    EngineOs Os { EngineOs::Windows };
    std::optional<EngineArchitecture> Architecture {};
};

// Modern eras (0.749 / Android 2.748+) have no desktop Windows Player; Linux, macOS (Apple silicon),
// and Windows run them through the Android Runtime instead. Legacy eras only use Windows Players.
bool IsModernClientEra(int era);
bool AreClientAndServerErasCompatible(int clientEra, int serverEra);
bool IsAndroidRuntimeSupportedOnHost();
EngineArchitecture GetAndroidRuntimeArchitecture();
const char *EngineOsAsQueryValue(EngineOs os);
const char *EngineArchitectureAsQueryValue(EngineArchitecture arch);
std::optional<EngineOs> ParseEngineOsQueryValue(const std::string &value);
std::optional<EngineArchitecture> ParseEngineArchitectureQueryValue(const std::string &value);

// Finds an installed build that can be served to or used by a joining player: an exact hash or
// version match first, then a compatible era (exact era, or for modern clients Android 2.748
// against a 0.749 server). Unlike PickBestMatch it never falls back to an incompatible era,
// and Android clients are only matched for modern eras.
std::optional<Engine> PickDownloadableEngine(const std::vector<Engine> &installed, const Engine &want,
                                             std::optional<EngineArchitecture> arch = std::nullopt);
// Lists the engine OS/architecture variants present in `installed` that can join `serverVersion`.
std::vector<DownloadableEngineInfo> ListDownloadableEngines(const std::vector<Engine> &installed,
                                                            const std::string &serverVersion);
// Extracts a downloaded engine zip into stagingDir, rejecting path traversal, absolute paths,
// and archives exceeding maxExtractedBytes.
bool ExtractEngineArchive(const std::filesystem::path &archivePath, const std::filesystem::path &stagingDir,
                          std::string &error, const std::function<bool(double)> &progress = {},
                          const std::atomic<bool> *cancelFlag = nullptr,
                          uint64_t maxExtractedBytes = 4ULL * 1024 * 1024 * 1024);
}
