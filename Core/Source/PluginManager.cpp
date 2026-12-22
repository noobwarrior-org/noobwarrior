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
// File: PluginManager.cpp
// Started by: Hattozo
// Started on: 12/3/2025
// Description:
#include <NoobWarrior/PluginManager.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/FileSystem/VirtualFileSystem.h>
#include <NoobWarrior/Language.h>
#include <NoobWarrior/Mcp/McpServer.h>
#include <NoobWarrior/Paths.h>
#include <NoobWarrior/PluginDatabaseUpgrade.h>

#include <algorithm>
#include <format>
#include <functional>
#include <iterator>
#include <memory>

using namespace NoobWarrior;

PluginManager::PluginManager(Core* core) : mCore(core) {}

PluginManager::~PluginManager() {}

Plugin::Response PluginManager::Mount(Plugin *plugin, int priority) {
    Plugin::Response res = plugin->GetInitResponse();
    if (res != Plugin::Response::Success) {
        mMountError = plugin->GetFailMsg();
        return res;
    }
    for (const PluginProblem &problem : plugin->CheckManifest())
        mCore->Out("Plugin", "[{}] {}", plugin->GetIdentifier(), problem.Describe());
    if (const std::vector<std::string> missing = DescribeMissingDependencies(plugin); !missing.empty()) {
        mMountError = "it needs ";
        for (std::size_t i = 0; i < missing.size(); i++)
            mMountError += (i > 0 ? ", " : "") + missing[i];
        mCore->Out("PluginManager", "Not loading \"{}\" because {}. Enable what's missing on the Plugins page.", plugin->GetIdentifier(), mMountError);
        return Plugin::Response::MissingDependency;
    }
    ApplyAcceptedPermissions(plugin);
    mMountedPlugins.push_back(plugin);
    if (Language *language = mCore->GetLanguage())
        language->AddSource(plugin->GetIdentifier(), plugin->GetVfs());
    return res;
}

/* NOTE: File names are relative to the path of the plugins folder in noobWarrior's user directory folder. */
Plugin::Response PluginManager::Mount(const std::filesystem::path &filePath, int priority) {
    Plugin* plugin = new Plugin(filePath, mCore);
    Plugin::Response res = Mount(plugin, priority);
    if (res != Plugin::Response::Success) {
        NOOBWARRIOR_FREE_PTR(plugin)
    }
    return res;
}

void PluginManager::Unmount(Plugin* plugin) {
    if (!mCore->GetLuaState()->Opened()) {
        mCore->Out("PluginManager", "WARNING! noobWarrior tried to unmount a plugin but the Lua subsystem is not open! Perhaps it was closed too early?");
        return;
    }

    if (!HasMountedPlugin(plugin))
        return;
    UnmountOne(plugin);
    // Databases and files the plugin opened from Luau close when they're collected.
    lua_gc(mCore->GetLuaState()->Get(), LUA_GCCOLLECT, 0);
}

void PluginManager::UnmountOne(Plugin *plugin) {
    const std::string fileName = plugin->GetFileName();
    const std::string identifier = plugin->GetIdentifier();
    LuaState *lua = mCore->GetLuaState();

    // Still mounted here, so its PreStop listeners keep their permissions.
    lua->ReleasePlugin(plugin);
    if (Language *language = mCore->GetLanguage())
        language->RemoveSource(identifier);
    if (McpServer *mcp = mCore->GetMcpServer())
        mcp->UnregisterByOwner(plugin);
    plugin->Detach();
    lua->DropModules(identifier);
    if (EmuDbManager *databases = mCore->GetEmuDbManager())
        databases->UnmountDatabasesForPlugin(identifier);

    std::erase(mMountedPlugins, plugin);
    NOOBWARRIOR_FREE_PTR(plugin)
    mCore->Out("PluginManager", "Unmounted plugin \"{}\"", fileName);
}

std::vector<std::string> PluginManager::DescribeMissingDependencies(Plugin *plugin) {
    std::vector<std::string> missing;
    for (const PluginDependency &dependency : plugin->GetDependencies()) {
        Plugin *found = GetPluginFromIdentifier(dependency.Identifier);
        if (found == nullptr) {
            if (!dependency.Optional)
                missing.push_back(dependency.Identifier + (dependency.MinVersion.empty() ? "" : " " + dependency.MinVersion));
        } else if (!dependency.MinVersion.empty() && ComparePluginVersions(found->GetVersion(), dependency.MinVersion) < 0) {
            missing.push_back(std::format("{} {} or newer (you have {})", dependency.Identifier, dependency.MinVersion, found->GetVersion()));
        }
    }
    return missing;
}

std::vector<Plugin*> PluginManager::GetDependents(const std::string &identifier) {
    std::vector<std::string> identifiers { identifier };
    std::vector<Plugin*> dependents;
    for (std::size_t i = 0; i < identifiers.size(); i++) {
        for (Plugin *plugin : mMountedPlugins) {
            const std::string candidate = plugin->GetIdentifier();
            if (std::ranges::find(identifiers, candidate) != identifiers.end())
                continue;
            if (std::ranges::any_of(plugin->GetDependencies(), [&](const PluginDependency &dependency) { return dependency.Identifier == identifiers[i]; })) {
                identifiers.push_back(candidate);
                dependents.push_back(plugin);
            }
        }
    }
    std::ranges::sort(dependents, {}, [this](Plugin *plugin) { return std::ranges::find(mMountedPlugins, plugin) - mMountedPlugins.begin(); });
    return dependents;
}

void PluginManager::MountChosenDatabases(Plugin *plugin) {
    const auto mounted = mCore->GetRegistry()->GetKeyValue<sol::table>("databases.mounted");
    for (std::size_t i = 1; mounted.has_value() && i <= mounted->size(); i++) {
        const sol::optional<std::string> entry = mounted->get<sol::optional<std::string>>(i);
        if (entry && Url(*entry).DoesStringHaveProtocol() && GetPluginFromUrl(Url(*entry)) == plugin)
            MountDeclaredDatabase(*entry, static_cast<unsigned int>(mCore->GetEmuDbManager()->GetMountedDatabases().size()));
    }
}

bool PluginManager::Load(const std::filesystem::path &filePath, std::string *error) {
    auto plugin = std::make_unique<Plugin>(filePath, mCore);
    if (!plugin->Fail() && IsPluginMounted(plugin->GetIdentifier())) {
        if (error != nullptr)
            *error = "another plugin with the same identifier is already loaded.";
        return false;
    }
    if (Mount(plugin.get()) != Plugin::Response::Success) {
        if (error != nullptr)
            *error = mMountError;
        return false;
    }
    Plugin *mounted = plugin.release();
    MountRequiredDatabases();
    MountChosenDatabases(mounted);
    mCore->GetLuaState()->SealPluginGlobals();
    mounted->Execute();
    return true;
}

bool PluginManager::Reload(Plugin *plugin, std::string *error) {
    if (!HasMountedPlugin(plugin))
        return false;
    const std::filesystem::path target = plugin->GetFilePath();
    const std::string identifier = plugin->GetIdentifier();
    {
        Plugin check(target, mCore);
        std::string reason = check.GetFailMsg();
        if (reason.empty() && check.GetIdentifier() != identifier && IsPluginMounted(check.GetIdentifier()))
            reason = "another plugin with the same identifier is already loaded.";
        if (!reason.empty()) {
            if (error != nullptr)
                *error = reason;
            return false;
        }
    }

    std::vector<std::filesystem::path> order;
    for (Plugin *mounted : mMountedPlugins)
        order.push_back(mounted->GetFilePath());

    std::vector<Plugin*> affected = GetDependents(identifier);
    affected.insert(affected.begin(), plugin);
    std::vector<std::filesystem::path> paths;
    for (Plugin *mounted : affected)
        paths.push_back(mounted->GetFilePath());
    for (auto it = affected.rbegin(); it != affected.rend(); ++it)
        UnmountOne(*it);
    lua_gc(mCore->GetLuaState()->Get(), LUA_GCCOLLECT, 0);

    bool ok = true;
    for (const std::filesystem::path &path : paths) {
        std::string reason;
        if (Load(path, &reason))
            continue;
        ok = false;
        if (error != nullptr && error->empty())
            *error = std::format("\"{}\" could not be loaded because {}", path.filename().string(), reason);
    }
    std::ranges::stable_sort(mMountedPlugins, {}, [&](Plugin *mounted) { return std::ranges::find(order, mounted->GetFilePath()) - order.begin(); });
    return ok;
}

std::vector<std::filesystem::path> PluginManager::GetLinkedPluginPaths() {
    std::vector<std::filesystem::path> paths;
    const auto linked = mCore->GetRegistry()->GetKeyValue<sol::table>("plugins.linked");
    for (std::size_t i = 1; linked.has_value() && i <= linked->size(); i++) {
        const sol::optional<std::string> path = linked->get<sol::optional<std::string>>(i);
        if (path && !path->empty())
            paths.emplace_back(*path);
    }
    return paths;
}

void PluginManager::SetLinkedPluginPaths(const std::vector<std::filesystem::path> &paths) {
    sol::table list = mCore->GetLuaState()->create_table();
    for (const std::filesystem::path &path : paths)
        list.add(path.string());
    mCore->GetRegistry()->SetKeyValue<sol::table>("plugins.linked", list);
}

static bool IsSamePath(const std::filesystem::path &a, const std::filesystem::path &b) {
    std::error_code ec;
    return a == b || std::filesystem::equivalent(a, b, ec);
}

bool PluginManager::IsPluginLinked(const std::filesystem::path &filePath) {
    return std::ranges::any_of(GetLinkedPluginPaths(), [&](const auto &linked) { return IsSamePath(linked, filePath); });
}

bool PluginManager::LinkPlugin(const std::filesystem::path &filePath) {
    std::error_code ec;
    const std::filesystem::path path = std::filesystem::canonical(filePath, ec);
    if (ec)
        return false;
    // A plugin that's already in a plugins folder is found without a link.
    if (std::ranges::any_of(GetPluginPaths(), [&](const auto &known) { return IsSamePath(known, path); }))
        return true;
    std::vector<std::filesystem::path> paths = GetLinkedPluginPaths();
    paths.push_back(path);
    SetLinkedPluginPaths(paths);
    return true;
}

void PluginManager::UnlinkPlugin(const std::filesystem::path &filePath) {
    if (!IsPluginLinked(filePath))
        return;
    SetPluginSelected(GetSelectionName(filePath), false);
    std::vector<std::filesystem::path> paths = GetLinkedPluginPaths();
    std::erase_if(paths, [&](const auto &linked) { return IsSamePath(linked, filePath); });
    SetLinkedPluginPaths(paths);
}

std::string PluginManager::GetSelectionName(const std::filesystem::path &filePath) {
    for (const std::filesystem::path &linked : GetLinkedPluginPaths()) {
        if (IsSamePath(linked, filePath))
            return linked.string();
    }
    return filePath.filename().string();
}

std::vector<std::filesystem::path> PluginManager::FindSelectedPlugin(const std::string &name) {
    std::vector<std::filesystem::path> candidates;
    if (std::filesystem::path(name).is_absolute()) {
        if (std::ranges::any_of(GetPluginPaths(), [&](const auto &known) { return IsSamePath(known, name); }))
            candidates.emplace_back(name);
    } else {
        // The user's copy comes first, in order to foster modding more easily
        candidates.push_back(mCore->GetUserDataDir() / NW_PATH_PLUGINS / name);
        candidates.push_back(mCore->GetInstallDataDir() / NW_PATH_PLUGINS / name);
    }
    std::erase_if(candidates, [](const std::filesystem::path &path) {
        std::error_code ec;
        return !std::filesystem::exists(path, ec);
    });
    return candidates;
}

bool PluginManager::IsPluginMounted(const std::string &identifier) {
    return GetPluginFromIdentifier(identifier) != nullptr;
}

namespace {
// plugins.selected is an array, and its order is the mount order: plugins are applied in turn and
// a later one overwrites what an earlier one placed. Iterating a sol::table with a range-for walks
// it in hash order, so the list has to be read by index or the user's chosen order is lost.
std::vector<std::string> ReadSelectedPluginFileNames(Core *core) {
    std::vector<std::string> fileNames;
    auto selected = core->GetRegistry()->GetKeyValue<sol::table>("plugins.selected");
    if (!selected.has_value())
        return fileNames;
    const std::size_t count = selected->size();
    fileNames.reserve(count);
    for (std::size_t index = 1; index <= count; ++index) {
        sol::optional<std::string> name = selected->get<sol::optional<std::string>>(index);
        if (name.has_value() && !name->empty())
            fileNames.push_back(*name);
    }
    return fileNames;
}
} // namespace

void PluginManager::SetPluginSelected(const std::string &fileName, bool selected) {
    // Read the current list of selected plugin file names, dropping any existing occurrence of
    // fileName so we don't create duplicates when re-enabling. Everything else keeps its place:
    // toggling one plugin must not reorder the others.
    std::vector<std::string> fileNames;
    for (std::string &name : ReadSelectedPluginFileNames(mCore)) {
        if (name != fileName)
            fileNames.push_back(std::move(name));
    }
    // A newly enabled plugin mounts last, so it wins against everything already in the list.
    // Enabling a plugin accepts the permissions its manifest lists.
    if (selected) {
        fileNames.push_back(fileName);
        AcceptDeclaredPermissions(fileName);
    }

    sol::table tbl = mCore->GetLuaState()->create_table();;
    for (std::size_t i = 0; i < fileNames.size(); i++)
        tbl.add(fileNames[i]);

    mCore->GetRegistry()->SetKeyValue<sol::table>("plugins.selected", tbl);
}

// Built-in plugins get what they declare. A user plugin gets what the user accepted; one with no
// record yet was enabled before records existed, or by hand in registry.luau, and enabling a plugin
// accepts its list, so it is recorded as accepted now.
void PluginManager::ApplyAcceptedPermissions(Plugin *plugin) {
    const std::vector<Permission> &declared = plugin->GetDeclaredPermissions();
    if (plugin->IsPrivileged()) {
        plugin->SetAcceptedPermissions(declared);
        return;
    }
    std::optional<std::vector<Permission>> accepted = GetAcceptedPermissions(plugin->GetIdentifier());
    if (!accepted.has_value()) {
        accepted = declared;
        SetAcceptedPermissions(plugin->GetIdentifier(), declared);
    }
    plugin->SetAcceptedPermissions(*accepted);

    std::string pending;
    for (Permission perm : plugin->GetPendingPermissions()) {
        if (!pending.empty())
            pending += ", ";
        pending += GetPermissionInfo(perm).Name;
    }
    if (!pending.empty())
        mCore->Out("PluginManager", "[{}] asks for permissions you have not accepted: {}. Accept them on the Plugins page.", plugin->GetIdentifier(), pending);
}

std::optional<std::vector<Permission>> PluginManager::GetAcceptedPermissions(const std::string &identifier) {
    auto all = mCore->GetRegistry()->GetKeyValue<sol::table>("plugins.accepted_permissions");
    if (!all.has_value())
        return std::nullopt;
    sol::optional<sol::table> list = all->get<sol::optional<sol::table>>(identifier);
    if (!list.has_value())
        return std::nullopt;
    std::vector<Permission> accepted;
    for (std::size_t i = 1; i <= list->size(); i++) {
        sol::optional<std::string> name = list->get<sol::optional<std::string>>(i);
        if (!name.has_value())
            continue;
        if (std::optional<Permission> perm = PermissionFromName(*name))
            accepted.push_back(*perm);
    }
    return accepted;
}

void PluginManager::SetAcceptedPermissions(const std::string &identifier, const std::vector<Permission> &accepted) {
    LuaState *lua = mCore->GetLuaState();
    sol::table all = lua->create_table();
    if (auto existing = mCore->GetRegistry()->GetKeyValue<sol::table>("plugins.accepted_permissions")) {
        existing->for_each([&](const sol::object &key, const sol::object &value) {
            all.raw_set(key, value);
        });
    }
    sol::table list = lua->create_table();
    for (Permission perm : accepted)
        list.add(std::string(GetPermissionInfo(perm).Name));
    all.raw_set(identifier, list);
    mCore->GetRegistry()->SetKeyValue<sol::table>("plugins.accepted_permissions", all);
}

bool PluginManager::AcceptDeclaredPermissions(const std::string &fileName) {
    for (const Plugin::Properties &props : GetPluginProperties()) {
        if (props.IsPrivileged || props.FileName != fileName)
            continue;
        SetAcceptedPermissions(props.Identifier, props.DeclaredPermissions);
        if (Plugin *mounted = GetPluginFromIdentifier(props.Identifier))
            mounted->SetAcceptedPermissions(mounted->GetDeclaredPermissions());
        return true;
    }
    return false;
}

void PluginManager::MountPlugins() {
    int loaded = 0;

    MountPrivilegedPlugins();
    /*
    for (const std::filesystem::path &path : GetPrivilegedPluginPaths()) {
        if (Mount(path, 0) == Plugin::Response::Success)
            loaded++;
    }
    */

    std::vector<std::unique_ptr<Plugin>> selected;
    for (const std::string &fileName : ReadSelectedPluginFileNames(mCore)) {
        const std::vector<std::filesystem::path> candidates = FindSelectedPlugin(fileName);
        if (candidates.empty())
            mCore->Out("PluginManager", "The enabled plugin \"{}\" was not found", fileName);
        for (const std::filesystem::path &path : candidates) {
            auto plugin = std::make_unique<Plugin>(path, mCore);
            if (plugin->Fail())
                continue;
            selected.push_back(std::move(plugin));
            break;
        }
    }

    // In the user's order, except that what a plugin depends on goes before it.
    std::vector<bool> visited(selected.size());
    const std::function<void(std::size_t)> mount = [&](std::size_t index) {
        if (visited[index])
            return;
        visited[index] = true;
        Plugin *plugin = selected[index].get();
        for (const PluginDependency &dependency : plugin->GetDependencies()) {
            for (std::size_t other = 0; other < selected.size(); other++) {
                if (selected[other] != nullptr && selected[other]->GetIdentifier() == dependency.Identifier)
                    mount(other);
            }
        }
        if (Mount(plugin) == Plugin::Response::Success) {
            selected[index].release();
            loaded++;
        }
    };
    for (std::size_t i = 0; i < selected.size(); i++)
        mount(i);

    if (loaded > 0)
        mCore->Out("PluginManager", "Loaded all enabled plugins");

    // Do not call ExecutePlugins() here. Core mounts the databases the manifests
    // declare between the two steps, because plugin code expects to find them already mounted.
}

void PluginManager::ExecutePlugins() {
    mCore->GetLuaState()->SealPluginGlobals();
    for (Plugin* plugin : mMountedPlugins)
        plugin->Execute();
}

bool PluginManager::HasMountedPlugin(const Plugin *plugin) const {
    return plugin != nullptr && std::ranges::find(mMountedPlugins, plugin) != mMountedPlugins.end();
}

// Turns a declared entry into a real path SQLite can open, without ever modifying the plugin.
// A writable copy is made exactly once and never replaced afterwards, because by then it holds
// things the user generated (DataStore values, published places) that a plugin update must not wipe.
// Only the plugin's own migrations change it.
// Where a declared entry's file already is, without creating or extracting anything. Empty when
// nothing exists yet, which is the normal case for a zip plugin nobody has mounted from.
std::filesystem::path PluginManager::ResolveDeclaredDatabasePath(const Plugin::DeclaredDatabase &declared) {
    Url url(declared.SourceUrl);
    if (url.GetProtocol() != ProtocolType::Plugin) {
        std::filesystem::path resolved = url.ResolveAsLocalPath(mCore);
        return std::filesystem::exists(resolved) ? resolved : std::filesystem::path();
    }

    const std::string innerPath = url.ResolveAsPath();
    Plugin *plugin = GetPluginFromIdentifier(declared.OwnerIdentifier);
    if (plugin != nullptr && plugin->IsDirectoryBacked() && !declared.Writable) {
        std::filesystem::path inPlace = plugin->GetFilePath() / std::filesystem::path(innerPath).relative_path();
        if (std::filesystem::exists(inPlace))
            return inPlace;
    }

    // Otherwise it only exists if it has been staged before.
    std::filesystem::path staged = mCore->GetUserDataDir() / NW_PATH_PLUGINDATA /
        declared.OwnerIdentifier / "db" / std::filesystem::path(innerPath).filename();
    return std::filesystem::exists(staged) ? staged : std::filesystem::path();
}

static void UpgradeStagedDatabase(Core *core, Plugin *plugin, const Plugin::DeclaredDatabase &declared,
                                  const std::string &innerPath, const std::filesystem::path &staged) {
    const int before = GetPluginDatabaseVersion(staged);
    if (before == declared.Version)
        return;

    std::filesystem::path shipped = staged;
    shipped += ".shipped";
    std::string error;
    PluginDatabaseUpgradeResult result = PluginDatabaseUpgradeResult::Failed;
    if (before < declared.Version && !plugin->ExtractFile(innerPath, shipped)) {
        error = "the database the plugin ships could not be copied";
    } else {
        result = UpgradePluginDatabase(staged, shipped, declared.Version, [&](int version) -> std::optional<std::string> {
            std::vector<unsigned char> sql;
            if (declared.Migrations.empty() || !plugin->ReadFile(std::format("{}/{}.sql", declared.Migrations, version), &sql))
                return std::nullopt;
            return std::string(sql.begin(), sql.end());
        }, &error);
    }
    std::error_code ec;
    std::filesystem::remove(shipped, ec);

    const std::string name = staged.filename().string();
    if (result == PluginDatabaseUpgradeResult::Upgraded)
        core->Out("PluginManager", "Updated \"{}\" for plugin \"{}\" from version {} to {}", name, declared.OwnerIdentifier, before, declared.Version);
    else if (result == PluginDatabaseUpgradeResult::Newer)
        core->Out("PluginManager", "\"{}\" for plugin \"{}\" is version {}, but the plugin is on {}. Leaving it as it is.", name, declared.OwnerIdentifier, before, declared.Version);
    else if (result == PluginDatabaseUpgradeResult::Failed)
        core->Out("PluginManager", "Failed to update \"{}\" for plugin \"{}\" from version {} to {}: {}. Using the old version.", name, declared.OwnerIdentifier, before, declared.Version, error);
}

static bool StageDatabase(Core *core, Plugin *plugin, const Plugin::DeclaredDatabase &declared,
                          std::filesystem::path *pathOutput, SqlDb::OpenMode *openModeOutput) {
    Url url(declared.SourceUrl);
    const std::string innerPath = url.ResolveAsPath();

    // Anything that is not addressing the plugin's own contents (user://, file://, ...) already
    // names a real file, so there is nothing to stage.
    if (url.GetProtocol() != ProtocolType::Plugin) {
        std::filesystem::path resolved = url.ResolveAsLocalPath(core);
        if (resolved.empty() || !std::filesystem::exists(resolved))
            return false;
        *pathOutput = resolved;
        *openModeOutput = declared.Writable ? SqlDb::OpenMode::ReadWrite : SqlDb::OpenMode::ReadOnly;
        return true;
    }

    if (plugin == nullptr || plugin->GetVfs() == nullptr || !plugin->GetVfs()->EntryExists(innerPath)) {
        core->Out("PluginManager", "Plugin \"{}\" declares database \"{}\" but it does not exist in the plugin",
            declared.OwnerIdentifier, declared.SourceUrl);
        return false;
    }

    if (plugin->IsDirectoryBacked() && !declared.Writable) {
        // The whole point of the read-only default: no copy, no disk cost, file untouched.
        *pathOutput = plugin->GetFilePath() / std::filesystem::path(innerPath).relative_path();
        *openModeOutput = SqlDb::OpenMode::ReadOnly;
        return true;
    }

    // Everything else needs a real file of its own in the user's data directory. SQLite cannot read
    // out of a zip at all, and a writable database must not be the plugin's own copy.
    std::filesystem::path staged = core->GetUserDataDir() / NW_PATH_PLUGINDATA /
        declared.OwnerIdentifier / "db" / std::filesystem::path(innerPath).filename();

    bool needsExtract = !std::filesystem::exists(staged);
    if (!needsExtract && !declared.Writable) {
        // Safe to refresh a read-only staged copy, since nothing the user cares about lives in it.
        std::error_code ec;
        auto stagedTime = std::filesystem::last_write_time(staged, ec);
        auto sourceTime = std::filesystem::last_write_time(plugin->GetFilePath(), ec);
        if (!ec && sourceTime > stagedTime)
            needsExtract = true;
    }

    if (needsExtract) {
        core->Out("PluginManager", "Staging database \"{}\" for plugin \"{}\"",
            std::filesystem::path(innerPath).filename().string(), declared.OwnerIdentifier);
        if (!plugin->ExtractFile(innerPath, staged)) {
            core->Out("PluginManager", "Failed to stage database \"{}\" for plugin \"{}\"",
                declared.SourceUrl, declared.OwnerIdentifier);
            return false;
        }
        if (declared.Writable && declared.Version > 1)
            SetPluginDatabaseVersion(staged, declared.Version);
    } else if (declared.Writable) {
        UpgradeStagedDatabase(core, plugin, declared, innerPath, staged);
    }

    *pathOutput = staged;
    *openModeOutput = declared.Writable ? SqlDb::OpenMode::ReadWrite : SqlDb::OpenMode::ReadOnly;
    return true;
}

// Mounts one already-resolved entry. Shared by the required pass and the opt-in registry path.
static bool MountDeclared(Core *core, Plugin *plugin, const Plugin::DeclaredDatabase &declared,
                          unsigned int priority) {
    EmuDbManager *manager = core->GetEmuDbManager();
    if (manager->GetDbFromSourceUrl(declared.SourceUrl) != nullptr)
        return false; // already mounted

    std::filesystem::path path;
    SqlDb::OpenMode openMode = SqlDb::OpenMode::ReadOnly;
    if (!StageDatabase(core, plugin, declared, &path, &openMode))
        return false;

    // A database asking not to be written to at runtime overrides the plugin's writable request.
    if (openMode == SqlDb::OpenMode::ReadWrite && !EmuDb::ProbeIsMutable(path))
        openMode = SqlDb::OpenMode::ReadOnly;

    EmuDbManager::MountInfo info;
    info.OwnerPluginId = declared.OwnerIdentifier;
    info.SourceUrl = declared.SourceUrl;
    info.Locked = declared.Required;

    SqlDb::FailReason reason = manager->MountOwned(path, priority, info, openMode);
    if (reason != SqlDb::FailReason::None) {
        core->Out("PluginManager", "Failed to mount database \"{}\" declared by plugin \"{}\"{}",
            declared.SourceUrl, declared.OwnerIdentifier,
            reason == SqlDb::FailReason::ReadOnlyOutOfDate
                ? ": its schema is out of date and it was mounted read-only. Set writable = true in "
                  "the manifest, or open it once in noobWarrior to upgrade it."
                : "");
        return false;
    }
    return true;
}

void PluginManager::MountRequiredDatabases() {
    EmuDbManager *manager = mCore->GetEmuDbManager();
    for (Plugin *plugin : mMountedPlugins) {
        for (const Plugin::DeclaredDatabase &declared : plugin->GetDeclaredDatabases()) {
            if (!declared.Required)
                continue;
            // Append, so a plugin database can never displace the master database at index 0.
            MountDeclared(mCore, plugin, declared,
                static_cast<unsigned int>(manager->GetMountedDatabases().size()));
        }
    }
}

bool PluginManager::MountDeclaredDatabase(const std::string &sourceUrl, unsigned int priority) {
    Plugin *plugin = GetPluginFromUrl(Url(sourceUrl));
    if (plugin == nullptr) {
        mCore->Out("PluginManager", "Ignoring mounted database \"{}\": no such plugin is enabled", sourceUrl);
        return false;
    }

    for (const Plugin::DeclaredDatabase &declared : plugin->GetDeclaredDatabases()) {
        if (declared.SourceUrl != sourceUrl)
            continue;
        if (declared.Required)
            return false; // MountRequiredDatabases() owns these; do not mount one twice
        return MountDeclared(mCore, plugin, declared, priority);
    }

    mCore->Out("PluginManager", "Ignoring mounted database \"{}\": plugin \"{}\" no longer declares it",
        sourceUrl, plugin->GetIdentifier());
    return false;
}

std::vector<DeclaredStyle> PluginManager::GetDeclaredStyles() {
    std::vector<DeclaredStyle> styles;
    for (Plugin *plugin : mMountedPlugins) {
        std::vector<DeclaredStyle> declared = plugin->GetDeclaredStyles();
        styles.insert(styles.end(), std::make_move_iterator(declared.begin()), std::make_move_iterator(declared.end()));
    }
    return styles;
}

std::vector<Plugin::DeclaredDatabase> PluginManager::GetOfferedDatabases() {
    std::vector<Plugin::DeclaredDatabase> offered;
    EmuDbManager *manager = mCore->GetEmuDbManager();
    for (Plugin *plugin : mMountedPlugins) {
        for (const Plugin::DeclaredDatabase &declared : plugin->GetDeclaredDatabases()) {
            if (declared.Required)
                continue;
            if (manager->GetDbFromSourceUrl(declared.SourceUrl) != nullptr)
                continue;
            offered.push_back(declared);
        }
    }
    return offered;
}

StudioServerBootstrap PluginManager::BuildStudioServerBootstrap(int64_t placeId, int64_t universeId, bool headless) {
    StudioServerBootstrap bootstrap;
    for (Plugin *plugin : mMountedPlugins) {
        StudioServerBootstrap built = plugin->BuildStudioServerBootstrap(placeId, universeId, headless);
        bootstrap.Plans.insert(bootstrap.Plans.end(),
            built.Plans.begin(), built.Plans.end());
        bootstrap.Scripts.insert(bootstrap.Scripts.end(),
            std::make_move_iterator(built.Scripts.begin()),
            std::make_move_iterator(built.Scripts.end()));
        bootstrap.Models.insert(bootstrap.Models.end(),
            std::make_move_iterator(built.Models.begin()),
            std::make_move_iterator(built.Models.end()));
    }
    return bootstrap;
}

void PluginManager::UnmountPlugins() {
    if (!mCore->GetLuaState()->Opened()) {
        mCore->Out("PluginManager", "WARNING! noobWarrior tried to unmount all plugins but the Lua subsystem is not open! Perhaps it was closed too early?");
        return;
    }
    while (!mMountedPlugins.empty())
        UnmountOne(mMountedPlugins.back());
}

Plugin* PluginManager::GetPluginFromIdentifier(const std::string &identifier) {
    for (Plugin *plugin : GetMountedPlugins()) {
        if (identifier.compare(plugin->GetIdentifier()) == 0)
            return plugin;
    }
    return nullptr;
}

Plugin* PluginManager::GetPluginFromUrl(const Url &url) {
    if (url.GetProtocol() != ProtocolType::Plugin && url.GetProtocol() != ProtocolType::Data)
        return nullptr;
    if (url.GetHostName().empty())
        return nullptr;
    return GetPluginFromIdentifier(url.GetHostName());
}

static std::vector<std::filesystem::path> GetEntriesInDir(const std::filesystem::path &path) {
    std::vector<std::filesystem::path> paths;
    if (!std::filesystem::exists(path))
        return paths;
    for (const auto &entry : std::filesystem::directory_iterator { path }) {
        std::string file_name = entry.path().filename().string();
        if (file_name.compare(".DS_Store") == 0)
            continue;
        if (file_name.compare("loadlist.lua") == 0)
            continue;
        paths.push_back(entry.path());
    }
    return paths;
}

std::vector<std::filesystem::path> PluginManager::GetPrivilegedPluginPaths() {
    return GetEntriesInDir(mCore->GetInstallDataDir() / NW_PATH_PRIVILEGED_PLUGINS);
}

std::vector<std::filesystem::path> PluginManager::GetPluginPaths() {
    auto installEntries = GetEntriesInDir(mCore->GetInstallDataDir() / NW_PATH_PLUGINS);
    std::vector<std::filesystem::path> paths;
    paths.insert(paths.end(), installEntries.begin(), installEntries.end());
    // In portable mode the user data dir is the install dir, so its plugins are already listed.
    std::error_code ec;
    if (!std::filesystem::equivalent(mCore->GetInstallDataDir(), mCore->GetUserDataDir(), ec)) {
        auto userEntries = GetEntriesInDir(mCore->GetUserDataDir() / NW_PATH_PLUGINS);
        paths.insert(paths.end(), userEntries.begin(), userEntries.end());
    }
    for (const std::filesystem::path &linked : GetLinkedPluginPaths()) {
        if (std::filesystem::exists(linked, ec))
            paths.push_back(linked);
    }
    return paths;
}

std::vector<Plugin*> PluginManager::GetMountedPlugins() {
    return mMountedPlugins;
}

std::vector<Plugin::Properties> PluginManager::GetAllPluginProperties() {
    std::vector<Plugin::Properties> allProps;

    auto privPluginPaths = GetPrivilegedPluginPaths();
    auto pluginPaths = GetPluginPaths();
    std::vector<std::filesystem::path> allPluginPaths;
    allPluginPaths.insert(allPluginPaths.end(), privPluginPaths.begin(), privPluginPaths.end());
    allPluginPaths.insert(allPluginPaths.end(), pluginPaths.begin(), pluginPaths.end());

    for (std::filesystem::path path : allPluginPaths) {
        Plugin* plugin = new Plugin(path, mCore);
        if (plugin->Fail()) {
            NOOBWARRIOR_FREE_PTR(plugin)
            continue;
        }

        Plugin::Properties props = plugin->GetProperties();
        props.IsLinked = !props.IsPrivileged && IsPluginLinked(path);
        if (props.IsLinked)
            props.FileName = GetSelectionName(path);
        allProps.push_back(props);

        NOOBWARRIOR_FREE_PTR(plugin)
    }
    return allProps;
}

std::vector<Plugin::Properties> PluginManager::GetPluginProperties() {
    std::vector<Plugin::Properties> props;
    std::vector<Plugin::Properties> allProps = GetAllPluginProperties();
    for (const auto &prop : allProps) {
        if (!prop.IsPrivileged)
            props.push_back(prop);
    }

    return props;
}

std::vector<Plugin::Properties> PluginManager::GetPrivilegedPluginProperties() {
    std::vector<Plugin::Properties> allCriticalProps;
    std::vector<Plugin::Properties> allProps = GetAllPluginProperties();
    for (const auto &prop : allProps) {
        if (prop.IsPrivileged)
            allCriticalProps.push_back(prop);
    }

    return allCriticalProps;
}

void PluginManager::MountPrivilegedPlugins() {
    int loaded = 0;

    std::filesystem::path privPluginsPath = mCore->GetInstallDataDir() / NW_PATH_PRIVILEGED_PLUGINS;
    std::filesystem::path loadListPath = privPluginsPath / "loadlist.lua";
    if (!std::filesystem::exists(loadListPath)) {
        return;
    }

    sol::load_result loadListBytecodeRes = mCore->GetLuaState()->load_file(loadListPath.string());
    if (!loadListBytecodeRes.valid()) {
        sol::error err = loadListBytecodeRes;
        mCore->Out("PluginManager", "Failed to mount privileged plugins: loadlist.lua failed to compile: {}", err.what());
        return;
    }

    auto loadListFunc = loadListBytecodeRes.get<sol::protected_function>();
    sol::protected_function_result loadListExecRes = loadListFunc();
    if (!loadListExecRes.valid()) {
        sol::error err = loadListExecRes;
        mCore->Out("PluginManager", "Failed to mount privileged plugins: loadlist.lua failed to execute: {}", err.what());
        return;
    }

    auto loadListObj = loadListExecRes.get<sol::object>();
    if (!loadListObj.is<sol::table>()) {
        mCore->Out("PluginManager", "Failed to mount privileged plugins: loadlist.lua does not return a table!");
        return;
    }

    sol::table loadListTbl = loadListObj.as<sol::table>();
    for (int i = 1; i <= loadListTbl.size(); i++) {
        auto privPluginObj = loadListTbl.get<sol::object>(i);
        if (!privPluginObj.is<std::string>()) {
            mCore->Out("PluginManager", "Value in index {} in loadlist.lua is not string!", i);
            continue;
        }
        auto privPluginName = privPluginObj.as<std::string>();
        mCore->Out("PluginManager", "Mounting privileged plugin \"{}\"", privPluginName);
        if (Mount(privPluginsPath / privPluginName) == Plugin::Response::Success)
            loaded++;
    }
}
