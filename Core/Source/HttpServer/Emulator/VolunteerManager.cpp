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
// File: VolunteerManager.cpp
// Started by: Hattozo
// Started on: 12/9/2026
// Description: Downloads, verifies and hosts workshop games for a master server
#include <cpr/cpr.h>

#include <NoobWarrior/HttpServer/Emulator/VolunteerManager.h>

#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>
#include <NoobWarrior/Engine.h>
#include <NoobWarrior/PluginManager.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/SqlDb/SqlDb.h>
#include <NoobWarrior/Keychain/MasterKeychain.h>
#include <NoobWarrior/Keychain/Keychain.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>

#include <openssl/evp.h>
#include <sol/sol.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <future>
#include <set>
#include <type_traits>
#include <utility>

using namespace NoobWarrior;
namespace fs = std::filesystem;

namespace {

struct Options {
    bool Enabled {false};
    int MaxConcurrent {2};
    int64_t MaxDbSizeMb {512};
    int64_t CacheMaxMb {4096};
    int64_t IdleSecs {180};
    std::string MasterUrl;
    std::string MasterToken;
    std::string TrustMode { "master_only" };
    std::string Region;
    std::vector<std::string> AllowedUploaders;
    std::set<int> Eras;
    uint16_t HttpPort {8080};
    uint16_t HttpsPort {53640};
    std::string PublicHost;
    uint16_t PublicPort {0};
};

bool IsHexString(const std::string &text, size_t expectedLen) {
    if (text.size() != expectedLen)
        return false;
    return std::all_of(text.begin(), text.end(), [](unsigned char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    });
}

std::string BuildWorkshopCanonical(int64_t id, int64_t version, const std::string &hash,
                                   int64_t sizeBytes, int64_t engineDate, int64_t placeId) {
    return std::format("nw-workshop1\n{}\n{}\n{}\n{}\n{}\n{}",
        id, version, hash, sizeBytes,
        engineDate > 0 ? "date:" + std::to_string(engineDate) : std::string{},
        placeId > 0 ? std::to_string(placeId) : std::string{});
}

std::string TrimUrl(std::string url) {
    while (!url.empty() && url.back() == '/')
        url.pop_back();
    return url;
}

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

bool CanHostServer(const Engine &engine) {
    return engine.Side == EngineSide::Server ||
        (engine.Side == EngineSide::Studio && ParseEraVersion(engine.Version) >= 574);
}

template <typename Fn>
auto OnEventLoop(Core *core, Fn &&fn) -> decltype(fn()) {
    using Result = decltype(fn());
    auto promise = std::make_shared<std::promise<Result>>();
    auto future = promise->get_future();
    core->RunOnEventLoop([promise, callable = std::forward<Fn>(fn)]() mutable {
        if constexpr (std::is_void_v<Result>) {
            callable();
            promise->set_value();
        } else {
            promise->set_value(callable());
        }
    });
    if (future.wait_for(std::chrono::seconds(2)) != std::future_status::ready) {
        if constexpr (std::is_void_v<Result>)
            return;
        else
            return Result {};
    }
    return future.get();
}

Options ReadOptions(Core *core) {
    return OnEventLoop(core, [core]() {
        Options options;
        Registry *registry = core->GetRegistry();
        if (registry == nullptr)
            return options;
        options.Enabled = registry->GetKeyValue<bool>("emu.volunteer.enabled").value_or(false);
        options.MaxConcurrent = static_cast<int>(
            registry->GetKeyValue<int64_t>("emu.volunteer.max_concurrent_servers").value_or(2));
        options.MaxDbSizeMb = registry->GetKeyValue<int64_t>("emu.volunteer.max_db_size_mb").value_or(512);
        options.CacheMaxMb = registry->GetKeyValue<int64_t>("emu.volunteer.cache_max_mb").value_or(4096);
        options.IdleSecs = registry->GetKeyValue<int64_t>("emu.volunteer.idle_shutdown_secs").value_or(180);
        options.TrustMode = registry->GetKeyValue<std::string>("emu.volunteer.trust_mode").value_or("master_only");
        options.Region = registry->GetKeyValue<std::string>("emu.volunteer.region").value_or("");
        options.HttpPort = registry->GetKeyValue<uint16_t>("emu.http_port").value_or(8080);
        options.HttpsPort = registry->GetKeyValue<uint16_t>("emu.https_port").value_or(53640);
        if (auto endpoint = ServerEmulator::ParsePublicEndpoint(
                registry->GetKeyValue<std::string>("emu.public_url").value_or(""))) {
            options.PublicHost = std::move(endpoint->Host);
            options.PublicPort = endpoint->Port;
        }

        if (auto list = registry->GetKeyValue<sol::table>("emu.volunteer.allowed_uploaders")) {
            for (const auto &kv : *list) {
                if (kv.second.is<std::string>())
                    options.AllowedUploaders.push_back(kv.second.as<std::string>());
            }
        }

        for (const Engine &engine : core->GetInstalledEngines()) {
            if (CanHostServer(engine) && FindSupportedEngine(engine)) {
                const int era = ParseEraVersion(engine.Version);
                if (era > 0)
                    options.Eras.insert(era);
            }
        }

        std::vector<std::string> masters;
        if (auto list = registry->GetKeyValue<sol::table>("emu.volunteer.masters")) {
            for (const auto &kv : *list) {
                if (kv.second.is<std::string>())
                    masters.push_back(TrimUrl(kv.second.as<std::string>()));
            }
        }
        if (!masters.empty()) {
            if (MasterKeychain *keychain = core->GetMasterKeychain()) {
                for (Account &account : keychain->GetAccounts()) {
                    const std::string accountUrl = TrimUrl(account.Url);
                    for (const std::string &master : masters) {
                        if (Lower(accountUrl) == Lower(master)) {
                            options.MasterUrl = master;
                            options.MasterToken = account.Token;
                            break;
                        }
                    }
                    if (!options.MasterUrl.empty())
                        break;
                }
            }
        }
        return options;
    });
}

cpr::Header AuthHeaders(const std::string &token, const char *contentType = nullptr) {
    cpr::Header headers;
    if (!token.empty())
        headers["Cookie"] = ".ROBLOSECURITY=" + token;
    if (contentType != nullptr)
        headers["Content-Type"] = contentType;
    return headers;
}

cpr::Response PostJson(const std::string &url, const std::string &token, const nlohmann::json &body) {
    return cpr::Post(cpr::Url{url}, AuthHeaders(token, "application/json"), cpr::Body{body.dump()},
        cpr::ConnectTimeout{std::chrono::seconds(4)}, cpr::Timeout{std::chrono::seconds(15)}, cpr::VerifySsl{false});
}

std::string Sha256File(const fs::path &path) {
    std::ifstream input(path, std::ios::binary);
    if (!input)
        return {};
    EVP_MD_CTX *context = EVP_MD_CTX_new();
    if (context == nullptr)
        return {};
    if (EVP_DigestInit_ex(context, EVP_sha256(), nullptr) != 1) {
        EVP_MD_CTX_free(context);
        return {};
    }
    std::vector<char> buffer(1 << 16);
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize count = input.gcount();
        if (count > 0)
            EVP_DigestUpdate(context, buffer.data(), static_cast<size_t>(count));
    }
    if (input.bad()) {
        EVP_MD_CTX_free(context);
        return {};
    }
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int length = 0;
    EVP_DigestFinal_ex(context, digest, &length);
    EVP_MD_CTX_free(context);

    static constexpr char kHex[] = "0123456789abcdef";
    std::string text;
    text.reserve(length * 2);
    for (unsigned int i = 0; i < length; ++i) {
        text.push_back(kHex[digest[i] >> 4]);
        text.push_back(kHex[digest[i] & 0xF]);
    }
    return text;
}

void PruneCache(const fs::path &directory, uint64_t maxBytes, const std::set<fs::path> &keep) {
    std::error_code ec;
    if (!fs::is_directory(directory, ec))
        return;
    struct Entry {
        fs::file_time_type Modified;
        fs::path Path;
        uint64_t Size {0};
    };
    std::vector<Entry> entries;
    uint64_t total = 0;
    for (const auto &item : fs::directory_iterator(directory, ec)) {
        if (!item.is_regular_file(ec))
            continue;
        const uint64_t size = item.file_size(ec);
        entries.push_back({item.last_write_time(ec), item.path(), size});
        total += size;
    }
    if (total <= maxBytes)
        return;
    std::sort(entries.begin(), entries.end(),
        [](const Entry &a, const Entry &b) { return a.Modified < b.Modified; });
    for (const Entry &entry : entries) {
        if (total <= maxBytes)
            break;
        if (keep.contains(entry.Path))
            continue;
        fs::remove(entry.Path, ec);
        if (!ec)
            total -= std::min(total, entry.Size);
        ec.clear();
    }
}

bool ListContains(const std::vector<std::string> &list, const std::string &needle) {
    for (const std::string &item : list) {
        if (Lower(item) == Lower(needle))
            return true;
    }
    return false;
}

} // namespace

VolunteerManager::VolunteerManager(ServerEmulator *emulator) : mEmulator(emulator) {}

VolunteerManager::~VolunteerManager() {
    Stop();
}

void VolunteerManager::Start() {
    if (mRunning.exchange(true))
        return;
    if (Core *core = mEmulator->GetCore())
        core->Out("Volunteer", "Starting volunteer job poller");
    mThread = std::thread(&VolunteerManager::Loop, this);
}

void VolunteerManager::Stop() {
    if (!mRunning.exchange(false))
        return;
    mCv.notify_all();
    if (mThread.joinable())
        mThread.join();
    std::vector<std::string> ids;
    ids.reserve(mJobs.size());
    for (const auto &[id, _] : mJobs)
        ids.push_back(id);
    for (const std::string &id : ids)
        StopJob(id, "stopped");
}

void VolunteerManager::Loop() {
    while (mRunning.load(std::memory_order_acquire)) {
        try {
            Tick();
        } catch (const std::exception &error) {
            if (Core *core = mEmulator->GetCore())
                core->Out("Volunteer", "Volunteer tick failed: {}", error.what());
        } catch (...) {
            if (Core *core = mEmulator->GetCore())
                core->Out("Volunteer", "Volunteer tick failed with an unknown error");
        }
        std::unique_lock lock(mMutex);
        mCv.wait_for(lock, std::chrono::seconds(4), [this] {
            return !mRunning.load(std::memory_order_acquire);
        });
    }
}

void VolunteerManager::Tick() {
    Core *core = mEmulator->GetCore();
    if (core == nullptr)
        return;
    const Options options = ReadOptions(core);
    if (!options.Enabled || options.MasterUrl.empty() || options.MasterToken.empty())
        return;

    std::string masterDomain;
    if (!RegisterHost(options.MasterUrl, options.MasterToken, masterDomain, options.HttpPort, options.HttpsPort))
        return;
    Poll(options.MasterUrl, options.MasterToken, masterDomain);
    ServiceJobs();
}

bool VolunteerManager::RegisterHost(const std::string &masterUrl, const std::string &token,
                                    std::string &masterDomain, int localPort, int localHttpsPort) {
    nlohmann::json eras = nlohmann::json::array();
    const Options options = ReadOptions(mEmulator->GetCore());
    for (int era : options.Eras)
        eras.push_back(era);

    nlohmann::json active = nlohmann::json::array();
    for (const auto &[id, job] : mJobs) {
        active.push_back({
            {"JobId", id},
            {"Hash", job.Hash},
            {"PlaceId", job.PlaceId},
            {"GamePort", job.GamePort},
            {"Players", job.Players},
            {"MaxPlayers", job.MaxPlayers},
        });
    }

    Core *core = mEmulator->GetCore();
    nlohmann::json cached = nlohmann::json::array();
    {
        std::vector<std::pair<fs::file_time_type, std::string>> files;
        std::error_code ec;
        const fs::path directory = core->GetUserDataDir() / "cache" / "volunteer";
        for (const auto &entry : fs::directory_iterator(directory, ec)) {
            const std::string stem = entry.path().stem().string();
            if (entry.path().extension() == ".nwdb" && IsHexString(stem, 64))
                files.emplace_back(entry.last_write_time(ec), stem);
        }
        std::sort(files.begin(), files.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
        for (size_t i = 0; i < files.size() && i < 64; ++i)
            cached.push_back(files[i].second);
    }
    const nlohmann::json running = OnEventLoop(core, [core]() {
        nlohmann::json placeIds = nlohmann::json::array();
        if (ServerEmulator *emulator = core->GetServerEmulator())
            for (const RunningInstance &server : emulator->GetRunningGameServers())
                if (server.PlaceId.has_value())
                    placeIds.push_back(*server.PlaceId);
        return placeIds;
    });

    const int freeSlots = std::max(0, options.MaxConcurrent - static_cast<int>(mJobs.size()));
    nlohmann::json body = {
        {"Port", localPort},
        {"HttpsPort", options.PublicPort != 0 ? static_cast<int>(options.PublicPort) : localHttpsPort},
        {"MaxSlots", options.MaxConcurrent},
        {"FreeSlots", freeSlots},
        {"SupportedEras", eras},
        {"SupportsEngineDate", true},
        {"MaxDbSizeMb", options.MaxDbSizeMb},
        {"Region", options.Region},
        {"ActiveJobs", active},
        {"CachedHashes", cached},
        {"RunningPlaceIds", running},
    };
    if (!options.PublicHost.empty())
        body["PublicHost"] = options.PublicHost;

    cpr::Response response = PostJson(masterUrl + "/v1/volunteer/register", token, body);
    if (response.error.code != cpr::ErrorCode::OK || response.status_code >= 400)
        return false;
    nlohmann::json parsed = nlohmann::json::parse(response.text, nullptr, false);
    if (!parsed.is_discarded() && parsed.is_object())
        masterDomain = parsed.value("Domain", std::string{});
    if (!masterDomain.empty() && !mPinnedMasterKeys.contains(Lower(masterDomain))) {
        cpr::Response infoRes = cpr::Get(
            cpr::Url{masterUrl + "/fed/v1/info"},
            cpr::ConnectTimeout{std::chrono::seconds(4)}, cpr::Timeout{std::chrono::seconds(8)},
            cpr::VerifySsl{false});
        if (infoRes.error.code == cpr::ErrorCode::OK && infoRes.status_code < 400) {
            nlohmann::json info = nlohmann::json::parse(infoRes.text, nullptr, false);
            if (!info.is_discarded() && info.is_object()) {
                const std::string key = Lower(info.value("PublicKey", std::string{}));
                if (IsHexString(key, 64))
                    mPinnedMasterKeys[Lower(masterDomain)] = key;
            }
        }
    }
    return true;
}

void VolunteerManager::Poll(const std::string &masterUrl, const std::string &token,
                            const std::string &masterDomain) {
    cpr::Response response = cpr::Get(
        cpr::Url{masterUrl + "/v1/volunteer/poll"},
        AuthHeaders(token),
        cpr::ConnectTimeout{std::chrono::seconds(4)}, cpr::Timeout{std::chrono::seconds(15)}, cpr::VerifySsl{false});
    if (response.error.code != cpr::ErrorCode::OK || response.status_code >= 400)
        return;

    nlohmann::json parsed = nlohmann::json::parse(response.text, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object())
        return;
    const auto job = parsed.find("Job");
    if (job == parsed.end() || !job->is_object())
        return;

    const std::string jobId = job->value("JobId", std::string{});
    if (jobId.empty() || mJobs.contains(jobId))
        return;
    AcceptJob(masterUrl, token, masterDomain, *job);
}

void VolunteerManager::AcceptJob(const std::string &masterUrl, const std::string &token,
                                 const std::string &masterDomain, const nlohmann::json &payload) {
    Core *core = mEmulator->GetCore();
    const Options options = ReadOptions(core);

    const std::string jobId = payload.value("JobId", std::string{});
    const std::string hash = Lower(payload.value("Hash", std::string{}));
    const std::string origin = Lower(payload.value("OriginDomain", std::string{}));
    const std::string uploader = payload.value("UploaderIdentity", std::string{});
    const std::string publicKey = Lower(payload.value("MasterPublicKey", std::string{}));
    const std::string signature = payload.value("ManifestSignature", std::string{});
    const std::string canonical = payload.value("ManifestCanonical", std::string{});
    const int64_t submissionId = payload.value("SubmissionId", static_cast<int64_t>(0));
    const int64_t version = payload.value("Version", static_cast<int64_t>(1));
    const int64_t sizeBytes = payload.value("SizeBytes", static_cast<int64_t>(0));
    const int64_t placeId = payload.value("PlaceId", static_cast<int64_t>(0));
    const int64_t engineDate = payload.contains("EngineDate") && payload["EngineDate"].is_number_integer()
        ? payload["EngineDate"].get<int64_t>() : 0;

    auto reject = [&](const char *reason) {
        if (Core *core = mEmulator->GetCore())
            core->Out("Volunteer", "Rejecting job {}: {}", jobId, reason);
        nlohmann::json body = {
            {"JobId", jobId},
            {"State", "failed"},
            {"Error", reason},
        };
        PostJson(masterUrl + "/v1/volunteer/job-update", token, body);
    };

    if (jobId.empty() || !IsHexString(hash, 64) || submissionId <= 0 || placeId <= 0) {
        reject("invalid job");
        return;
    }
    if (sizeBytes > options.MaxDbSizeMb * 1024 * 1024) {
        reject("the database is larger than emu.volunteer.max_db_size_mb");
        return;
    }
    if (options.Eras.empty()) {
        reject("no server engine is installed");
        return;
    }
    if (options.TrustMode == "master_only") {
        if (Lower(masterDomain).empty() || origin != Lower(masterDomain)) {
            reject("that game is not from a master this volunteer trusts");
            return;
        }
    } else if (options.TrustMode == "verified_only") {
        if (!payload.value("Verified", false)) {
            reject("that game is not verified for volunteer hosting");
            return;
        }
    }
    if (!options.AllowedUploaders.empty() && !ListContains(options.AllowedUploaders, uploader)) {
        reject("that uploader is not in emu.volunteer.allowed_uploaders");
        return;
    }
    const std::string expectedCanonical = BuildWorkshopCanonical(submissionId, version, hash, sizeBytes, engineDate, placeId);
    if (!canonical.empty() && canonical != expectedCanonical) {
        reject("the manifest fields do not match the signed payload");
        return;
    }
    std::string verifyKey = publicKey;
    if (auto pinned = mPinnedMasterKeys.find(origin); pinned != mPinnedMasterKeys.end()) {
        if (!verifyKey.empty() && verifyKey != pinned->second) {
            reject("manifest key does not match the pinned master key");
            return;
        }
        verifyKey = pinned->second;
    }
    if (!IsHexString(verifyKey, 64) || signature.empty() ||
        !AuthUtil::Ed25519Verify(verifyKey, expectedCanonical, signature)) {
        reject("the manifest signature is not valid");
        return;
    }

    nlohmann::json dependencies = nlohmann::json::array();
    if (payload.contains("Dependencies") && payload["Dependencies"].is_array())
        dependencies = payload["Dependencies"];
    if (!dependencies.empty()) {
        const bool installed = OnEventLoop(core, [core, dependencies]() {
            for (const auto &dependency : dependencies) {
                const std::string id = dependency.is_string()
                    ? dependency.get<std::string>() : dependency.value("id", std::string{});
                if (id.empty() || core->GetPluginManager() == nullptr ||
                    core->GetPluginManager()->GetPluginFromIdentifier(id) == nullptr)
                    return false;
            }
            return true;
        });
        if (!installed) {
            reject("the game depends on a plugin that is not installed");
            return;
        }
    }

    const fs::path directory = core->GetUserDataDir() / "cache" / "volunteer";
    std::error_code ec;
    fs::create_directories(directory, ec);
    const fs::path path = directory / (hash + ".nwdb");

    Job job;
    job.JobId = jobId;
    job.MasterUrl = masterUrl;
    job.MasterToken = token;
    job.Hash = hash;
    job.Name = payload.value("Name", std::string{});
    job.UploaderIdentity = uploader;
    job.DownloadUrl = payload.value("DownloadUrl", std::string{});
    job.ManifestSignature = signature;
    job.ManifestCanonical = expectedCanonical;
    job.MasterPublicKey = verifyKey;
    job.Path = path.string();
    job.SubmissionId = submissionId;
    job.SizeBytes = sizeBytes;
    job.PlaceId = placeId;
    job.MaxPlayers = payload.value("MaxPlayers", 16);
    job.Dependencies = dependencies;
    job.Players = 0;
    job.StartedAt = std::time(nullptr);

    Report(job, "downloading");

    if (!(fs::is_regular_file(path, ec) && Lower(Sha256File(path)) == hash)) {
        const std::string downloadUrl = payload.value("DownloadUrl", std::string{});
        if (downloadUrl.rfind("http://", 0) != 0 && downloadUrl.rfind("https://", 0) != 0) {
            reject("the master sent an invalid download url");
            return;
        }
        fs::path partial = path;
        partial += ".part";
        std::ofstream output(partial, std::ios::binary | std::ios::trunc);
        if (!output) {
            reject("could not open the volunteer cache for writing");
            return;
        }
        cpr::Response response = cpr::Download(output, cpr::Url{downloadUrl},
            cpr::ConnectTimeout{std::chrono::seconds(5)}, cpr::VerifySsl{false},
            cpr::ProgressCallback([this](cpr::cpr_pf_arg_t, cpr::cpr_pf_arg_t, cpr::cpr_pf_arg_t,
                                         cpr::cpr_pf_arg_t, intptr_t) -> bool {
                return mRunning.load(std::memory_order_acquire);
            }));
        output.close();
        if (response.error.code != cpr::ErrorCode::OK || response.status_code >= 400) {
            fs::remove(partial, ec);
            reject("the workshop download failed");
            return;
        }
        if (Lower(Sha256File(partial)) != hash) {
            fs::remove(partial, ec);
            reject("the downloaded file does not match its hash");
            return;
        }
        fs::remove(path, ec);
        ec.clear();
        fs::rename(partial, path, ec);
        if (ec) {
            fs::remove(partial, ec);
            reject("could not move the download into place");
            return;
        }
    }

    std::set<fs::path> keepPaths;
    keepPaths.insert(path);
    for (const auto &[_, activeJob] : mJobs)
        keepPaths.insert(fs::path(activeJob.Path));
    PruneCache(directory, static_cast<uint64_t>(std::max<int64_t>(0, options.CacheMaxMb)) * 1024 * 1024, keepPaths);

    mJobs[jobId] = job;

    const auto started = OnEventLoop(core, [core, path = job.Path, placeId, engineDate]() {
        ServerEmulator *emulator = core->GetServerEmulator();
        if (emulator == nullptr)
            return std::pair<bool, std::string>{false, "server emulator is not running"};
        for (const RunningInstance &running : emulator->GetRunningGameServers()) {
            if (running.PlaceId == placeId)
                return std::pair<bool, std::string>{false, "that place is already running on this host"};
        }
        EmuDbManager *manager = core->GetEmuDbManager();
        if (manager == nullptr || manager->GetMountedDatabases().empty())
            return std::pair<bool, std::string>{false, "no master database is mounted"};
        const bool mountedHere = manager->GetDbFromFilePath(path) == nullptr;
        if (mountedHere) {
            const unsigned int priority = static_cast<unsigned int>(manager->GetMountedDatabases().size());
            const SqlDb::FailReason reason = manager->MountOwned(fs::path(path), priority,
                EmuDbManager::MountInfo{"__volunteer__", "", true}, SqlDb::OpenMode::ReadOnly);
            if (reason != SqlDb::FailReason::None)
                return std::pair<bool, std::string>{false, "could not mount the workshop database"};
        }
        std::string error;
        const auto era = emulator->ChooseEraForPlace(placeId, engineDate, false);
        auto *database = manager->GetDbFromFilePath(path);
        if (!database || manager->GetFirstDbWhereItemExists(ItemType::Asset, placeId) != database)
            error = "the starting place is missing or conflicts with another mounted game";
        else if (emulator->EnsureGameServer(placeId, &error, era, false))
            return std::pair<bool, std::string>{true, std::string{}};
        if (mountedHere && database && manager->Unmount(database))
            delete database;
        return std::pair<bool, std::string>{false, error.empty() ? "could not start the game server" : error};
    });

    if (!started.first) {
        if (Core *core = mEmulator->GetCore())
            core->Out("Volunteer", "Job {} could not start: {}", jobId, started.second);
        Report(job, "failed", started.second);
        mJobs.erase(jobId);
        return;
    }
    mJobs[jobId].Ready = false;
    Report(mJobs[jobId], "starting");
}

void VolunteerManager::Report(const Job &job, const char *state, const std::string &error) {
    if (job.MasterUrl.empty() || job.MasterToken.empty())
        return;
    nlohmann::json body = {
        {"JobId", job.JobId},
        {"State", state},
        {"EngineVersion", job.EngineVersion},
        {"Players", job.Players},
        {"GamePort", job.GamePort},
    };
    if (!error.empty())
        body["Error"] = error;
    PostJson(job.MasterUrl + "/v1/volunteer/job-update", job.MasterToken, body);
}

void VolunteerManager::ServiceJobs() {
    if (mJobs.empty())
        return;

    Core *core = mEmulator->GetCore();
    const Options options = ReadOptions(core);
    std::vector<RunningInstance> servers = mEmulator->GetRunningGameServers();
    const time_t now = std::time(nullptr);

    std::vector<std::string> toStop;
    std::vector<std::string> toFail;
    for (auto &[id, job] : mJobs) {
        const RunningInstance *match = nullptr;
        for (const RunningInstance &server : servers) {
            if (server.PlaceId != job.PlaceId || !server.Port.has_value() || *server.Port == 0)
                continue;
            if (job.GamePort != 0 && static_cast<int>(*server.Port) != job.GamePort)
                continue;
            match = &server;
            break;
        }

        if (match == nullptr) {
            if (job.Ready)
                toStop.push_back(id);
            else if (now - job.StartedAt > 120)
                toFail.push_back(id);
            continue;
        }

        const int players = match->PlayerIds.has_value() ? static_cast<int>(match->PlayerIds->size()) : 0;
        if (!job.Ready) {
            job.EngineVersion = match->Version;
            job.GamePort = static_cast<int>(*match->Port);
            job.Ready = true;
            job.IdleSince = 0;
        }
        job.Players = players;
        if (players == 0) {
            if (job.IdleSince == 0)
                job.IdleSince = now;
            else if (options.IdleSecs > 0 && now - job.IdleSince >= options.IdleSecs) {
                toStop.push_back(id);
                continue;
            }
        } else {
            job.IdleSince = 0;
        }
        Report(job, "ready");
    }

    for (const std::string &id : toStop) {
        if (mJobs.contains(id))
            StopJob(id, "stopped");
    }
    for (const std::string &id : toFail) {
        if (mJobs.contains(id))
            StopJob(id, "failed");
    }
}

void VolunteerManager::StopJob(const std::string &jobId, const char *state) {
    auto found = mJobs.find(jobId);
    if (found == mJobs.end())
        return;
    Job job = found->second;
    mJobs.erase(found);

    bool pathStillUsed = false;
    for (const auto &[_, other] : mJobs) {
        if (other.Path == job.Path) {
            pathStillUsed = true;
            break;
        }
    }

    Core *core = mEmulator->GetCore();
    OnEventLoop(core, [core, job, pathStillUsed]() {
        ServerEmulator *emulator = core->GetServerEmulator();
        if (emulator != nullptr) {
            for (const RunningInstance &server : emulator->GetRunningGameServers()) {
                if (server.PlaceId == job.PlaceId && server.Port.has_value() &&
                    (job.GamePort == 0 || static_cast<int>(*server.Port) == job.GamePort)) {
                    emulator->StopGameServer(server.Pid);
                    break;
                }
            }
        }
        if (!pathStillUsed) {
            if (EmuDbManager *manager = core->GetEmuDbManager()) {
                if (EmuDb *database = manager->GetDbFromFilePath(job.Path); database && manager->Unmount(database))
                    delete database;
            }
        }
    });
    Report(job, state);
}
