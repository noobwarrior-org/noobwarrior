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
// File: PluginDatabaseUpgrade.h
// Started by: Hattozo
// Started on: 12/21/2026
// Description: Brings a player's copy of a plugin database up to the version the plugin ships
#pragma once
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

namespace NoobWarrior {
enum class PluginDatabaseUpgradeResult {
    UpToDate,
    Upgraded,
    Newer, // the copy was made by a newer version of the plugin, and is left alone
    Failed // the copy is left as it was
};

/**
 * @brief The plugin's version of a staged database. A copy made before versions existed is version 1.
 */
int GetPluginDatabaseVersion(const std::filesystem::path &path);
bool SetPluginDatabaseVersion(const std::filesystem::path &path, int version);

/**
 * @brief Runs the migrations between the copy's version and `version` in one transaction, after
 * saving the old copy as `<name>.v<version>.bak`. Migrations can read the database the plugin ships
 * as `shipped`, but can't attach other files.
 *
 * @param shipped A throwaway copy of the shipped database, which gets its own schema updated.
 * @param readMigration Returns the SQL that brings version - 1 to the given version.
 */
PluginDatabaseUpgradeResult UpgradePluginDatabase(const std::filesystem::path &path, const std::filesystem::path &shipped, int version,
                                                  const std::function<std::optional<std::string>(int)> &readMigration, std::string *error);
}
