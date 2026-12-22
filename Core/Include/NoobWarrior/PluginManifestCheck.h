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
// File: PluginManifestCheck.h
// Started by: Hattozo
// Started on: 12/21/2026
// Description: Checks a plugin's manifest and scripts, and reports problems with file and line
#pragma once
#include <NoobWarrior/FileSystem/VirtualFileSystem.h>

#include <sol/sol.hpp>

#include <string>
#include <vector>

namespace NoobWarrior {
// The newest manifest api_version this build understands. Raise it when a change would break
// plugins written for the version before.
constexpr int kPluginApiVersion = 1;

struct PluginProblem {
    enum class Severity {
        Error,
        Warning
    };

    Severity Level { Severity::Warning };
    std::string File;
    int Line { 0 }; // 0 when it isn't about one line
    std::string Message;

    std::string Describe() const;
};

struct PluginDependency {
    std::string Identifier;
    std::string MinVersion;
    bool Optional { false };
};

/**
 * @brief Compares versions like "v1.2" and "1.10" number by number. Negative when a is older.
 */
int ComparePluginVersions(const std::string &a, const std::string &b);

/**
 * @brief Reads a manifest's `dependencies`: identifier strings, or tables with `identifier`,
 * `min_version` and `optional`. Malformed entries are skipped.
 */
std::vector<PluginDependency> ParsePluginDependencies(const sol::object &value);

/**
 * @param fileName The manifest's name without a slash, used in the problems.
 * @param vfs Used to check that declared files exist. May be null.
 */
std::vector<PluginProblem> CheckPluginManifest(sol::state_view lua, const std::string &source, const std::string &fileName,
                                               VirtualFileSystem *vfs);

/**
 * @brief Compiles every Luau file in the plugin without running it.
 */
std::vector<PluginProblem> CheckPluginScripts(sol::state_view lua, VirtualFileSystem *vfs);
}
