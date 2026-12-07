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
// File: StudioServerPlaceCacheTest.cpp
// Started by: Hattozo
// Started on: 8/18/2025
// Description: Prepared Studio server place cache and atomic publication tests.
#include <NoobWarrior/Roblox/FileFormat/StudioServerPlaceCache.h>
#include <NoobWarrior/Roblox/FileFormat/StudioServerPlace.h>
#include <NoobWarrior/Roblox/FileFormat/RobloxFile.h>
#include <NoobWarrior/EmuDb/EmuDb.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Paths.h>
#include <NoobWarrior/Registry.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#if (defined(__unix__) || defined(__APPLE__)) && !defined(__ANDROID__)
#include <pwd.h>
#include <unistd.h>
#endif

namespace {
class TemporaryCacheDirectory {
public:
    TemporaryCacheDirectory() {
        Path = std::filesystem::temp_directory_path() /
            ("noobwarrior-studio-cache-test-" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(Path);
    }

    ~TemporaryCacheDirectory() {
        std::error_code code;
        std::filesystem::remove_all(Path, code);
    }

    std::filesystem::path Path;
};

std::vector<unsigned char> MinimalXmlPlace(std::string_view marker = {}) {
    const std::string xml = "<?xml version=\"1.0\"?><roblox version=\"4\"><Meta name=\"Marker\">" +
                            std::string(marker) + "</Meta></roblox>";
    return {xml.begin(), xml.end()};
}

std::vector<unsigned char> ReadFile(const std::filesystem::path &path) {
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}
} // namespace

TEST(StudioServerPlaceCache, KeyIncludesEveryBootstrapFieldAndSchema) {
    NoobWarrior::StudioServerBootstrap bootstrap;
    bootstrap.Plans = {"[{\"name\":\"A\"}]"};
    bootstrap.Scripts.push_back({"One", "Script", "return 1", "ServerScriptService", true});
    bootstrap.Scripts.push_back({"Two", "LocalScript", "return 2", "StarterPlayerScripts", false});
    bootstrap.Models.push_back({
        "/models/ModelOne.rbxm", {{"ServerScriptService", "ServerScriptService"}},
        {0x01, 0x02, 0x03}, "RenamedRoot",
    });
    bootstrap.Models.push_back({
        "/models/ModelTwo.rbxm", {{"ReplicatedStorage", "ReplicatedStorage"}},
        {0x04, 0x05}, {},
    });

    const std::string base =
        NoobWarrior::ComputeStudioServerPlaceCacheKey(
            "source-sha256", bootstrap, "version-749|0.749.0.7491426");
    ASSERT_EQ(64u, base.size());
    auto expectChanged = [&](const NoobWarrior::StudioServerBootstrap &changed) {
        EXPECT_NE(base, NoobWarrior::ComputeStudioServerPlaceCacheKey(
                            "source-sha256", changed,
                            "version-749|0.749.0.7491426"));
    };

    auto changed = bootstrap;
    changed.Plans.push_back("[]");
    expectChanged(changed);
    changed = bootstrap;
    changed.Plans[0].push_back('x');
    expectChanged(changed);
    changed = bootstrap;
    changed.Scripts[0].Key.push_back('x');
    expectChanged(changed);
    changed = bootstrap;
    changed.Scripts[0].ClassName = "ModuleScript";
    expectChanged(changed);
    changed = bootstrap;
    changed.Scripts[0].Source.push_back('x');
    expectChanged(changed);
    changed = bootstrap;
    changed.Scripts[0].ParentClassName = "StarterPlayerScripts";
    expectChanged(changed);
    changed = bootstrap;
    changed.Scripts[0].Disabled = false;
    expectChanged(changed);
    changed = bootstrap;
    std::swap(changed.Scripts[0], changed.Scripts[1]);
    expectChanged(changed);
    changed = bootstrap;
    changed.Models[0].SourcePath.push_back('x');
    expectChanged(changed);
    changed = bootstrap;
    changed.Models[0].ParentPath[0].Name.push_back('x');
    expectChanged(changed);
    changed = bootstrap;
    changed.Models[0].ParentPath[0].ClassName.push_back('x');
    expectChanged(changed);
    changed = bootstrap;
    changed.Models[0].SingleRootName.push_back('x');
    expectChanged(changed);
    changed = bootstrap;
    changed.Models[0].Data.push_back(0x04);
    expectChanged(changed);
    changed = bootstrap;
    std::swap(changed.Models[0], changed.Models[1]);
    expectChanged(changed);

    EXPECT_NE(base, NoobWarrior::ComputeStudioServerPlaceCacheKey(
                        "other-source", bootstrap,
                        "version-749|0.749.0.7491426"));
    EXPECT_NE(base, NoobWarrior::ComputeStudioServerPlaceCacheKey(
                        "source-sha256", bootstrap, "version-749|0.749.0.7491426",
                        NoobWarrior::kStudioServerPlaceCacheSchema + 1));
    EXPECT_NE(base, NoobWarrior::ComputeStudioServerPlaceCacheKey(
                        "source-sha256", bootstrap,
                        "version-574|0.574.0.5740446"));
}

TEST(StudioServerPlaceCache, StoresAndPublishesImmutableEntry) {
    TemporaryCacheDirectory temporary;
    const std::filesystem::path cache = temporary.Path / "cache";
    const std::filesystem::path launch = temporary.Path / "Roblox" / "server.rbxl";
    NoobWarrior::StudioServerBootstrap bootstrap;
    bootstrap.Plans = {"[{\"name\":\"C\"}]"};
    const std::string key =
        NoobWarrior::ComputeStudioServerPlaceCacheKey(
            "source-sha256", bootstrap, "studio");
    const std::vector<unsigned char> place = MinimalXmlPlace("cached");

    std::string error;
    uint64_t bytes = 0;
    EXPECT_EQ(NoobWarrior::StudioServerPlaceCacheResponse::Miss,
              NoobWarrior::PublishCachedStudioServerPlace(
                  cache, key, launch, &bytes, &error));
    ASSERT_TRUE(NoobWarrior::StoreStudioServerPlaceCache(cache, key, place, &error)) << error;
    const std::filesystem::path entry =
        NoobWarrior::StudioServerPlaceCacheEntry(cache, key);
    ASSERT_TRUE(std::filesystem::exists(entry));
    const auto oldCacheTime = std::filesystem::file_time_type::clock::now() -
        std::chrono::hours(24);
    std::filesystem::last_write_time(entry, oldCacheTime);

    ASSERT_EQ(NoobWarrior::StudioServerPlaceCacheResponse::Hit,
              NoobWarrior::PublishCachedStudioServerPlace(
                  cache, key, launch, &bytes, &error)) << error;
    EXPECT_EQ(place.size(), bytes);
    EXPECT_EQ(place, ReadFile(launch));

    const std::vector<unsigned char> replacement = MinimalXmlPlace("modified launch file");
    ASSERT_TRUE(NoobWarrior::PublishStudioServerPlace(launch, replacement, &error)) << error;
    ASSERT_EQ(NoobWarrior::StudioServerPlaceCacheResponse::Hit,
              NoobWarrior::PublishCachedStudioServerPlace(
                  cache, key, launch, &bytes, &error)) << error;
    EXPECT_EQ(place, ReadFile(launch));
    EXPECT_GT(std::filesystem::last_write_time(entry), oldCacheTime);

    for (const auto &item : std::filesystem::recursive_directory_iterator(temporary.Path))
        EXPECT_EQ(std::string::npos, item.path().filename().string().find(".tmp-"));
}

TEST(StudioServerPlaceCache, RejectsInvalidOrIncompleteEntries) {
    TemporaryCacheDirectory temporary;
    const std::filesystem::path cache = temporary.Path / "cache";
    const std::filesystem::path launch = temporary.Path / "server.rbxl";
    NoobWarrior::StudioServerBootstrap bootstrap;
    const std::string key =
        NoobWarrior::ComputeStudioServerPlaceCacheKey(
            "source-sha256", bootstrap, "studio");
    std::filesystem::create_directories(cache);
    {
        std::ofstream stream(NoobWarrior::StudioServerPlaceCacheEntry(cache, key),
                             std::ios::binary);
        stream << "not a Roblox place";
    }

    std::string error;
    EXPECT_EQ(NoobWarrior::StudioServerPlaceCacheResponse::Miss,
              NoobWarrior::PublishCachedStudioServerPlace(
                  cache, key, launch, nullptr, &error));
    EXPECT_FALSE(std::filesystem::exists(launch));
}

TEST(StudioServerPlaceCache, SourceHashMatchesSha256Identity) {
    const std::vector<unsigned char> place = MinimalXmlPlace("hash me");
    const std::string hash = NoobWarrior::ComputeStudioServerPlaceSourceHash(place);
    EXPECT_EQ(64u, hash.size());
    EXPECT_NE(hash, NoobWarrior::ComputeStudioServerPlaceSourceHash(
                        MinimalXmlPlace("different")));
}

TEST(StudioServerPlaceCache, EmptyBootstrapStillEnablesHttpService) {
    TemporaryCacheDirectory temporary;
    const std::filesystem::path launch = temporary.Path / "server.rbxl";
    const std::vector<unsigned char> source = MinimalXmlPlace("http-enabled");
    const std::string sourceHash =
        NoobWarrior::ComputeStudioServerPlaceSourceHash(source);
    NoobWarrior::StudioServerBootstrap bootstrap;

    std::string error;
    ASSERT_EQ(NoobWarrior::StudioServerPlacePreparationResponse::Built,
              NoobWarrior::PrepareStudioServerPlace(
                  sourceHash, bootstrap, "studio", temporary.Path / "cache", launch,
                  [&](std::vector<unsigned char> &place, std::string *) {
                      place = source;
                      return true;
                  }, nullptr, &error)) << error;

    std::unique_ptr<NoobWarrior::Roblox::RobloxFile> reopened;
    ASSERT_EQ(NoobWarrior::Roblox::FileResponse::Success,
              NoobWarrior::Roblox::RobloxFile::Open(reopened, ReadFile(launch)));
    NoobWarrior::Roblox::Instance *httpService = nullptr;
    for (NoobWarrior::Roblox::Instance *instance : reopened->GetDescendants()) {
        if (instance->ClassName == "HttpService") {
            httpService = instance;
            break;
        }
    }
    ASSERT_NE(nullptr, httpService);
    EXPECT_TRUE(httpService->GetPropertyValue<bool>("HttpEnabled"));
}

TEST(StudioServerPlaceCache, PreparationSkipsLoaderOnWarmHit) {
    TemporaryCacheDirectory temporary;
    const std::filesystem::path cache = temporary.Path / "cache";
    const std::filesystem::path launch = temporary.Path / "Roblox" / "server.rbxl";
    const std::vector<unsigned char> source = MinimalXmlPlace("source");
    const std::string sourceHash =
        NoobWarrior::ComputeStudioServerPlaceSourceHash(source);
    NoobWarrior::StudioServerBootstrap bootstrap;
    bootstrap.Plans = {"[{\"name\":\"A\"}]"};
    std::atomic_int loads {0};
    auto loader = [&](std::vector<unsigned char> &place, std::string *) {
        ++loads;
        place = source;
        return true;
    };

    std::string error;
    uint64_t bytes = 0;
    EXPECT_EQ(NoobWarrior::StudioServerPlacePreparationResponse::Built,
              NoobWarrior::PrepareStudioServerPlace(
                  sourceHash, bootstrap, "studio-749", cache, launch,
                  loader, &bytes, &error)) << error;
    EXPECT_EQ(1, loads.load());
    ASSERT_GT(bytes, source.size());

    EXPECT_EQ(NoobWarrior::StudioServerPlacePreparationResponse::CacheHit,
              NoobWarrior::PrepareStudioServerPlace(
                  sourceHash, bootstrap, "studio-749", cache, launch,
                  loader, &bytes, &error)) << error;
    EXPECT_EQ(1, loads.load());

    std::unique_ptr<NoobWarrior::Roblox::RobloxFile> reopened;
    EXPECT_EQ(NoobWarrior::Roblox::FileResponse::Success,
              NoobWarrior::Roblox::RobloxFile::Open(reopened, ReadFile(launch)));
}

TEST(StudioServerPlaceCache, TruncatedEntryIsRebuilt) {
    TemporaryCacheDirectory temporary;
    const std::filesystem::path cache = temporary.Path / "cache";
    const std::filesystem::path launch = temporary.Path / "server.rbxl";
    const std::vector<unsigned char> source = MinimalXmlPlace("source");
    const std::string sourceHash =
        NoobWarrior::ComputeStudioServerPlaceSourceHash(source);
    NoobWarrior::StudioServerBootstrap bootstrap;
    bootstrap.Plans = {"[{\"name\":\"A\"}]"};
    int loads = 0;
    auto loader = [&](std::vector<unsigned char> &place, std::string *) {
        ++loads;
        place = source;
        return true;
    };

    std::string error;
    ASSERT_EQ(NoobWarrior::StudioServerPlacePreparationResponse::Built,
              NoobWarrior::PrepareStudioServerPlace(
                  sourceHash, bootstrap, "studio", cache, launch,
                  loader, nullptr, &error)) << error;
    const std::string key = NoobWarrior::ComputeStudioServerPlaceCacheKey(
        sourceHash, bootstrap, "studio");
    const std::filesystem::path entry =
        NoobWarrior::StudioServerPlaceCacheEntry(cache, key);
    const std::vector<unsigned char> prepared = ReadFile(entry);
    ASSERT_GT(prepared.size(), 32u);
    {
        std::ofstream truncated(entry, std::ios::binary | std::ios::trunc);
        truncated.write(reinterpret_cast<const char *>(prepared.data()), 24);
    }

    EXPECT_EQ(NoobWarrior::StudioServerPlacePreparationResponse::Built,
              NoobWarrior::PrepareStudioServerPlace(
                  sourceHash, bootstrap, "studio", cache, launch,
                  loader, nullptr, &error)) << error;
    EXPECT_EQ(2, loads);
    EXPECT_EQ(prepared, ReadFile(entry));
}

TEST(StudioServerPlaceCache, SourceHashMismatchPublishesNothing) {
    TemporaryCacheDirectory temporary;
    const std::filesystem::path launch = temporary.Path / "server.rbxl";
    const std::vector<unsigned char> source = MinimalXmlPlace("source");
    NoobWarrior::StudioServerBootstrap bootstrap;
    auto loader = [&](std::vector<unsigned char> &place, std::string *) {
        place = source;
        return true;
    };

    std::string error;
    EXPECT_EQ(NoobWarrior::StudioServerPlacePreparationResponse::Failed,
              NoobWarrior::PrepareStudioServerPlace(
                  std::string(64, '0'), bootstrap, "studio",
                  temporary.Path / "cache", launch, loader, nullptr, &error));
    EXPECT_NE(std::string::npos, error.find("DataHash"));
    EXPECT_FALSE(std::filesystem::exists(launch));
}

// Content addressing removes the need for a cross-process build lock: every builder of one key
// produces the same bytes, and both the cache store and the launch publication land through an
// atomic rename. A cold cache may therefore be built more than once, which is redundant work
// rather than a correctness problem.
TEST(StudioServerPlaceCache, ConcurrentPreparationConvergesOnIdenticalOutput) {
    TemporaryCacheDirectory temporary;
    const std::filesystem::path cache = temporary.Path / "cache";
    const std::filesystem::path launch = temporary.Path / "server.rbxl";
    const std::vector<unsigned char> source = MinimalXmlPlace("source");
    const std::string sourceHash =
        NoobWarrior::ComputeStudioServerPlaceSourceHash(source);
    NoobWarrior::StudioServerBootstrap bootstrap;
    bootstrap.Plans = {"[{\"name\":\"A\"}]"};
    std::atomic_int loads {0};
    auto loader = [&](std::vector<unsigned char> &place, std::string *) {
        ++loads;
        std::this_thread::yield();
        place = source;
        return true;
    };

    std::array<NoobWarrior::StudioServerPlacePreparationResponse, 4> responses {};
    std::array<std::string, 4> errors;
    std::array<std::thread, 4> threads;
    for (size_t index = 0; index < threads.size(); ++index) {
        threads[index] = std::thread([&, index] {
            responses[index] = NoobWarrior::PrepareStudioServerPlace(
                sourceHash, bootstrap, "studio", cache, launch,
                loader, nullptr, &errors[index]);
        });
    }
    for (std::thread &thread : threads)
        thread.join();

    for (size_t index = 0; index < responses.size(); ++index) {
        EXPECT_NE(NoobWarrior::StudioServerPlacePreparationResponse::Failed,
                  responses[index]) << errors[index];
    }
    EXPECT_GE(loads.load(), 1);
    EXPECT_LE(loads.load(), static_cast<int>(threads.size()));
    EXPECT_GE(std::ranges::count(
                  responses, NoobWarrior::StudioServerPlacePreparationResponse::Built), 1);

    const std::string key = NoobWarrior::ComputeStudioServerPlaceCacheKey(
        sourceHash, bootstrap, "studio");
    const std::vector<unsigned char> prepared =
        ReadFile(NoobWarrior::StudioServerPlaceCacheEntry(cache, key));
    ASSERT_FALSE(prepared.empty());
    EXPECT_EQ(prepared, ReadFile(launch));

    std::unique_ptr<NoobWarrior::Roblox::RobloxFile> reopened;
    EXPECT_EQ(NoobWarrior::Roblox::FileResponse::Success,
              NoobWarrior::Roblox::RobloxFile::Open(reopened, ReadFile(launch)));

    for (const auto &item : std::filesystem::recursive_directory_iterator(temporary.Path))
        EXPECT_EQ(std::string::npos, item.path().filename().string().find(".tmp-"));
}

#if (defined(__unix__) || defined(__APPLE__)) && !defined(__ANDROID__)
namespace {
class ScopedEnvVar {
public:
    explicit ScopedEnvVar(const char *name) : mName(name) {
        if (const char *existing = std::getenv(name); existing != nullptr)
            mOriginal = std::string(existing);
    }

    ~ScopedEnvVar() {
        if (mOriginal.has_value())
            setenv(mName.c_str(), mOriginal->c_str(), 1);
        else
            unsetenv(mName.c_str());
    }

    void Set(const char *value) { setenv(mName.c_str(), value, 1); }
    void Unset() { unsetenv(mName.c_str()); }

private:
    std::string mName;
    std::optional<std::string> mOriginal;
};

class TestCoreForServerRbxl : public NoobWarrior::Core {
public:
    explicit TestCoreForServerRbxl(NoobWarrior::Init init) : NoobWarrior::Core(std::move(init)) {}
    using NoobWarrior::Core::WriteServerRbxl;
};
} // namespace

TEST(StudioServerPlaceCache, WriteServerRbxlOnUnixWithoutUsernameEnvAndWithCustomWinePrefix) {
    TemporaryCacheDirectory temporary;
    NoobWarrior::Init init {};
    init.UserDataDir = temporary.Path.string();
    init.InstallDataDir = temporary.Path.string();
    init.LoadPlugins = false;
    init.AutoStartServerEmulator = false;
    init.AutocreateCert = false;
    init.EnableKeychain = false;

    TestCoreForServerRbxl core(init);
    ASSERT_FALSE(core.Fail());

    auto *db = new NoobWarrior::EmuDb(":memory:");
    ASSERT_FALSE(db->Fail());
    const std::vector<unsigned char> place = MinimalXmlPlace("unix-server-rbxl");
    ASSERT_EQ(NoobWarrior::SqlDb::Response::Success,
              db->AddItem(NoobWarrior::ItemType::Asset, {
                  {"Id", 1818},
                  {"Name", "TestPlace"},
                  {"Type", static_cast<int>(NoobWarrior::Roblox::AssetType::Place)},
              }));
    ASSERT_EQ(NoobWarrior::SqlDb::Response::Success, db->AttachDataToAsset(1818, 0, place));
    ASSERT_TRUE(core.GetEmuDbManager()->Mount(db, 0));

    ScopedEnvVar usernameGuard("USERNAME");
    ScopedEnvVar userGuard("USER");
    ScopedEnvVar lognameGuard("LOGNAME");
    usernameGuard.Unset();
    userGuard.Set("testwineuser");

    ASSERT_TRUE(core.WriteServerRbxl(1818, 0, {}, {}, "0.749"));
    const std::filesystem::path defaultServerRbxl =
        temporary.Path / NW_PATH_WINE_PREFIX / "drive_c" / "users" / "testwineuser" /
        "AppData" / "Local" / "Roblox" / "server.rbxl";
    EXPECT_TRUE(std::filesystem::is_regular_file(defaultServerRbxl));

    // Also verify custom wine.prefix and fallback to getpwuid when USER/LOGNAME/USERNAME are unset.
    const std::filesystem::path customPrefix = temporary.Path / "custom-prefix";
    core.GetRegistry()->SetKeyValue<std::string>("wine.prefix", customPrefix.string());
    userGuard.Unset();
    lognameGuard.Unset();

    const struct passwd *pw = getpwuid(getuid());
    ASSERT_NE(pw, nullptr);
    ASSERT_NE(pw->pw_name, nullptr);
    const std::string expectedPwUser(pw->pw_name);

    ASSERT_TRUE(core.WriteServerRbxl(1818, 0, {}, {}, "0.749"));
    const std::filesystem::path customServerRbxl =
        customPrefix / "drive_c" / "users" / expectedPwUser /
        "AppData" / "Local" / "Roblox" / "server.rbxl";
    EXPECT_TRUE(std::filesystem::is_regular_file(customServerRbxl));
}
#endif
