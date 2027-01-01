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
// File: EngineDownloadTest.cpp
// Started by: Hattozo
// Started on: 12/31/2026
// Description: Unit tests for engine download matching (Windows & modern Android Runtime) and
//              engine archive extraction safety (path traversal, size cap, cancellation).
#include <NoobWarrior/Engine.h>

#include <gtest/gtest.h>
#include <zip.h>

#include <atomic>
#include <deque>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace NoobWarrior;

namespace {

Engine MakeEngine(EngineSide side, EngineOs os, EngineArchitecture arch,
                  const std::string &version, const std::string &hash) {
    Engine e {};
    e.Side = side;
    e.Os = os;
    e.Architecture = arch;
    e.Version = version;
    e.Hash = hash;
    return e;
}

class TempZip {
public:
    TempZip() {
        const ::testing::TestInfo *info = ::testing::UnitTest::GetInstance()->current_test_info();
        const std::string name = info != nullptr ? info->name() : "unknown";
        mPath = std::filesystem::temp_directory_path() / ("nw_enginedl_" + name + ".zip");
        mStaging = std::filesystem::temp_directory_path() / ("nw_enginedl_stage_" + name);
        std::error_code ec;
        std::filesystem::remove(mPath, ec);
        std::filesystem::remove_all(mStaging, ec);
    }
    ~TempZip() {
        std::error_code ec;
        std::filesystem::remove(mPath, ec);
        std::filesystem::remove_all(mStaging, ec);
    }

    bool Add(const std::string &entryName, const std::string &contents) {
        int err = 0;
        zip_t *archive = zip_open(mPath.string().c_str(), ZIP_CREATE, &err);
        if (archive == nullptr)
            return false;
        mBlobs.push_back(contents);
        const std::string &stored = mBlobs.back();
        zip_source_t *source = zip_source_buffer(archive, stored.data(), stored.size(), 0);
        if (source == nullptr) {
            zip_discard(archive);
            return false;
        }
        zip_int64_t idx = zip_file_add(archive, entryName.c_str(), source, ZIP_FL_ENC_UTF_8 | ZIP_FL_OVERWRITE);
        if (idx < 0) {
            zip_source_free(source);
            zip_discard(archive);
            return false;
        }
        return zip_close(archive) == 0;
    }

    const std::filesystem::path &ZipPath() const { return mPath; }
    const std::filesystem::path &StagingDir() const { return mStaging; }

private:
    std::filesystem::path mPath;
    std::filesystem::path mStaging;
    std::deque<std::string> mBlobs;
};

class TempDir {
public:
    explicit TempDir(const std::string &suffix) {
        const ::testing::TestInfo *info = ::testing::UnitTest::GetInstance()->current_test_info();
        const std::string name = info != nullptr ? info->name() : "unknown";
        mPath = std::filesystem::temp_directory_path() / ("nw_enginedl_dir_" + name + "_" + suffix);
        std::error_code ec;
        std::filesystem::remove_all(mPath, ec);
        std::filesystem::create_directories(mPath, ec);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(mPath, ec);
    }
    const std::filesystem::path &Path() const { return mPath; }

private:
    std::filesystem::path mPath;
};

} // namespace

TEST(EngineDownload, SupportedDownloadRequests) {
    Engine win574 = MakeEngine(EngineSide::Client, EngineOs::Windows, EngineArchitecture::x86,
                               "0.574.0.5740446", "");
    EXPECT_TRUE(IsSupportedEngineDownload(win574));
    win574.Version = "0.574.0";
    EXPECT_TRUE(IsSupportedEngineDownload(win574));
    // A full unsupported build inside a supported era must still prompt.
    win574.Version = "0.574.0.9999999";
    EXPECT_FALSE(IsSupportedEngineDownload(win574));
    win574.Version = "0.719.0.7191339";
    EXPECT_FALSE(IsSupportedEngineDownload(win574));
    // A non-empty hash that does not match a supported build must not fall back to version.
    win574.Version = "0.574.0.5740446";
    win574.Hash = "version-custom-modded";
    EXPECT_FALSE(IsSupportedEngineDownload(win574));

    // Windows offers omit architecture; supported 64-bit Studio builds still resolve.
    Engine winStudio = MakeEngine(EngineSide::Studio, EngineOs::Windows, EngineArchitecture::x86,
                                  "0.749.0.7491426", "");
    EXPECT_TRUE(IsSupportedEngineDownload(winStudio));

    Engine android = MakeEngine(EngineSide::Client, EngineOs::Android, EngineArchitecture::x86_64,
                                "0.749.0.7491426", "");
    EXPECT_TRUE(IsSupportedEngineDownload(android));
    android.Version = "0.749.0";
    EXPECT_TRUE(IsSupportedEngineDownload(android));
    android.Version = "2.748.1527";
    EXPECT_TRUE(IsSupportedEngineDownload(android));
    android.Version = "0.747.0.123456";
    EXPECT_FALSE(IsSupportedEngineDownload(android));
    android.Version = "0.749.0.9999999";
    EXPECT_FALSE(IsSupportedEngineDownload(android));

    // Architectures without a compiled-in digest must not be treated as verified.
    Engine androidArm = MakeEngine(EngineSide::Client, EngineOs::Android, EngineArchitecture::arm64,
                                   "0.749.0.7491426", "");
    EXPECT_EQ(IsSupportedEngineDownload(androidArm),
              FindSupportedEngineCodeDigest(MakeEngine(EngineSide::Client, EngineOs::Android,
                                                       EngineArchitecture::arm64, "2.748.1527", "")) != nullptr);
}

TEST(EngineDownload, PickWindowsExactAndSameEraOnly) {
    const std::vector<Engine> installed = {
        MakeEngine(EngineSide::Client, EngineOs::Windows, EngineArchitecture::x86, "0.463.0.417004", "ver-463"),
        MakeEngine(EngineSide::Client, EngineOs::Windows, EngineArchitecture::x86, "0.574.0.5740446", "ver-574"),
        MakeEngine(EngineSide::Studio, EngineOs::Windows, EngineArchitecture::x86_64, "0.749.0.7491426", "studio-749"),
    };

    Engine want {};
    want.Side = EngineSide::Client;
    want.Os = EngineOs::Windows;
    want.Version = "0.574.0";
    auto match = PickDownloadableEngine(installed, want);
    ASSERT_TRUE(match.has_value());
    EXPECT_EQ(match->Hash, "ver-574");

    // Never falls back to an incompatible era.
    want.Version = "0.271.1.97962";
    EXPECT_FALSE(PickDownloadableEngine(installed, want).has_value());

    // Exact hash match only considers that folder.
    want.Version = "";
    want.Hash = "ver-463";
    match = PickDownloadableEngine(installed, want);
    ASSERT_TRUE(match.has_value());
    EXPECT_EQ(match->Version, "0.463.0.417004");

    want.Hash = "missing-hash";
    EXPECT_FALSE(PickDownloadableEngine(installed, want).has_value());
}

TEST(EngineDownload, PickModernAndroidMatches749AndFiltersArch) {
    const std::vector<Engine> installed = {
        MakeEngine(EngineSide::Client, EngineOs::Android, EngineArchitecture::x86_64, "2.748.1527", "android-x64"),
        MakeEngine(EngineSide::Client, EngineOs::Android, EngineArchitecture::arm64, "2.748.1527", "android-arm64"),
        MakeEngine(EngineSide::Client, EngineOs::Windows, EngineArchitecture::x86, "0.574.0.5740446", "ver-574"),
    };

    Engine want {};
    want.Side = EngineSide::Client;
    want.Os = EngineOs::Android;
    want.Version = "0.749.0.7491426";

    auto x64Match = PickDownloadableEngine(installed, want, EngineArchitecture::x86_64);
    ASSERT_TRUE(x64Match.has_value());
    EXPECT_EQ(x64Match->Hash, "android-x64");

    auto armMatch = PickDownloadableEngine(installed, want, EngineArchitecture::arm64);
    ASSERT_TRUE(armMatch.has_value());
    EXPECT_EQ(armMatch->Hash, "android-arm64");

    // Legacy eras never match Android clients.
    want.Version = "0.574.0.5740446";
    EXPECT_FALSE(PickDownloadableEngine(installed, want, EngineArchitecture::x86_64).has_value());
    EXPECT_FALSE(PickDownloadableEngine(installed, want).has_value());
}

TEST(EngineDownload, ListDownloadableEnginesLegacyVsModern) {
    const std::vector<Engine> installed = {
        MakeEngine(EngineSide::Client, EngineOs::Windows, EngineArchitecture::x86, "0.574.0.5740446", "ver-574"),
        MakeEngine(EngineSide::Client, EngineOs::Android, EngineArchitecture::x86_64, "2.748.1527", "android-x64"),
        MakeEngine(EngineSide::Client, EngineOs::Android, EngineArchitecture::arm64, "2.748.1527", "android-arm64"),
    };

    auto legacyOffers = ListDownloadableEngines(installed, "0.574.0.5740446");
    ASSERT_EQ(legacyOffers.size(), 1u);
    EXPECT_EQ(legacyOffers[0].Side, EngineSide::Client);
    EXPECT_EQ(legacyOffers[0].Os, EngineOs::Windows);
    EXPECT_FALSE(legacyOffers[0].Architecture.has_value());

    auto modernOffers = ListDownloadableEngines(installed, "0.749.0.7491426");
    ASSERT_EQ(modernOffers.size(), 2u);
    EXPECT_EQ(modernOffers[0].Side, EngineSide::Client);
    EXPECT_EQ(modernOffers[0].Os, EngineOs::Android);
    EXPECT_EQ(modernOffers[0].Architecture, EngineArchitecture::x86_64);
    EXPECT_EQ(modernOffers[1].Side, EngineSide::Client);
    EXPECT_EQ(modernOffers[1].Os, EngineOs::Android);
    EXPECT_EQ(modernOffers[1].Architecture, EngineArchitecture::arm64);
}

TEST(EngineDownload, ComputeCodeDigestIgnoresDataChanges) {
    TempDir temp("digest");
    const std::filesystem::path &dir = temp.Path();
    std::error_code ec;
    std::filesystem::create_directories(dir / "content", ec);
    {
        std::ofstream(dir / "content" / "readme.txt") << "data";
        std::ofstream(dir / "RobloxPlayerBeta.exe") << "code";
    }
    std::string error;
    auto first = ComputeEngineCodeDigest(dir, error);
    ASSERT_TRUE(first.has_value()) << error;

    // Plain content files and non-ASCII data files do not affect the digest or throw.
    std::ofstream(dir / "content" / "extra.png") << "different data";
    std::ofstream(dir / "content" / std::filesystem::path(u8"日本語.txt")) << "unicode data";
    auto second = ComputeEngineCodeDigest(dir, error);
    ASSERT_TRUE(second.has_value()) << error;
    EXPECT_EQ(*first, *second);

    // Executable, config, and loader-redirection files must change the digest.
    std::ofstream(dir / "AppSettings.xml") << "<Settings />";
    auto withAppSettings = ComputeEngineCodeDigest(dir, error);
    ASSERT_TRUE(withAppSettings.has_value()) << error;
    EXPECT_NE(*first, *withAppSettings);

    std::ofstream(dir / "RobloxPlayerBeta.exe.manifest") << "<assembly />";
    auto withManifest = ComputeEngineCodeDigest(dir, error);
    ASSERT_TRUE(withManifest.has_value()) << error;
    EXPECT_NE(*withAppSettings, *withManifest);

    std::ofstream(dir / "injected.dll") << "code";
    auto third = ComputeEngineCodeDigest(dir, error);
    ASSERT_TRUE(third.has_value()) << error;
    EXPECT_NE(*withManifest, *third);

    {
        std::ofstream(dir / "RobloxPlayerBeta.exe") << "changed";
    }
    auto fourth = ComputeEngineCodeDigest(dir, error);
    ASSERT_TRUE(fourth.has_value()) << error;
    EXPECT_NE(*third, *fourth);
}

TEST(EngineDownload, ComputeCodeDigestRejectsEmptyAndSymlinks) {
    TempDir emptyDir("empty");
    std::ofstream(emptyDir.Path() / "readme.txt") << "no code";
    std::string error;
    EXPECT_FALSE(ComputeEngineCodeDigest(emptyDir.Path(), error).has_value());
    EXPECT_FALSE(error.empty());

    TempDir linkDir("symlink");
    std::ofstream(linkDir.Path() / "RobloxPlayerBeta.exe") << "code";
    std::error_code ec;
    std::filesystem::create_symlink(linkDir.Path() / "RobloxPlayerBeta.exe", linkDir.Path() / "alias.txt", ec);
    if (!ec) {
        error.clear();
        EXPECT_FALSE(ComputeEngineCodeDigest(linkDir.Path(), error).has_value());
        EXPECT_NE(error.find("symbolic link"), std::string::npos);
    }
}

TEST(EngineDownload, VerifyDownloadedEnginePolicy) {
    TempDir temp("verify");
    std::ofstream(temp.Path() / "RobloxPlayerBeta.exe") << "tampered";

    // A build claiming a supported version with non-matching files must always be rejected.
    Engine supported = MakeEngine(EngineSide::Client, EngineOs::Windows, EngineArchitecture::x86,
                                  "0.574.0.5740446", "");
    std::string error;
    EXPECT_FALSE(VerifyDownloadedEngine(temp.Path(), supported, false, error));
    EXPECT_NE(error.find("do not match"), std::string::npos);
    error.clear();
    EXPECT_FALSE(VerifyDownloadedEngine(temp.Path(), supported, true, error));
    EXPECT_NE(error.find("do not match"), std::string::npos);

    // An unverified build (e.g., same era with a bumped version or wrong architecture) must be
    // refused unless the caller explicitly allowed unverified downloads.
    Engine bumpedVersion = MakeEngine(EngineSide::Client, EngineOs::Windows, EngineArchitecture::x86,
                                      "0.574.0.5740447", "");
    error.clear();
    EXPECT_FALSE(VerifyDownloadedEngine(temp.Path(), bumpedVersion, false, error));
    EXPECT_NE(error.find("verified"), std::string::npos);
    error.clear();
    EXPECT_TRUE(VerifyDownloadedEngine(temp.Path(), bumpedVersion, true, error)) << error;

    Engine wrongArch = MakeEngine(EngineSide::Client, EngineOs::Windows, EngineArchitecture::x86_64,
                                  "0.574.0.5740446", "");
    error.clear();
    EXPECT_FALSE(VerifyDownloadedEngine(temp.Path(), wrongArch, false, error));
    error.clear();
    EXPECT_TRUE(VerifyDownloadedEngine(temp.Path(), wrongArch, true, error)) << error;
}

TEST(EngineDownload, ExtractValidArchive) {
    TempZip zip;
    ASSERT_TRUE(zip.Add("content/hello.txt", "hello world"));
    ASSERT_TRUE(zip.Add("nested\\backslash.txt", "ok"));

    std::string error;
    ASSERT_TRUE(ExtractEngineArchive(zip.ZipPath(), zip.StagingDir(), error)) << error;

    std::ifstream a(zip.StagingDir() / "content" / "hello.txt");
    std::string contentA((std::istreambuf_iterator<char>(a)), {});
    EXPECT_EQ(contentA, "hello world");

    std::ifstream b(zip.StagingDir() / "nested" / "backslash.txt");
    std::string contentB((std::istreambuf_iterator<char>(b)), {});
    EXPECT_EQ(contentB, "ok");
}

TEST(EngineDownload, ExtractRejectsPathTraversalAndAbsolutePaths) {
    for (const std::string &badName : {"../escape.txt", "a/../../escape.txt", "/etc/passwd", "C:/Windows/evil.dll", "..\\evil.txt"}) {
        TempZip zip;
        ASSERT_TRUE(zip.Add(badName, "bad"));
        std::string error;
        EXPECT_FALSE(ExtractEngineArchive(zip.ZipPath(), zip.StagingDir(), error)) << "Should reject: " << badName;
        EXPECT_FALSE(error.empty());
    }
}

TEST(EngineDownload, ExtractRespectsSizeLimitAndCancellation) {
    TempZip zip;
    ASSERT_TRUE(zip.Add("big.bin", std::string(4096, 'A')));

    std::string error;
    EXPECT_FALSE(ExtractEngineArchive(zip.ZipPath(), zip.StagingDir(), error, {}, nullptr, 1024));
    EXPECT_NE(error.find("large"), std::string::npos);

    std::atomic<bool> cancel { true };
    error.clear();
    EXPECT_FALSE(ExtractEngineArchive(zip.ZipPath(), zip.StagingDir(), error, {}, &cancel));
    EXPECT_NE(error.find("cancelled"), std::string::npos);
}
