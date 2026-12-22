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
// File: PluginManifestCheckTest.cpp
// Started by: Hattozo
// Started on: 12/21/2026
// Description: Covers the manifest and script checks, and updating a player's copy of a plugin database
#include <NoobWarrior/EmuDb/EmuDb.h>
#include <NoobWarrior/FileSystem/StdFileSystem.h>
#include <NoobWarrior/PluginDatabaseUpgrade.h>
#include <NoobWarrior/PluginManifestCheck.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <map>

using namespace NoobWarrior;

namespace {
class PluginCheck : public ::testing::Test {
protected:
    void SetUp() override {
        mDir = std::filesystem::temp_directory_path() / (std::string("nw_check_") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
        std::filesystem::remove_all(mDir);
        std::filesystem::create_directories(mDir);
    }
    void TearDown() override {
        std::error_code ec;
        std::filesystem::remove_all(mDir, ec);
    }

    void Write(const std::string &path, const std::string &text) {
        std::filesystem::create_directories((mDir / path).parent_path());
        std::ofstream(mDir / path, std::ios::binary) << text;
    }

    std::vector<std::string> Check(const std::string &source) {
        StdFileSystem vfs(mDir);
        std::vector<std::string> found;
        for (const PluginProblem &problem : CheckPluginManifest(mLua, source, "manifest.luau", &vfs))
            found.push_back(problem.Describe());
        return found;
    }

    sol::state mLua;
    std::filesystem::path mDir;
};

using Lines = std::vector<std::string>;
}

TEST_F(PluginCheck, AcceptsAManifestThatUsesEverything) {
    Write("lua/main.lua", "");
    Write("engine/server.luau", "");
    Write("datamodel/ServerScriptService/a.server.luau", "");
    Write("databases/game.nwdb", "");
    Write("databases/game/2.sql", "");
    Write("styles/a.luau", "");
    Write("icon.png", "");
    EXPECT_EQ(Check(R"(return {
        identifier = "a@example.org", title = "A", version = "v1.0", description = "", icon = "icon.png", authors = { "me" }, api_version = 1,
        dependencies = { "b@example.org", { identifier = "c@example.org", min_version = "v1.2", optional = true } },
        autorun = { "lua/main.lua" }, engine_autorun = { server = { "engine/server.luau" } },
        databases = { { url = "/databases/game.nwdb", required = true, writable = true, version = 2, migrations = "databases/game" } },
        datamodel = { { dir = "datamodel", side = "Server", predicate = function() return true end } },
        styles = { { id = "a", title = "A", file = "styles/a.luau" } },
        permissions = { "Database" },
    })"), Lines {});
}

TEST_F(PluginCheck, PointsAtTheLineOfATypo) {
    EXPECT_EQ(Check("-- databses = 1\nreturn {\n    identifier = \"a@example.org\",\n    title = \"A\",\n    databses = {},\n}"),
        (Lines { "manifest.luau:5: warning: Unknown field \"databses\" in the manifest. It's ignored. Did you mean \"databases\"?" }));
}

TEST_F(PluginCheck, ReportsSyntaxErrorsWithALine) {
    const auto problems = CheckPluginManifest(mLua, "return {\n    title = \n}", "manifest.luau", nullptr);
    ASSERT_EQ(problems.size(), 1u);
    EXPECT_EQ(problems[0].Line, 3);
    EXPECT_EQ(problems[0].Level, PluginProblem::Severity::Error);
    EXPECT_FALSE(problems[0].Message.starts_with("manifest.luau"));
}

TEST_F(PluginCheck, ReportsMissingFilesAndWrongTypes) {
    EXPECT_EQ(Check("return {\n identifier = 'a@example.org',\n title = 5,\n autorun = { 'lua/nope.lua' },\n datamodel = { { dir = 'gone', side = 'Sever' } },\n permissions = { 'Databse' },\n}"),
        (Lines {
            "manifest.luau:3: error: \"title\" must be a string.",
            "manifest.luau:4: error: The autorun script \"lua/nope.lua\" isn't in the plugin.",
            "manifest.luau:5: error: The datamodel folder \"gone\" isn't in the plugin.",
            "manifest.luau:5: error: A datamodel entry's \"side\" must be \"Server\" or \"Shared\".",
            "manifest.luau:6: warning: There is no permission called \"Databse\". Did you mean \"Database\"?",
        }));
}

TEST_F(PluginCheck, RefusesANewerApi) {
    const Lines found = Check("return { identifier = 'a', title = 'A', api_version = 99 }");
    ASSERT_EQ(found.size(), 1u);
    EXPECT_NE(found[0].find("needs plugin API 99"), std::string::npos);
}

TEST_F(PluginCheck, FindsMissingMigrations) {
    Write("game.nwdb", "");
    Write("steps/2.sql", "");
    const Lines found = Check("return { identifier = 'a', title = 'A', databases = { { url = 'game.nwdb', writable = true, version = 3, migrations = 'steps' } } }");
    ASSERT_EQ(found.size(), 1u);
    EXPECT_NE(found[0].find("steps/3.sql"), std::string::npos);
}

TEST_F(PluginCheck, ScriptErrorsCarryFileAndLine) {
    Write("lua/good.luau", "local x: number = 1\nreturn x");
    Write("lua/bad.luau", "\xEF\xBB\xBFlocal x = 1\nlocal = 2");
    Write("node_modules/ignored.lua", "local = 2");
    StdFileSystem vfs(mDir);
    const auto problems = CheckPluginScripts(mLua, &vfs);
    ASSERT_EQ(problems.size(), 1u);
    EXPECT_EQ(problems[0].File, "lua/bad.luau");
    EXPECT_EQ(problems[0].Line, 2);
}

TEST(PluginVersion, ComparesNumberByNumber) {
    EXPECT_EQ(ComparePluginVersions("v1.0", "1"), 0);
    EXPECT_LT(ComparePluginVersions("v1.9", "v1.10"), 0);
    EXPECT_GT(ComparePluginVersions("2.0", "v1.10.5"), 0);
    EXPECT_LT(ComparePluginVersions("", "v0.1"), 0);
}

namespace {
// A player's copy at version 1 with an asset of their own, and a newer shipped database.
class PluginDatabaseUpgradeTest : public PluginCheck {
protected:
    void SetUp() override {
        PluginCheck::SetUp();
        mCopy = mDir / "copy.nwdb";
        mShipped = mDir / "shipped.nwdb";
        AddAsset(mCopy, 1, "Player made");
        AddAsset(mShipped, 2, "New in the update");
    }

    static void AddAsset(const std::filesystem::path &path, int64_t id, const std::string &name) {
        EmuDb db(path.string(), true);
        SqlRow row;
        row.push_back({ "Id", id });
        row.push_back({ "Type", 9 });
        row.push_back({ "Name", name });
        ASSERT_EQ(db.AddItem(ItemType::Asset, row), SqlDb::Response::Success);
    }

    PluginDatabaseUpgradeResult Upgrade(int version, const std::map<int, std::string> &steps) {
        return UpgradePluginDatabase(mCopy, mShipped, version, [&](int step) -> std::optional<std::string> {
            const auto it = steps.find(step);
            return it != steps.end() ? std::optional(it->second) : std::nullopt;
        }, &mError);
    }

    std::filesystem::path mCopy, mShipped;
    std::string mError;
};

const std::string kCopyAsset = "INSERT INTO Asset SELECT * FROM shipped.Asset WHERE Id = 2;";
}

TEST_F(PluginDatabaseUpgradeTest, RunsEachStepAndKeepsPlayerData) {
    EXPECT_EQ(GetPluginDatabaseVersion(mCopy), 1);
    ASSERT_EQ(Upgrade(3, { { 2, kCopyAsset }, { 3, "CREATE TABLE Coins (UserId INTEGER); INSERT INTO Coins VALUES (7);" } }),
        PluginDatabaseUpgradeResult::Upgraded) << mError;
    EXPECT_EQ(GetPluginDatabaseVersion(mCopy), 3);
    EXPECT_TRUE(std::filesystem::exists(mDir / "copy.nwdb.v1.bak"));

    EmuDb db(mCopy.string(), true);
    EXPECT_TRUE(db.DoesItemExist(ItemType::Asset, 1));
    EXPECT_TRUE(db.DoesItemExist(ItemType::Asset, 2));
    EXPECT_EQ(db.Query("SELECT UserId FROM Coins;").size(), 1u);
}

TEST_F(PluginDatabaseUpgradeTest, AFailedStepChangesNothing) {
    EXPECT_EQ(Upgrade(3, { { 2, kCopyAsset }, { 3, "INSERT INTO NoSuchTable VALUES (1);" } }), PluginDatabaseUpgradeResult::Failed);
    EXPECT_NE(mError.find("version 3 failed"), std::string::npos) << mError;
    EXPECT_EQ(GetPluginDatabaseVersion(mCopy), 1);
    EmuDb db(mCopy.string(), true);
    EXPECT_TRUE(db.DoesItemExist(ItemType::Asset, 1));
    EXPECT_FALSE(db.DoesItemExist(ItemType::Asset, 2));
}

TEST_F(PluginDatabaseUpgradeTest, MigrationsCannotReachOtherFilesOrCommitEarly) {
    const std::string other = (mDir / "other.nwdb").generic_string();
    for (const std::string &sql : { "ATTACH DATABASE '" + other + "' AS other;", std::string("COMMIT;"), kCopyAsset + " COMMIT;",
                                    std::string("PRAGMA writable_schema = ON;") }) {
        EXPECT_EQ(Upgrade(2, { { 2, sql } }), PluginDatabaseUpgradeResult::Failed) << sql;
        EXPECT_EQ(GetPluginDatabaseVersion(mCopy), 1) << sql;
        EXPECT_FALSE(EmuDb(mCopy.string(), true).DoesItemExist(ItemType::Asset, 2)) << sql;
    }
    EXPECT_FALSE(std::filesystem::exists(other));
}

TEST_F(PluginDatabaseUpgradeTest, LeavesNewerAndCurrentCopiesAlone) {
    ASSERT_TRUE(SetPluginDatabaseVersion(mCopy, 5));
    EXPECT_EQ(Upgrade(4, {}), PluginDatabaseUpgradeResult::Newer);
    EXPECT_EQ(Upgrade(5, {}), PluginDatabaseUpgradeResult::UpToDate);
    EXPECT_EQ(Upgrade(6, {}), PluginDatabaseUpgradeResult::Failed) << "a missing step must not be skipped";
}
