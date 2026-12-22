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
// File: PluginDatabaseUpgrade.cpp
// Started by: Hattozo
// Started on: 12/21/2026
// Description: Brings a player's copy of a plugin database up to the version the plugin ships
#include <NoobWarrior/PluginDatabaseUpgrade.h>
#include <NoobWarrior/EmuDb/EmuDb.h>

#include <charconv>
#include <cstring>
#include <format>
#include <vector>

using namespace NoobWarrior;

static constexpr const char *kVersionKey = "PluginVersion";

// Migrations come from a plugin, which may not have the Database permission, so they mustn't be able
// to reach another file or end the transaction they run in.
static int AuthorizeMigration(void *, int action, const char *first, const char *second, const char *, const char *) {
    switch (action) {
    case SQLITE_ATTACH:
    case SQLITE_DETACH:
    case SQLITE_TRANSACTION:
    case SQLITE_SAVEPOINT:
        return SQLITE_DENY;
    case SQLITE_PRAGMA:
        return first != nullptr && sqlite3_stricmp(first, "defer_foreign_keys") == 0 ? SQLITE_OK : SQLITE_DENY;
    case SQLITE_FUNCTION:
        return second != nullptr && sqlite3_stricmp(second, "load_extension") == 0 ? SQLITE_DENY : SQLITE_OK;
    default:
        return SQLITE_OK;
    }
}

static bool WriteVersion(EmuDb &db, int version) {
    Statement remove = db.PrepareStatement("DELETE FROM Meta WHERE Key = ?;");
    remove.Bind(1, kVersionKey);
    Statement insert = db.PrepareStatement("INSERT INTO Meta (Key, Value) VALUES (?, ?);");
    insert.Bind(1, kVersionKey);
    insert.Bind(2, std::to_string(version));
    return remove.Step() == SQLITE_DONE && insert.Step() == SQLITE_DONE;
}

int NoobWarrior::GetPluginDatabaseVersion(const std::filesystem::path &path) {
    const std::string value = EmuDb::ProbeMetaValue(path, kVersionKey);
    int version = 1;
    std::from_chars(value.data(), value.data() + value.size(), version);
    return version;
}

bool NoobWarrior::SetPluginDatabaseVersion(const std::filesystem::path &path, int version) {
    EmuDb db(path.string(), true);
    return !db.Fail() && WriteVersion(db, version);
}

PluginDatabaseUpgradeResult NoobWarrior::UpgradePluginDatabase(const std::filesystem::path &path, const std::filesystem::path &shipped,
                                                               int version, const std::function<std::optional<std::string>(int)> &readMigration,
                                                               std::string *error) {
    using Result = PluginDatabaseUpgradeResult;
    const auto fail = [error](std::string message) {
        if (error != nullptr)
            *error = std::move(message);
        return Result::Failed;
    };

    const int current = GetPluginDatabaseVersion(path);
    if (current == version)
        return Result::UpToDate;
    if (current > version)
        return Result::Newer;

    std::vector<std::string> migrations;
    for (int step = current + 1; step <= version; step++) {
        std::optional<std::string> sql = readMigration(step);
        if (!sql)
            return fail(std::format("the migration to version {} is missing", step));
        migrations.push_back(std::move(*sql));
    }

    // Opening each one updates noobWarrior's own tables first, so a migration sees the same columns in both.
    if (!shipped.empty() && EmuDb(shipped.string(), true).Fail())
        return fail("the database the plugin ships could not be opened");
    if (EmuDb(path.string(), true).Fail())
        return fail("the database could not be opened");

    std::filesystem::path backup = path;
    backup += std::format(".v{}.bak", current);
    std::error_code ec;
    std::filesystem::copy_file(path, backup, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec)
        return fail("a backup could not be made: " + ec.message());

    std::string message;
    {
        EmuDb db(path.string(), true);
        sqlite3 *handle = db.Get();
        const auto run = [&](const char *sql) {
            if (sqlite3_exec(handle, sql, nullptr, nullptr, nullptr) == SQLITE_OK)
                return true;
            message = sqlite3_errmsg(handle);
            return false;
        };
        bool ok = !db.Fail();
        if (!ok)
            message = "the database could not be opened";
        if (ok && !shipped.empty()) {
            Statement attach = db.PrepareStatement("ATTACH DATABASE ? AS shipped;");
            attach.Bind(1, shipped.string());
            ok = attach.Step() == SQLITE_DONE;
            if (!ok)
                message = sqlite3_errmsg(handle);
        }
        if (ok && run("BEGIN IMMEDIATE;")) {
            sqlite3_set_authorizer(handle, AuthorizeMigration, nullptr);
            for (std::size_t i = 0; ok && i < migrations.size(); i++) {
                ok = run(migrations[i].c_str());
                if (!ok)
                    message = std::format("the migration to version {} failed: {}", current + 1 + static_cast<int>(i), message);
            }
            sqlite3_set_authorizer(handle, nullptr, nullptr);
            if (ok) {
                ok = WriteVersion(db, version);
                if (!ok)
                    message = "the new version could not be saved";
            }
            ok = ok && run("COMMIT;");
            if (!ok)
                sqlite3_exec(handle, "ROLLBACK;", nullptr, nullptr, nullptr);
        } else {
            ok = false;
        }
        if (ok)
            return Result::Upgraded;
    }
    std::filesystem::remove(backup, ec);
    return fail(message);
}
