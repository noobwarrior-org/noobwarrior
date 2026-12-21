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
// File: Permissions.h
// Started by: Hattozo
// Started on: 10/5/2026
// Description: The kinds of permissions that you can grant to Lua scripts
#pragma once

#include <array>
#include <optional>
#include <string_view>

namespace NoobWarrior {
enum class Permission {
    AccessAllPluginDataUrl, // Can access plugin data outside of this plugins specialized folder
    AccessAllPluginUrl, // Can access all plugin URLs other than its own
    AccessLocalFile, // Can access local files on the user's PC through URLs. VERY DANGEROUS!
    Database, // Can open the mounted EmuDbs, including the master database (accounts, sessions, forums)
    Registry, // Can write registry keys outside its own plugin.<identifier> namespace. VERY DANGEROUS!
    Accounts, // Can read accounts and drive registration, invite keys and shell tickets
    Email, // Can send email and set the outgoing mail password
    FileBrowser, // Can list, read and change files under the data and install folders, and read logs. VERY DANGEROUS! (registry.luau is in there)
    ManagePlugins, // Can enable and disable other plugins
    Engine, // Can launch Roblox engine processes
    NetServer, // Can create HTTP servers
    NetClient, // Can make TCP/IP client requests
    OsShell, // Can execute operating system shell commands. VERY DANGEROUS!
    NoobShell, // Can execute noobWarrior's own shell commands and scheduled tasks. VERY DANGEROUS!
    // Okay this sounds like a horrible idea but I'm making a MCP server plugin
    // where a bot can play games and take screenshots as they play, that's why I added this
    // That makes it sound even worse, actually
    ScreenRecord, // Can take screenshots of the user's desktop or a specific program. May add recording later.
    AudioRecord, // Can record audio of the user's desktop or a specific program.
    Mcp // Can register and remove tools and resources on the MCP server.
};

struct PermissionInfo {
    Permission Value;
    std::string_view Name; // as written in a manifest's `permissions` array
    bool Dangerous; // amounts to full control of the app or the user's PC
};

inline constexpr std::array<PermissionInfo, 17> kPermissions {{
    { Permission::AccessAllPluginDataUrl, "AccessAllPluginDataUrl", false },
    { Permission::AccessAllPluginUrl, "AccessAllPluginUrl", false },
    { Permission::AccessLocalFile, "AccessLocalFile", true },
    { Permission::Database, "Database", false },
    { Permission::Registry, "Registry", true },
    { Permission::Accounts, "Accounts", false },
    { Permission::Email, "Email", false },
    { Permission::FileBrowser, "FileBrowser", true },
    { Permission::ManagePlugins, "ManagePlugins", false },
    { Permission::Engine, "Engine", false },
    { Permission::NetServer, "NetServer", false },
    { Permission::NetClient, "NetClient", false },
    { Permission::OsShell, "OsShell", true },
    { Permission::NoobShell, "NoobShell", true },
    { Permission::ScreenRecord, "ScreenRecord", false },
    { Permission::AudioRecord, "AudioRecord", false },
    { Permission::Mcp, "Mcp", false },
}};

inline const PermissionInfo &GetPermissionInfo(Permission perm) {
    return kPermissions[static_cast<size_t>(perm)];
}

inline std::optional<Permission> PermissionFromName(std::string_view name) {
    for (const PermissionInfo &info : kPermissions) {
        if (info.Name == name)
            return info.Value;
    }
    return std::nullopt;
}
}