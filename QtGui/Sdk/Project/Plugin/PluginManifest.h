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
// File: PluginManifest.h
// Description: Parses, serializes, and manipulates noobWarrior plugin manifest.luau files and VFS helpers.
#pragma once

#include <NoobWarrior/FileSystem/VirtualFileSystem.h>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace NoobWarrior {
struct PluginManifest {
    struct DeclaredDatabase {
        std::string Url;
        bool Required { false };
        bool Writable { false };
        bool operator==(const DeclaredDatabase &) const = default;
    };

    struct DataModelMount {
        std::string Dir;
        std::string Side { "Server" };
        bool HasPredicate { false };
        bool operator==(const DataModelMount &) const = default;
    };

    struct StyleEntry {
        std::string Id;
        std::string Title;
        std::string File;
        bool operator==(const StyleEntry &) const = default;
    };

    std::string Identifier;
    std::string Title;
    std::string Version { "v1.0" };
    std::string Description;
    std::string Icon;
    std::vector<std::string> Authors;

    std::vector<std::string> Autorun;
    std::vector<std::string> EngineAutorunClient;
    std::vector<std::string> EngineAutorunServer;
    std::vector<std::string> EngineAutorunShared;

    std::vector<DeclaredDatabase> Databases;
    std::vector<DataModelMount> DataModels;
    std::vector<StyleEntry> Styles;
    std::vector<std::string> Permissions;

    bool operator==(const PluginManifest &) const = default;

    static std::filesystem::path ResolveProjectPath(const std::filesystem::path &path);
    static std::string FindManifestPath(VirtualFileSystem *vfs);
    static std::optional<PluginManifest> LoadFromVfs(VirtualFileSystem *vfs, std::string *errorOut = nullptr);
    static std::optional<PluginManifest> ParseFromLua(const std::string &source, std::string *errorOut = nullptr);
    static std::string SerializeToLua(const PluginManifest &manifest);
    static std::optional<std::string> PatchSource(const std::string &source, const PluginManifest &before, const PluginManifest &after);
    static std::string QuoteLuaString(const std::string &text);
    static std::string ScriptNameFromIdentifier(const std::string &identifier);

    static bool ReadVfsFile(VirtualFileSystem *vfs, const std::string &path, std::vector<unsigned char> *out);
    static bool CopyVfsTree(VirtualFileSystem *src, VirtualFileSystem *dst, const std::string &dirPath = "/");
};
}
