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
// File: PluginManager.h
// Started by: Hattozo
// Started on: 12/3/2025
// Description:
#pragma once
#include <NoobWarrior/Lua/LuaState.h>
#include <NoobWarrior/Plugin.h>
#include <NoobWarrior/Url.h>

#include <string>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>

namespace NoobWarrior {
class Core;
class PluginManager {
public:
    PluginManager(Core* core);
    ~PluginManager();
    Plugin::Response Mount(Plugin* plugin, int priority = 1);
    Plugin::Response Mount(const std::filesystem::path &filePath, int priority = 1);

    /**
     * @brief Removes a plugin and what it set up: servers, request handlers, signal connections,
     * console commands, MCP tools, cached modules and its databases. Things it left in _G stay.
     */
    void Unmount(Plugin* plugin);

    /**
     * @brief Mounts a plugin while noobWarrior is already running: its databases mount and its code
     * runs right away.
     */
    bool Load(const std::filesystem::path &filePath, std::string *error = nullptr);

    /**
     * @brief Unmounts a plugin and every plugin that depends on it, then loads them again in the same
     * place in the load order. If the manifest is broken, the running copy is left alone.
     */
    bool Reload(Plugin* plugin, std::string *error = nullptr);

    /**
     * @brief The mounted plugins that depend on this one, directly or through others, in load order.
     */
    std::vector<Plugin*> GetDependents(const std::string &identifier);

    /**
     * @brief Linked plugins live outside the plugins folders and are listed in plugins.linked. In
     * plugins.selected they go by their whole path.
     */
    bool LinkPlugin(const std::filesystem::path &filePath);
    void UnlinkPlugin(const std::filesystem::path &filePath);
    bool IsPluginLinked(const std::filesystem::path &filePath);
    std::vector<std::filesystem::path> GetLinkedPluginPaths();
    std::string GetSelectionName(const std::filesystem::path &filePath);

    /**
     * @brief Mounts every enabled plugin, which parses their manifests but does not run any of their
     * code. Core calls ExecutePlugins() separately and later, so that the databases the manifests
     * declare can be mounted in between (plugin code expects them to already be there).
     */
    void MountPlugins();
    void UnmountPlugins();

    /**
     * @brief Runs the autorun code of every currently-mounted plugin, in the order they were
     * mounted. Called once all plugins are mounted so that plugin code can rely on every other
     * plugin already being available.
     */
    void ExecutePlugins();

    /**
     * @brief Mounts every `required` database declared by a mounted plugin that is not already
     * mounted, appending each at the end of the mount order.
     *
     * Appending matters: GetMasterDatabase() is the mount at index 0 and holds users, login sessions
     * and forums, so a plugin's database must never land ahead of it. Call this only after
     * EmuDbManager::MountDatabases() and MountMasterDbIfNotAlreadyMounted().
     */
    void MountRequiredDatabases();

    /**
     * @brief Mounts one declared database by the url it was declared with, used for the optional
     * entries a user has opted into via databases.mounted. The entry is looked up in the owning
     * plugin's manifest rather than trusted from the registry, so a stale entry for a database the
     * plugin no longer declares is skipped instead of being mounted with the wrong settings.
     */
    bool MountDeclaredDatabase(const std::string &sourceUrl, unsigned int priority);

    /**
     * @brief Every non-required declared database that is not currently mounted, i.e. the ones to
     * offer the user in the Database dialog.
     */
    std::vector<Plugin::DeclaredDatabase> GetOfferedDatabases();

    std::vector<DeclaredStyle> GetDeclaredStyles();

    /**
     * @brief Where a declared database's file already is on disk, without staging or creating
     * anything. Empty when nothing exists yet -- normal for a zip plugin nobody has mounted from.
     * Lets a caller describe an offered database without mounting it.
     */
    std::filesystem::path ResolveDeclaredDatabasePath(const Plugin::DeclaredDatabase &declared);

    StudioServerBootstrap BuildStudioServerBootstrap(int64_t placeId, int64_t universeId, bool headless = false);

    /**
     * @brief Returns true if a plugin with the given identifier is currently mounted.
     */
    bool IsPluginMounted(const std::string &identifier);

    /**
     * @brief Adds or removes a plugin's file name from the plugins.selected registry list. The list
     * is stored as a Lua table of file names that MountPlugins() consults on startup.
     */
    void SetPluginSelected(const std::string &fileName, bool selected);

    /**
     * @brief The permissions the user accepted for a plugin, from plugins.accepted_permissions.
     * nullopt means none were ever recorded, which is the case until the plugin is first enabled.
     */
    std::optional<std::vector<Permission>> GetAcceptedPermissions(const std::string &identifier);
    void SetAcceptedPermissions(const std::string &identifier, const std::vector<Permission> &accepted);

    /**
     * @brief Accepts everything a user plugin's manifest declares, including on its mounted copy so
     * the change applies at once. Returns false for an unknown or built-in plugin.
     */
    bool AcceptDeclaredPermissions(const std::string &fileName);

    Plugin* GetPluginFromIdentifier(const std::string &identifier);

    /**
     * @brief Resolves the plugin that owns a plugin:// or data:// url, using the url's host
     * name as the plugin identifier. Returns nullptr for any other protocol, or if no plugin with
     * that identifier is mounted.
     */
    Plugin* GetPluginFromUrl(const Url &url);

    std::vector<std::filesystem::path> GetPrivilegedPluginPaths();
    std::vector<std::filesystem::path> GetPluginPaths();

    /**
     * @brief Gets all loaded plugins. This does not include plugins that are not loaded (enabled)
     */
    std::vector<Plugin*> GetMountedPlugins();
    bool HasMountedPlugin(const Plugin *plugin) const;

    /**
     * @brief Gets properties of all plugins found in the install & userdata directories
     */
    std::vector<Plugin::Properties> GetAllPluginProperties();
    std::vector<Plugin::Properties> GetPluginProperties();
    std::vector<Plugin::Properties> GetPrivilegedPluginProperties();
protected:
    void MountPrivilegedPlugins();
    void ApplyAcceptedPermissions(Plugin *plugin);
private:
    void UnmountOne(Plugin *plugin);
    std::vector<std::string> DescribeMissingDependencies(Plugin *plugin);
    // Mounts the optional databases of this plugin that the user turned on.
    void MountChosenDatabases(Plugin *plugin);
    void SetLinkedPluginPaths(const std::vector<std::filesystem::path> &paths);
    std::vector<std::filesystem::path> FindSelectedPlugin(const std::string &name);

    Core* mCore;
    std::vector<Plugin*> mMountedPlugins;
    std::string mMountError;
};
}
