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
// File: Plugin.h
// Started by: Hattozo
// Started on: 12/3/2025
// Description:
#pragma once
#include <NoobWarrior/FileSystem/VirtualFileSystem.h>
#include <NoobWarrior/FileSystem/StdFileSystem.h>
#include <NoobWarrior/Log.h>
#include <NoobWarrior/Lua/LuaScript.h>
#include <NoobWarrior/Permission.h>
#include <NoobWarrior/PluginDataModel.h>
#include <NoobWarrior/PluginManifestCheck.h>
#include <NoobWarrior/PluginStyle.h>

#include <sol/sol.hpp>

#include <vector>
#include <string>
#include <cstdint>

namespace NoobWarrior {
enum PluginFlag {
    NW_NON_PRIVILEGED_PLUGINS = 1 << 0,
    NW_PRIVILEGED_PLUGINS = 1 << 1
};

class Core;
class Plugin {
public:
    struct Properties {
        std::filesystem::path FilePath;
        // What plugins.selected calls it: its file name, or the whole path when it's linked.
        std::string FileName;
        std::string Identifier;
        std::string Title;
        std::string Version;
        std::string Description;
        std::string IconFileName;
        std::vector<unsigned char> IconData;
        std::vector<std::string> Authors;
        std::vector<Permission> DeclaredPermissions;
        bool IsPrivileged;
        bool IsLinked { false };
    };

    /**
     * @brief One entry of the manifest's `databases` array: an EmuDb the plugin ships or points at.
     *
     * A required entry is mounted for as long as the plugin is enabled and is locked in the Database
     * dialog. A non-required entry is only *offered*: it shows up in the dialog's available list and
     * the user opts in, which is then remembered by SourceUrl in databases.mounted.
     */
    struct DeclaredDatabase {
        std::string SourceUrl;        // fully resolved, e.g. plugin://mygame@example.org/databases/x.nwdb
        std::string OwnerIdentifier;  // the declaring plugin's identifier
        bool Required { false };
        // Writable entries are staged into the data folder so the emulator can write to them (a game
        // database needs DataStore and publish writes); everything else mounts read-only, which for
        // a directory plugin means straight off disk with no copy at all.
        bool Writable { false };
        // The plugin's own version of a writable database, and the folder of numbered .sql files that
        // bring older copies up to it.
        int Version { 1 };
        std::string Migrations;
    };

    enum class Response {
        Failed,
        Success,
        FileReadFailed,
        InvalidFile,
        MissingDependency
    };

    /**
     * @brief Constructs a new Plugin object.
     * 
     * @param fileName The name of the file, like "plugin.zip". It can also just be a directory.
     * Do not use an absolute path; this will only check in the user's plugins directory.
     *
     * @param core A pointer to the main noobWarrior instance, so that it can access other services.
     */
    Plugin(const std::filesystem::path &filePath, Core* core);
    ~Plugin();

    Response Execute();
    bool Fail();
    Response GetInitResponse();
    const std::string &GetFailMsg() const;

    /**
     * @brief Cuts scripts that other code may still hold references to off from this plugin, which is
     * about to be deleted.
     */
    void Detach();

    std::vector<PluginProblem> CheckManifest();
    const std::vector<PluginDependency> &GetDependencies() const;
    std::string GetVersion();

    VirtualFileSystem* GetVfs();
    VirtualFileSystem* GetDataVfs();

    std::vector<unsigned char> GetIconData();
    std::filesystem::path GetFilePath();
    std::string GetFileName();
    std::string GetIdentifier();

    StudioServerBootstrap BuildStudioServerBootstrap(int64_t placeId, int64_t universeId, bool headless = false);

    /**
     * @brief Parses the manifest's `databases` array. Malformed entries are logged and skipped rather
     * than failing the plugin, matching how `datamodel` entries are handled.
     */
    std::vector<DeclaredDatabase> GetDeclaredDatabases();

    std::vector<DeclaredStyle> GetDeclaredStyles();

    /**
     * @brief Reads a manifest's `permissions` array. Unknown names go to `unknown` and duplicates are
     * dropped. Declaring a permission does not grant it.
     */
    static std::vector<Permission> ParseDeclaredPermissions(const sol::object &value, std::vector<std::string> *unknown);
    bool HasDeclaredPermission(Permission perm) const;
    const std::vector<Permission> &GetDeclaredPermissions() const;
    // The permissions the user accepted. A plugin may use a permission only when it both declares
    // it and has it accepted; the rest of what it declares is pending.
    void SetAcceptedPermissions(std::vector<Permission> accepted);
    bool HasGrantedPermission(Permission perm) const;
    std::vector<Permission> GetPendingPermissions() const;
    // A plugin is built in when it sits in the install folder's priv-plugins.
    bool IsPrivileged() const;

    bool ReadFile(const std::string &path, std::vector<unsigned char> *data);

    /**
     * @brief Copies a file out of the plugin into a real path on disk, streaming it rather than
     * buffering the whole thing, so that a large database does not have to fit in memory. Needed
     * because SQLite cannot read out of a zipped plugin's virtual filesystem.
     */
    bool ExtractFile(const std::string &path, const std::filesystem::path &destination);

    /**
     * @brief True when the plugin is a directory, so its files are real paths SQLite can open.
     */
    bool IsDirectoryBacked();

    const Properties GetProperties();
protected:
    Response mResponse { 0 };
private:
    void OpenEnv();

    Core* mCore;
    std::filesystem::path mFilePath;
    VirtualFileSystem* mVfs;
    std::unique_ptr<StdFileSystem> mDataVfs;
    bool mIsPrivileged { false };
    std::string mFailMsg;
    std::string mManifestFileName;
    std::string mManifestSource;
    std::vector<PluginDependency> mDependencies;

    std::vector<std::unique_ptr<LuaScript>> mScripts;

    sol::table mManifestTbl;
    std::vector<Permission> mDeclaredPermissions;
    std::vector<Permission> mAcceptedPermissions;
    sol::environment mEnv;
};
}
