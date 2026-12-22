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
// File: SdkMcp.cpp
// Started by: Hattozo
// Started on: 12/16/2026
// Description: Registers noobWarrior SDK tools and resources on Core's HTTP MCP server.
#include "Sdk.h"
#include "../Style/FluentIcon.h"
#include "Application.h"
#include "Sdk/Project/EmuDb/EmuDbProject.h"
#include "Sdk/Project/Plugin/PluginProject.h"
#include "Sdk/Studio/RobloxFilePreviewController.h"
#include "Sdk/Studio/SourceEditorContainer.h"
#include "Settings/SettingsDialog.h"

#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/FileSystem/VirtualFileSystem.h>
#include <NoobWarrior/Mcp/McpServer.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Roblox/FileFormat/DataTypes/DataTypes.h>
#include <NoobWarrior/Roblox/FileFormat/RobloxFile.h>

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <fstream>
#include <string>

using namespace NoobWarrior;
using json = nlohmann::json;

namespace {
constexpr const char *kSdkProjectsUri = "nw://sdk/projects";
constexpr const char *kSdkToolNames[] = {
    "sdk_list_projects",
    "sdk_open_project",
    "sdk_save_project",
    "sdk_close_project",
    "sdk_undo",
    "sdk_redo",
    "sdk_query_sql",
    "sdk_refresh",
    "sdk_list_editors",
    "sdk_read_editor",
    "sdk_write_editor",
    "sdk_plugin_list_files",
    "sdk_plugin_read_file",
    "sdk_plugin_write_file",
    "sdk_preview_list",
    "sdk_preview_open",
    "sdk_preview_save",
    "sdk_preview_close",
    "sdk_preview_undo",
    "sdk_preview_redo",
    "sdk_preview_write_script",
    "sdk_preview_set_property",
    "sdk_preview_create_instance",
    "sdk_preview_destroy_instance"
};

struct McpClientGuide {
    QString Name;
    QString Steps;
    QString Snippet;
};

QString ClientReachableUrl(const std::string &address, uint16_t port) {
    QString host = QString::fromStdString(address);
    if (host.isEmpty() || host == "0.0.0.0")
        host = "127.0.0.1";
    else if (host == "::" || host == "[::]")
        host = "[::1]";
    else if (host.contains(':') && !host.startsWith('['))
        host = "[" + host + "]";
    return QString("http://%1:%2/mcp").arg(host).arg(port);
}

QString DumpJson(const nlohmann::ordered_json &j) {
    return QString::fromStdString(j.dump(2));
}

std::vector<McpClientGuide> BuildMcpClientGuides(const QString &url, const std::string &token) {
    using ojson = nlohmann::ordered_json;
    const std::string u = url.toStdString();
    const bool hasToken = !token.empty();
    const std::string bearer = "Bearer " + token;
    auto withHeaders = [&](ojson entry) {
        if (hasToken)
            entry["headers"] = ojson { { "Authorization", bearer } };
        return entry;
    };

    std::vector<McpClientGuide> guides;

    QString claude = QString("claude mcp add --transport http noobwarrior %1").arg(url);
    if (hasToken)
        claude += QString(" \\\n  --header \"Authorization: %1\"").arg(QString::fromStdString(bearer));
    guides.push_back({
        "Claude Code",
        "Run this in a terminal. It adds noobWarrior for the current folder; add --scope user if you want it in every project.",
        claude
    });

    QString codex = QString("[mcp_servers.noobwarrior]\nurl = \"%1\"").arg(url);
    if (hasToken)
        codex += QString("\nhttp_headers = { \"Authorization\" = \"%1\" }").arg(QString::fromStdString(bearer));
    guides.push_back({
        "Codex",
        "Add this to ~/.codex/config.toml, then restart Codex.",
        codex
    });

    guides.push_back({
        "Antigravity",
        "In the agent panel, open the \u2026 menu, go to MCP Servers \u2192 Manage MCP Servers \u2192 View raw config, and add this entry. Save the file and refresh the server list.",
        DumpJson({ { "mcpServers", { { "noobwarrior", withHeaders({ { "serverUrl", u } }) } } } })
    });

    guides.push_back({
        "OpenCode",
        "Add this to opencode.json in your project, or to ~/.config/opencode/opencode.json to use it everywhere.",
        DumpJson({
            { "$schema", "https://opencode.ai/config.json" },
            { "mcp", { { "noobwarrior", withHeaders({ { "type", "remote" }, { "url", u }, { "enabled", true } }) } } }
        })
    });

    guides.push_back({
        "Cursor",
        "Add this to ~/.cursor/mcp.json, or to .cursor/mcp.json inside a project.",
        DumpJson({ { "mcpServers", { { "noobwarrior", withHeaders({ { "url", u } }) } } } })
    });

    guides.push_back({
        "VS Code",
        "Add this to .vscode/mcp.json in your workspace, or run \"MCP: Open User Configuration\" from the command palette.",
        DumpJson({ { "servers", { { "noobwarrior", withHeaders({ { "type", "http" }, { "url", u } }) } } } })
    });

    guides.push_back({
        "Gemini CLI",
        "Add this to ~/.gemini/settings.json, or to .gemini/settings.json inside a project.",
        DumpJson({ { "mcpServers", { { "noobwarrior", withHeaders({ { "httpUrl", u } }) } } } })
    });

    guides.push_back({
        "Other",
        "Any client that supports Streamable HTTP can connect with these details. It has to send the MCP-Protocol-Version header on every request.",
        QString("Endpoint:          %1\n"
                "Transport:         Streamable HTTP (POST only)\n"
                "Protocol version:  2026-07-28\n"
                "Authorization:     %2")
            .arg(url, hasToken ? QString::fromStdString(bearer) : QString("none"))
    });

    return guides;
}

Project *ResolveProject(const std::vector<Project*> &projects, Project *focused, const json &args) {
    if (!args.contains("project") || args["project"].is_null())
        return focused;
    const json &sel = args["project"];
    if (sel.is_number_integer()) {
        int64_t idx = sel.get<int64_t>();
        if (idx >= 0 && static_cast<size_t>(idx) < projects.size())
            return projects[static_cast<size_t>(idx)];
        return nullptr;
    }
    if (!sel.is_string())
        return nullptr;
    const std::string which = sel.get<std::string>();
    for (Project *proj : projects) {
        if (proj->GetTitle().toStdString() == which ||
            proj->GetFilePath().string() == which ||
            proj->GetFilePath().filename().string() == which)
            return proj;
    }
    return nullptr;
}

std::string ToLowerStr(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

Roblox::Instance *ResolvePreviewPath(Roblox::RobloxFile *root, const std::string &path) {
    if (root == nullptr)
        return nullptr;
    if (path.empty() || path == "/" || path == "DataModel")
        return root;
    Roblox::Instance *cur = root;
    size_t pos = 0;
    while (pos < path.size()) {
        while (pos < path.size() && (path[pos] == '/' || path[pos] == '\\'))
            ++pos;
        if (pos >= path.size())
            break;
        size_t next = path.find_first_of("/\\", pos);
        std::string segment = next == std::string::npos ? path.substr(pos) : path.substr(pos, next - pos);
        pos = next == std::string::npos ? path.size() : next + 1;
        if (segment == "DataModel" && cur == root)
            continue;
        std::string wantName = segment;
        size_t wantIndex = 0;
        if (size_t lb = segment.rfind('['); lb != std::string::npos && segment.back() == ']') {
            size_t idx = 0;
            std::string idxStr = segment.substr(lb + 1, segment.size() - lb - 2);
            auto [ptr, ec] = std::from_chars(idxStr.data(), idxStr.data() + idxStr.size(), idx);
            if (ec == std::errc() && ptr == idxStr.data() + idxStr.size()) {
                wantName = segment.substr(0, lb);
                wantIndex = idx;
            }
        }
        Roblox::Instance *found = nullptr;
        size_t seen = 0;
        for (Roblox::Instance *child : cur->GetChildren()) {
            const std::string childName = child->Name.empty() ? child->ClassName : child->Name;
            if (childName == wantName || child->Name == wantName) {
                if (seen == wantIndex) {
                    found = child;
                    break;
                }
                ++seen;
            }
        }
        if (found == nullptr)
            return nullptr;
        cur = found;
    }
    return cur;
}

std::string PreviewInstancePath(Roblox::Instance *inst, Roblox::RobloxFile *root) {
    if (inst == nullptr || inst == root)
        return "";
    std::vector<std::string> parts;
    for (Roblox::Instance *cur = inst; cur != nullptr && cur != root; cur = cur->GetParent()) {
        std::string seg = cur->Name.empty() ? cur->ClassName : cur->Name;
        if (Roblox::Instance *parent = cur->GetParent()) {
            int sameIdx = 0;
            int totalSame = 0;
            for (Roblox::Instance *sib : parent->GetChildren()) {
                std::string sibName = sib->Name.empty() ? sib->ClassName : sib->Name;
                if (sibName == seg) {
                    if (sib == cur)
                        sameIdx = totalSame;
                    ++totalSame;
                }
            }
            if (totalSame > 1)
                seg += "[" + std::to_string(sameIdx) + "]";
        }
        parts.push_back(std::move(seg));
    }
    std::reverse(parts.begin(), parts.end());
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0)
            out.push_back('/');
        out += parts[i];
    }
    return out;
}

struct PreviewSubtreeSnapshot {
    std::string ClassName;
    std::string Name;
    std::map<std::string, Roblox::Property> Properties;
    std::vector<PreviewSubtreeSnapshot> Children;
};

PreviewSubtreeSnapshot CapturePreviewSubtree(Roblox::Instance *instance) {
    PreviewSubtreeSnapshot snap;
    snap.ClassName = instance->ClassName;
    snap.Name = instance->Name;
    for (const auto &[name, prop] : instance->GetProperties()) {
        if (prop.CastValue<Roblox::Instance *>() != nullptr)
            continue;
        snap.Properties.emplace(name, prop);
    }
    for (Roblox::Instance *child : instance->GetChildren())
        snap.Children.push_back(CapturePreviewSubtree(child));
    return snap;
}

Roblox::Instance *RestorePreviewSubtree(Roblox::RobloxFile *file, const PreviewSubtreeSnapshot &snap,
                                        Roblox::Instance *parent) {
    Roblox::Instance *inst = file->CreateInstance(snap.ClassName, snap.Name, parent);
    if (inst == nullptr)
        return nullptr;
    for (const auto &[name, prop] : snap.Properties) {
        Roblox::Property copy = prop;
        copy.File = nullptr;
        copy.RawBuffer.clear();
        inst->AddProperty(copy);
    }
    inst->SetName(snap.Name);
    for (const PreviewSubtreeSnapshot &child : snap.Children)
        RestorePreviewSubtree(file, child, inst);
    return inst;
}

bool ApplyPreviewProperty(Roblox::Instance *inst, const std::string &propName,
                          const json &val, const std::string &explicitType, std::string &error) {
    namespace DT = Roblox::DataTypes;
    using PT = Roblox::PropertyType;

    if (propName == "Name") {
        if (!val.is_string()) { error = "Property 'Name' requires a string value."; return false; }
        inst->SetName(val.get<std::string>());
        return true;
    }

    Roblox::Property *existing = inst->GetProperty(propName);
    std::string typeStr = ToLowerStr(explicitType);
    if (typeStr.empty() && existing != nullptr) {
        switch (existing->Type) {
        case PT::String: typeStr = "string"; break;
        case PT::ProtectedString: typeStr = "protectedstring"; break;
        case PT::Bool: typeStr = "bool"; break;
        case PT::Int: typeStr = "int"; break;
        case PT::Int64: typeStr = "int64"; break;
        case PT::Enum: typeStr = "enum"; break;
        case PT::Float: typeStr = "float"; break;
        case PT::Double: typeStr = "double"; break;
        case PT::Vector2: typeStr = "vector2"; break;
        case PT::Vector3: typeStr = "vector3"; break;
        case PT::Color3: typeStr = "color3"; break;
        case PT::Color3uint8: typeStr = "color3uint8"; break;
        case PT::BrickColor: typeStr = "brickcolor"; break;
        case PT::Content: typeStr = "content"; break;
        default: break;
        }
    }
    if (typeStr.empty()) {
        if (propName == "Source") typeStr = "protectedstring";
        else if (val.is_boolean()) typeStr = "bool";
        else if (val.is_number_integer()) typeStr = "int";
        else if (val.is_number_float()) typeStr = "float";
        else if (val.is_string()) typeStr = "string";
        else { error = "Cannot infer property type; specify 'type'."; return false; }
    }

    if (typeStr == "string") {
        if (!val.is_string()) { error = "Expected string value."; return false; }
        inst->SetPropertyValue<std::string>(propName, PT::String, "string", val.get<std::string>());
    } else if (typeStr == "protectedstring" || typeStr == "protected_string") {
        if (!val.is_string()) { error = "Expected string value."; return false; }
        if (existing != nullptr && existing->Type == PT::String)
            inst->SetPropertyValue<std::string>(propName, PT::String, "string", val.get<std::string>());
        else
            inst->SetPropertyValue<DT::ProtectedString>(propName, PT::ProtectedString, "ProtectedString",
                                                        DT::ProtectedString(val.get<std::string>()));
    } else if (typeStr == "bool" || typeStr == "boolean") {
        if (!val.is_boolean()) { error = "Expected boolean value."; return false; }
        inst->SetPropertyValue<bool>(propName, PT::Bool, "bool", val.get<bool>());
    } else if (typeStr == "int" || typeStr == "int32") {
        if (!val.is_number_integer()) { error = "Expected integer value."; return false; }
        inst->SetPropertyValue<int32_t>(propName, PT::Int, "int", static_cast<int32_t>(val.get<int64_t>()));
    } else if (typeStr == "int64") {
        if (!val.is_number_integer()) { error = "Expected integer value."; return false; }
        inst->SetPropertyValue<int64_t>(propName, PT::Int64, "int64", val.get<int64_t>());
    } else if (typeStr == "enum") {
        if (!val.is_number_integer()) { error = "Expected integer enum value."; return false; }
        inst->SetPropertyValue<uint32_t>(propName, PT::Enum, "token", static_cast<uint32_t>(val.get<int64_t>()));
    } else if (typeStr == "float") {
        if (!val.is_number()) { error = "Expected numeric value."; return false; }
        inst->SetPropertyValue<float>(propName, PT::Float, "float", static_cast<float>(val.get<double>()));
    } else if (typeStr == "double") {
        if (!val.is_number()) { error = "Expected numeric value."; return false; }
        inst->SetPropertyValue<double>(propName, PT::Double, "double", val.get<double>());
    } else if (typeStr == "vector2") {
        if (!val.is_object()) { error = "Expected {x, y} object for Vector2."; return false; }
        inst->SetPropertyValue<DT::Vector2>(propName, PT::Vector2, "Vector2",
                                            DT::Vector2(val.value("x", 0.0f), val.value("y", 0.0f)));
    } else if (typeStr == "vector3") {
        if (!val.is_object()) { error = "Expected {x, y, z} object for Vector3."; return false; }
        inst->SetPropertyValue<DT::Vector3>(propName, PT::Vector3, "Vector3",
                                            DT::Vector3(val.value("x", 0.0f), val.value("y", 0.0f), val.value("z", 0.0f)));
    } else if (typeStr == "color3") {
        if (!val.is_object()) { error = "Expected {r, g, b} object for Color3."; return false; }
        inst->SetPropertyValue<DT::Color3>(propName, PT::Color3, "Color3",
                                           DT::Color3(val.value("r", 0.0f), val.value("g", 0.0f), val.value("b", 0.0f)));
    } else if (typeStr == "color3uint8") {
        if (!val.is_object()) { error = "Expected {r, g, b} object for Color3uint8."; return false; }
        inst->SetPropertyValue<DT::Color3uint8>(
            propName, PT::Color3uint8, "Color3uint8",
            DT::Color3uint8(static_cast<uint8_t>(std::clamp(val.value("r", 0), 0, 255)),
                            static_cast<uint8_t>(std::clamp(val.value("g", 0), 0, 255)),
                            static_cast<uint8_t>(std::clamp(val.value("b", 0), 0, 255))));
    } else if (typeStr == "brickcolor") {
        if (!val.is_number_integer()) { error = "Expected integer BrickColor number."; return false; }
        inst->SetPropertyValue<DT::BrickColor>(propName, PT::BrickColor, "int",
                                               DT::BrickColor(static_cast<int32_t>(val.get<int64_t>())));
    } else if (typeStr == "content" || typeStr == "contentid") {
        if (!val.is_string()) { error = "Expected URI string for Content."; return false; }
        inst->SetPropertyValue<DT::Content>(propName, PT::Content, "Content", DT::Content(val.get<std::string>()));
    } else {
        error = "Unsupported property type: " + typeStr;
        return false;
    }
    return true;
}
}

bool Sdk::OpenProjectFromPath(const std::filesystem::path &requestedPath, OpenDbMode mode, std::string *errorOut) {
    const std::filesystem::path path = PluginManifest::ResolveProjectPath(requestedPath);
    auto fail = [&](std::string msg) {
        if (errorOut != nullptr)
            *errorOut = std::move(msg);
        return false;
    };

    if (Project *existing = GetProjectFromPath(path); existing != nullptr) {
        FocusProject(existing);
        return true;
    }

    auto openPluginProject = [&]() -> bool {
        auto *pluginProj = new PluginProject(path.string());
        if (pluginProj->Fail()) {
            std::string msg = pluginProj->GetFailMsg().toStdString();
            NOOBWARRIOR_FREE_PTR(pluginProj)
            return fail("Failed to open plugin project: " + msg);
        }
        if (!AddProject(pluginProj)) {
            NOOBWARRIOR_FREE_PTR(pluginProj)
            return fail("Failed to attach plugin project to SDK.");
        }
        return true;
    };

    std::error_code ec;
    if (std::filesystem::is_directory(path, ec)) {
        return openPluginProject();
    }

    std::ifstream file(path, std::ios::binary);
    if (file.fail())
        return fail("Could not open file: " + path.string());
    std::string header(6, '\0');
    file.read(header.data(), 6);
    file.close();

    const std::string ext = ToLowerStr(path.extension().string());
    if (ext == ".nwp" || ext == ".sqlar" || ext == ".zip" ||
        (header.compare("SQLite") == 0 && ArchiveDbFileSystem::IsArchiveDbFile(path)) ||
        (header.size() >= 4 && header[0] == 'P' && header[1] == 'K' && header[2] == 0x03 && header[3] == 0x04)) {
        return openPluginProject();
    }

    if (header.compare("SQLite") != 0)
        return fail("File is not a valid SQLite/.nwdb database or plugin project.");

    EmuDb *shared = nullptr;
    std::optional<EmuDbProject::Remount> remount;
    EmuDbManager *manager = gApp->GetCore()->GetEmuDbManager();

    if (EmuDb *mounted = manager->GetDbFromFilePath(path)) {
        const bool isMaster = mounted == manager->GetMasterDatabase();
        const bool required = manager->IsLocked(mounted);
        const bool canUnmount = !isMaster && !required;

        if (mode == OpenDbMode::Auto) {
            return fail("Database is currently mounted by the server. Specify mode='live' or mode='unmount'.");
        }
        if (mode == OpenDbMode::Live) {
            shared = mounted;
        } else if (mode == OpenDbMode::Unmount) {
            if (!canUnmount)
                return fail(isMaster
                                ? "Master database cannot be unmounted; open with mode='live'."
                                : "Database is locked by a plugin; open with mode='live'.");
            const std::vector<EmuDb*> order = manager->GetMountedDatabases();
            const auto position = std::find(order.begin(), order.end(), mounted);
            const EmuDbManager::MountInfo *mountInfo = manager->GetMountInfo(mounted);
            remount = EmuDbProject::Remount {
                mounted->GetFilePath(),
                static_cast<unsigned int>(position - order.begin()),
                mountInfo != nullptr ? *mountInfo : EmuDbManager::MountInfo {},
                mounted->IsReadOnly() ? SqlDb::OpenMode::ReadOnly : SqlDb::OpenMode::ReadWrite,
            };
            if (!manager->Unmount(mounted))
                return fail("Failed to unmount mounted database.");
            delete mounted;
        }
    }

    auto *project = new EmuDbProject(path.string(), shared);
    if (remount.has_value())
        project->RemountOnClose(std::move(*remount));
    if (project->Fail()) {
        std::string msg = project->GetOpenFailMsg().toStdString();
        NOOBWARRIOR_FREE_PTR(project)
        return fail("Failed to open project: " + msg);
    }
    if (!AddProject(project)) {
        NOOBWARRIOR_FREE_PTR(project)
        return fail("Failed to attach project to SDK.");
    }
    return true;
}

void Sdk::RegisterMcpTools() {
    if (gApp == nullptr || gApp->GetCore() == nullptr)
        return;
    McpServer *mcp = gApp->GetCore()->GetMcpServer();
    if (mcp == nullptr)
        return;

    auto buildProjectsJson = [this]() {
        json list = json::array();
        for (size_t i = 0; i < mProjects.size(); ++i) {
            Project *proj = mProjects[i];
            auto *dbProj = dynamic_cast<EmuDbProject *>(proj);
            auto *pluginProj = dynamic_cast<PluginProject *>(proj);
            ChangeHistory *hist = proj->GetChangeHistory();
            const auto editors = proj->GetTabWidget()->findChildren<SourceEditorContainer *>();
            list.push_back({
                { "index", i },
                { "type", dbProj != nullptr ? "emudb" : (pluginProj != nullptr ? "plugin" : "other") },
                { "title", proj->GetTitle().toStdString() },
                { "file_path", proj->GetFilePath().string() },
                { "focused", proj == mFocusedProject },
                { "dirty", proj->IsDirty() },
                { "shared_live", dbProj != nullptr && dbProj->IsShared() },
                { "backing_up", IsBackingUp(proj) },
                { "open_editors", editors.size() },
                { "can_undo", hist != nullptr && hist->CanUndo() },
                { "can_redo", hist != nullptr && hist->CanRedo() }
            });
        }
        return list;
    };

    mcp->RegisterResource({
        kSdkProjectsUri,
        "SDK Open Projects",
        "Projects currently open in the noobWarrior SDK window.",
        "application/json",
        [buildProjectsJson]() -> std::optional<std::string> {
            return buildProjectsJson().dump(2);
        }
    });

    mcp->RegisterTool({
        "sdk_list_projects",
        "Lists projects currently open in the noobWarrior SDK window.",
        { { "type", "object" }, { "properties", json::object() } },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [buildProjectsJson](const json &) {
            return McpToolResult::OkJson({ { "projects", buildProjectsJson() } });
        }
    });

    mcp->RegisterTool({
        "sdk_open_project",
        "Opens a .nwdb database or plugin project (directory, manifest.luau, .zip, .nwp, .sqlar) in the noobWarrior SDK window without modal prompts.",
        {
            { "type", "object" },
            { "properties", {
                { "path", { { "type", "string" }, { "description", "Path to a .nwdb database file or plugin directory/archive." } } },
                { "mode", {
                    { "type", "string" },
                    { "enum", json::array({ "auto", "live", "unmount" }) },
                    { "default", "auto" },
                    { "description", "How to handle a database already mounted by the server." }
                } }
            } },
            { "required", json::array({ "path" }) }
        },
        {},
        [this, buildProjectsJson](const json &args) {
            if (!args.contains("path") || !args["path"].is_string())
                return McpToolResult::Error("Missing required string parameter 'path'.");
            OpenDbMode mode = OpenDbMode::Auto;
            const std::string modeStr = args.value("mode", "auto");
            if (modeStr == "live")
                mode = OpenDbMode::Live;
            else if (modeStr == "unmount")
                mode = OpenDbMode::Unmount;
            else if (modeStr != "auto")
                return McpToolResult::Error("Invalid mode: " + modeStr);

            std::string err;
            if (!OpenProjectFromPath(std::filesystem::path(args["path"].get<std::string>()), mode, &err))
                return McpToolResult::Error(err.empty() ? "Failed to open project." : err);
            return McpToolResult::OkJson({ { "projects", buildProjectsJson() } });
        }
    });

    mcp->RegisterTool({
        "sdk_save_project",
        "Saves an open SDK project (defaults to the focused project).",
        {
            { "type", "object" },
            { "properties", {
                { "project", { { "description", "Optional project index, title, or file path." } } }
            } }
        },
        { .DestructiveHint = true },
        [this](const json &args) {
            Project *proj = ResolveProject(mProjects, mFocusedProject, args);
            if (proj == nullptr)
                return McpToolResult::Error("Target SDK project not found.");
            if (IsBackingUp(proj))
                return McpToolResult::Error("Cannot save while a backup task is running on this project.");
            if (!proj->Save())
                return McpToolResult::Error("Failed to save project: " + proj->GetSaveFailMsg().toStdString());
            repaint();
            return McpToolResult::OkJson({
                { "saved", true },
                { "title", proj->GetTitle().toStdString() },
                { "file_path", proj->GetFilePath().string() }
            });
        }
    });

    mcp->RegisterTool({
        "sdk_close_project",
        "Closes an open SDK project (refuses if dirty unless discard_changes=true).",
        {
            { "type", "object" },
            { "properties", {
                { "project", { { "description", "Optional project index, title, or file path." } } },
                { "discard_changes", { { "type", "boolean" }, { "default", false } } }
            } }
        },
        { .DestructiveHint = true },
        [this](const json &args) {
            Project *proj = ResolveProject(mProjects, mFocusedProject, args);
            if (proj == nullptr)
                return McpToolResult::Error("Target SDK project not found.");
            const bool discard = args.value("discard_changes", false);
            if (proj->IsDirty() && !discard)
                return McpToolResult::Error("Project has unsaved changes. Save first or pass discard_changes=true.");
            if (!discard) {
                for (SourceEditorContainer *editor : proj->GetTabWidget()->findChildren<SourceEditorContainer*>()) {
                    if (editor->IsDirty())
                        return McpToolResult::Error("Project hosts script editors with unapplied changes. Apply them first or pass discard_changes=true.");
                }
            }
            std::string title = proj->GetTitle().toStdString();
            if (!RemoveProject(proj))
                return McpToolResult::Error("Failed to close project.");
            NOOBWARRIOR_FREE_PTR(proj)
            return McpToolResult::OkJson({ { "closed", true }, { "title", title } });
        }
    });

    mcp->RegisterTool({
        "sdk_undo",
        "Undoes the last change in an SDK project (defaults to the focused project).",
        {
            { "type", "object" },
            { "properties", {
                { "project", { { "description", "Optional project index, title, or file path." } } }
            } }
        },
        {},
        [this](const json &args) {
            Project *proj = ResolveProject(mProjects, mFocusedProject, args);
            if (proj == nullptr)
                return McpToolResult::Error("Target SDK project not found.");
            if (IsBackingUp(proj))
                return McpToolResult::Error("Cannot undo while a backup task is running.");
            ChangeHistory *hist = proj->GetChangeHistory();
            if (hist == nullptr || !hist->CanUndo())
                return McpToolResult::Error("Nothing to undo.");
            const bool ok = hist->Undo();
            proj->OnHistoryApplied();
            Refresh();
            UpdateUndoActions();
            json result = {
                { "undone", ok },
                { "title", proj->GetTitle().toStdString() },
                { "can_undo", hist->CanUndo() },
                { "can_redo", hist->CanRedo() }
            };
            if (!ok)
                return McpToolResult { true, "Some parts of the change could not be undone.", result };
            return McpToolResult::OkJson(result);
        }
    });

    mcp->RegisterTool({
        "sdk_redo",
        "Redoes the last undone change in an SDK project (defaults to the focused project).",
        {
            { "type", "object" },
            { "properties", {
                { "project", { { "description", "Optional project index, title, or file path." } } }
            } }
        },
        {},
        [this](const json &args) {
            Project *proj = ResolveProject(mProjects, mFocusedProject, args);
            if (proj == nullptr)
                return McpToolResult::Error("Target SDK project not found.");
            if (IsBackingUp(proj))
                return McpToolResult::Error("Cannot redo while a backup task is running.");
            ChangeHistory *hist = proj->GetChangeHistory();
            if (hist == nullptr || !hist->CanRedo())
                return McpToolResult::Error("Nothing to redo.");
            const bool ok = hist->Redo();
            proj->OnHistoryApplied();
            Refresh();
            UpdateUndoActions();
            json result = {
                { "redone", ok },
                { "title", proj->GetTitle().toStdString() },
                { "can_undo", hist->CanUndo() },
                { "can_redo", hist->CanRedo() }
            };
            if (!ok)
                return McpToolResult { true, "Some parts of the change could not be redone.", result };
            return McpToolResult::OkJson(result);
        }
    });

    mcp->RegisterTool({
        "sdk_query_sql",
        "Runs SQL against an open SDK EmuDbProject (defaults to focused project, read_only=true).",
        {
            { "type", "object" },
            { "properties", {
                { "project", { { "description", "Optional project index, title, or file path." } } },
                { "sql", { { "type", "string" }, { "description", "SQL statement to execute." } } },
                { "read_only", { { "type", "boolean" }, { "default", true } } }
            } },
            { "required", json::array({ "sql" }) }
        },
        { .DestructiveHint = true },
        [this](const json &args) {
            if (!args.contains("sql") || !args["sql"].is_string())
                return McpToolResult::Error("Missing required string parameter 'sql'.");
            const std::string sql = args["sql"].get<std::string>();
            const bool readOnly = args.value("read_only", true);

            Project *proj = ResolveProject(mProjects, mFocusedProject, args);
            auto *dbProj = dynamic_cast<EmuDbProject *>(proj);
            if (dbProj == nullptr || dbProj->GetDb() == nullptr)
                return McpToolResult::Error("Target SDK project is not an open database project.");
            if (IsBackingUp(proj))
                return McpToolResult::Error("Cannot query while a backup task is running on this project.");
            if (std::string reason; readOnly && !McpServer::IsReadOnlySql(dbProj->GetDb(), sql, &reason))
                return McpToolResult::Error(reason);

            bool failed = false;
            SqlRows rows = dbProj->GetDb()->Query(sql, &failed);
            if (failed)
                return McpToolResult::Error("SQL error: " + dbProj->GetDb()->GetLastErrorMsg());

            if (!readOnly) {
                dbProj->GetDb()->MarkDirty();
                dbProj->GetChangeHistory()->InvalidateSavedPoint();
                if (OverviewWidget *overview = dbProj->GetOverviewWidget(); overview != nullptr)
                    overview->RefreshAll();
                Refresh();
            }
            return McpToolResult::OkJson({
                { "project", dbProj->GetTitle().toStdString() },
                { "row_count", rows.size() },
                { "rows", McpServer::SqlRowsToJson(rows) }
            });
        }
    });

    mcp->RegisterTool({
        "sdk_refresh",
        "Refreshes all open noobWarrior SDK views.",
        { { "type", "object" }, { "properties", json::object() } },
        { .IdempotentHint = true },
        [this](const json &) {
            Refresh();
            return McpToolResult::OkJson({ { "refreshed", true } });
        }
    });

    auto resolveEditor = [](Project *proj, const json &args) -> SourceEditorContainer * {
        if (proj == nullptr || proj->GetTabWidget() == nullptr)
            return nullptr;
        const QList<SourceEditorContainer *> editors = proj->GetTabWidget()->findChildren<SourceEditorContainer *>();
        if (editors.isEmpty())
            return nullptr;
        if (!args.contains("editor") || args["editor"].is_null())
            return editors.first();
        const json &sel = args["editor"];
        if (sel.is_number_integer()) {
            int64_t idx = sel.get<int64_t>();
            if (idx >= 0 && idx < editors.size())
                return editors[static_cast<qsizetype>(idx)];
            return nullptr;
        }
        if (!sel.is_string())
            return nullptr;
        const std::string want = sel.get<std::string>();
        for (SourceEditorContainer *ed : editors) {
            if (ed->GetBaseTitle().toStdString() == want)
                return ed;
        }
        return nullptr;
    };

    mcp->RegisterTool({
        "sdk_list_editors",
        "Lists open script editor tabs in an open SDK project (defaults to focused project).",
        {
            { "type", "object" },
            { "properties", {
                { "project", { { "description", "Optional project index, title, or file path." } } }
            } }
        },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this](const json &args) {
            Project *proj = ResolveProject(mProjects, mFocusedProject, args);
            if (proj == nullptr)
                return McpToolResult::Error("Target SDK project not found.");
            const QList<SourceEditorContainer *> editors = proj->GetTabWidget()->findChildren<SourceEditorContainer *>();
            json out = json::array();
            for (qsizetype i = 0; i < editors.size(); ++i) {
                SourceEditorContainer *ed = editors[i];
                const QString text = ed->Editor->toPlainText();
                out.push_back({
                    { "index", static_cast<int64_t>(i) },
                    { "title", ed->GetBaseTitle().toStdString() },
                    { "dirty", ed->IsDirty() },
                    { "line_count", ed->Editor->blockCount() },
                    { "char_count", static_cast<int64_t>(text.size()) }
                });
            }
            return McpToolResult::OkJson({
                { "project", proj->GetTitle().toStdString() },
                { "editors", std::move(out) }
            });
        }
    });

    mcp->RegisterTool({
        "sdk_read_editor",
        "Reads the current source text from an open SDK script editor tab.",
        {
            { "type", "object" },
            { "properties", {
                { "project", { { "description", "Optional project index, title, or file path." } } },
                { "editor", { { "description", "Editor index or title (defaults to first open editor)." } } }
            } }
        },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this, resolveEditor](const json &args) {
            Project *proj = ResolveProject(mProjects, mFocusedProject, args);
            if (proj == nullptr)
                return McpToolResult::Error("Target SDK project not found.");
            SourceEditorContainer *ed = resolveEditor(proj, args);
            if (ed == nullptr)
                return McpToolResult::Error("Target script editor tab not found.");
            return McpToolResult::OkJson({
                { "project", proj->GetTitle().toStdString() },
                { "title", ed->GetBaseTitle().toStdString() },
                { "dirty", ed->IsDirty() },
                { "source", ed->Editor->toPlainText().toStdString() }
            });
        }
    });

    mcp->RegisterTool({
        "sdk_write_editor",
        "Replaces the source text in an open SDK script editor tab and optionally applies it.",
        {
            { "type", "object" },
            { "properties", {
                { "project", { { "description", "Optional project index, title, or file path." } } },
                { "editor", { { "description", "Editor index or title (defaults to first open editor)." } } },
                { "source", { { "type", "string" }, { "description", "New source text." } } },
                { "apply", { { "type", "boolean" }, { "default", false }, { "description", "If true, triggers Apply Changes immediately." } } }
            } },
            { "required", json::array({ "source" }) }
        },
        { .DestructiveHint = true },
        [this, resolveEditor](const json &args) {
            if (!args.contains("source") || !args["source"].is_string())
                return McpToolResult::Error("Missing required string parameter 'source'.");
            Project *proj = ResolveProject(mProjects, mFocusedProject, args);
            if (proj == nullptr)
                return McpToolResult::Error("Target SDK project not found.");
            SourceEditorContainer *ed = resolveEditor(proj, args);
            if (ed == nullptr)
                return McpToolResult::Error("Target script editor tab not found.");

            ed->Editor->setPlainText(QString::fromStdString(args["source"].get<std::string>()));
            ed->Editor->document()->setModified(true);

            bool applied = false;
            if (args.value("apply", false)) {
                if (!ed->OnApply)
                    return McpToolResult::Error("Editor has no Apply callback attached.");
                applied = ed->OnApply();
                if (!applied)
                    return McpToolResult::Error("Apply Changes failed on editor '" + ed->GetBaseTitle().toStdString() + "'.");
            }
            return McpToolResult::OkJson({
                { "project", proj->GetTitle().toStdString() },
                { "title", ed->GetBaseTitle().toStdString() },
                { "dirty", ed->IsDirty() },
                { "applied", applied }
            });
        }
    });

    auto normalizePluginPath = [](const std::string &raw, std::string &out) -> bool {
        out = raw.empty() ? "/" : raw;
        std::replace(out.begin(), out.end(), '\\', '/');
        if (!out.starts_with('/'))
            out.insert(out.begin(), '/');
        return out.find("/../") == std::string::npos && !out.ends_with("/..");
    };

    mcp->RegisterTool({
        "sdk_plugin_list_files",
        "Lists files and folders inside an open SDK PluginProject directory.",
        {
            { "type", "object" },
            { "properties", {
                { "project", { { "description", "Optional project index, title, or file path." } } },
                { "dir", { { "type", "string" }, { "default", "/" } } }
            } }
        },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this, normalizePluginPath](const json &args) {
            Project *proj = ResolveProject(mProjects, mFocusedProject, args);
            auto *pluginProj = dynamic_cast<PluginProject *>(proj);
            if (pluginProj == nullptr || pluginProj->GetVfs() == nullptr)
                return McpToolResult::Error("Target SDK project is not an open PluginProject.");
            std::string dir;
            if (!normalizePluginPath(args.value("dir", "/"), dir))
                return McpToolResult::Error("Invalid plugin directory path.");
            json entries = json::array();
            for (const FSEntryInfo &info : pluginProj->GetVfs()->GetEntriesInDirectory(dir)) {
                if (info.Failed || !info.Exists)
                    continue;
                entries.push_back({
                    { "name", info.Name },
                    { "path", info.Path },
                    { "type", info.Type == FSEntryInfo::Type::File ? "file" : "directory" },
                    { "size", info.Size }
                });
            }
            return McpToolResult::OkJson({
                { "project", pluginProj->GetTitle().toStdString() },
                { "dir", dir },
                { "entries", std::move(entries) }
            });
        }
    });

    mcp->RegisterTool({
        "sdk_plugin_read_file",
        "Reads a text file from an open SDK PluginProject.",
        {
            { "type", "object" },
            { "properties", {
                { "project", { { "description", "Optional project index, title, or file path." } } },
                { "path", { { "type", "string" } } }
            } },
            { "required", json::array({ "path" }) }
        },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [this, normalizePluginPath](const json &args) {
            if (!args.contains("path") || !args["path"].is_string())
                return McpToolResult::Error("Missing required string parameter 'path'.");
            Project *proj = ResolveProject(mProjects, mFocusedProject, args);
            auto *pluginProj = dynamic_cast<PluginProject *>(proj);
            if (pluginProj == nullptr || pluginProj->GetVfs() == nullptr)
                return McpToolResult::Error("Target SDK project is not an open PluginProject.");
            std::string path;
            if (!normalizePluginPath(args["path"].get<std::string>(), path))
                return McpToolResult::Error("Invalid plugin file path.");
            VirtualFileSystem *vfs = pluginProj->GetVfs();
            if (!vfs->EntryExists(path))
                return McpToolResult::Error("File not found in PluginProject: " + path);
            FSEntryInfo info = vfs->GetEntryFromPath(path);
            if (info.Failed || info.Type != FSEntryInfo::Type::File)
                return McpToolResult::Error("Path is not a file: " + path);
            FSEntryHandle handle = vfs->OpenHandle(path);
            if (handle == 0)
                return McpToolResult::Error("Failed to open file: " + path);
            std::vector<unsigned char> data;
            if (info.Size > 0)
                vfs->ReadHandleChunk(handle, &data, static_cast<unsigned int>(info.Size));
            vfs->CloseHandle(handle);
            return McpToolResult::OkJson({
                { "project", pluginProj->GetTitle().toStdString() },
                { "path", path },
                { "size", data.size() },
                { "content", std::string(data.begin(), data.end()) }
            });
        }
    });

    mcp->RegisterTool({
        "sdk_plugin_write_file",
        "Writes a text file inside an open writable SDK PluginProject.",
        {
            { "type", "object" },
            { "properties", {
                { "project", { { "description", "Optional project index, title, or file path." } } },
                { "path", { { "type", "string" } } },
                { "content", { { "type", "string" } } }
            } },
            { "required", json::array({ "path", "content" }) }
        },
        { .DestructiveHint = true },
        [this, normalizePluginPath](const json &args) {
            if (!args.contains("path") || !args["path"].is_string() ||
                !args.contains("content") || !args["content"].is_string())
                return McpToolResult::Error("Missing required string parameters 'path' and 'content'.");
            Project *proj = ResolveProject(mProjects, mFocusedProject, args);
            auto *pluginProj = dynamic_cast<PluginProject *>(proj);
            if (pluginProj == nullptr || pluginProj->GetVfs() == nullptr)
                return McpToolResult::Error("Target SDK project is not an open PluginProject.");
            std::string path;
            if (!normalizePluginPath(args["path"].get<std::string>(), path))
                return McpToolResult::Error("Invalid plugin file path.");
            const std::string content = args["content"].get<std::string>();
            std::vector<unsigned char> bytes(content.begin(), content.end());
            if (pluginProj->GetVfs()->WriteFile(path, bytes) != VirtualFileSystem::Response::Success)
                return McpToolResult::Error("Failed to write file (PluginProject VFS may be read-only): " + path);
            return McpToolResult::OkJson({
                { "project", pluginProj->GetTitle().toStdString() },
                { "path", path },
                { "bytes", bytes.size() },
                { "written", true }
            });
        }
    });

    // =========================================================================
    // Docked Studio Preview tools (integrated with RobloxFilePreviewController + ChangeHistory)
    // =========================================================================
    auto buildPreviewsJson = [this]() {
        json out = json::array();
        if (mStudioPreview == nullptr)
            return out;
        const auto files = mStudioPreview->GetOpenFiles();
        for (size_t i = 0; i < files.size(); ++i) {
            const auto &f = files[i];
            out.push_back({
                { "index", i },
                { "key", f.Key.toStdString() },
                { "title", f.Title.toStdString() },
                { "dirty", f.Dirty },
                { "can_save", f.CanSave },
                { "active", f.Active },
                { "can_undo", f.History != nullptr && f.History->CanUndo() },
                { "can_redo", f.History != nullptr && f.History->CanRedo() },
                { "undo_name", f.History != nullptr ? f.History->GetUndoName().toStdString() : "" },
                { "redo_name", f.History != nullptr ? f.History->GetRedoName().toStdString() : "" }
            });
        }
        return out;
    };

    auto resolvePreviewFile = [this](const json &args) -> std::optional<RobloxFilePreviewController::PreviewFileInfo> {
        if (mStudioPreview == nullptr)
            return std::nullopt;
        const auto files = mStudioPreview->GetOpenFiles();
        if (files.empty())
            return std::nullopt;
        if (!args.contains("preview") || args["preview"].is_null()) {
            for (const auto &f : files) {
                if (f.Active)
                    return f;
            }
            return files.front();
        }
        const json &sel = args["preview"];
        if (sel.is_number_integer()) {
            int64_t idx = sel.get<int64_t>();
            if (idx >= 0 && static_cast<size_t>(idx) < files.size())
                return files[static_cast<size_t>(idx)];
            return std::nullopt;
        }
        if (!sel.is_string())
            return std::nullopt;
        const std::string want = sel.get<std::string>();
        for (const auto &f : files) {
            if (f.Key.toStdString() == want || f.Title.toStdString() == want)
                return f;
        }
        return std::nullopt;
    };

    mcp->RegisterTool({
        "sdk_preview_list",
        "Lists Roblox place/model files currently open in the SDK Studio Explorer/Properties preview.",
        { { "type", "object" }, { "properties", json::object() } },
        { .ReadOnlyHint = true, .IdempotentHint = true },
        [buildPreviewsJson](const json &) {
            return McpToolResult::OkJson({ { "previews", buildPreviewsJson() } });
        }
    });

    mcp->RegisterTool({
        "sdk_preview_open",
        "Opens a Roblox place/model (from an open SDK database project by asset_id, or from a local file_path) in the SDK Studio preview.",
        {
            { "type", "object" },
            { "properties", {
                { "asset_id", { { "type", "integer" }, { "description", "Asset ID in an open SDK EmuDbProject." } } },
                { "project", { { "description", "Optional SDK project index, title, or path (defaults to focused project)." } } },
                { "file_path", { { "type", "string" }, { "description", "Alternative to asset_id: local .rbxl/.rbxlx/.rbxm/.rbxmx path." } } }
            } }
        },
        {},
        [this, buildPreviewsJson](const json &args) {
            if (mStudioPreview == nullptr)
                return McpToolResult::Error("SDK Studio preview controller is unavailable.");
            std::string err;
            if (args.contains("file_path") && args["file_path"].is_string() && !args["file_path"].get<std::string>().empty()) {
                if (!mStudioPreview->OpenLocalFileNoPrompt(std::filesystem::path(args["file_path"].get<std::string>()), &err))
                    return McpToolResult::Error(err.empty() ? "Failed to open Roblox file preview." : err);
                return McpToolResult::OkJson({ { "previews", buildPreviewsJson() } });
            }
            if (!args.contains("asset_id") || !args["asset_id"].is_number_integer())
                return McpToolResult::Error("Specify either 'asset_id' or 'file_path'.");
            Project *proj = ResolveProject(mProjects, mFocusedProject, args);
            auto *dbProj = dynamic_cast<EmuDbProject *>(proj);
            if (dbProj == nullptr || dbProj->GetDb() == nullptr)
                return McpToolResult::Error("Target SDK project is not an open EmuDbProject.");
            QPointer<Sdk> guard(this);
            Project *chosen = dbProj;
            auto dbGetter = [guard, chosen]() -> EmuDb * {
                if (!guard || !guard->IsProjectOpen(chosen))
                    return nullptr;
                return static_cast<EmuDbProject *>(chosen)->GetDb();
            };
            if (!mStudioPreview->OpenDatabaseAssetNoPrompt(std::move(dbGetter), args["asset_id"].get<int64_t>(), &err))
                return McpToolResult::Error(err.empty() ? "Failed to open database asset preview." : err);
            return McpToolResult::OkJson({ { "previews", buildPreviewsJson() } });
        }
    });

    mcp->RegisterTool({
        "sdk_preview_save",
        "Saves an open SDK Studio preview file back to its database asset or local file without modal prompts.",
        {
            { "type", "object" },
            { "properties", {
                { "preview", { { "description", "Optional preview index, key, or title (defaults to active preview)." } } }
            } }
        },
        { .DestructiveHint = true },
        [this, resolvePreviewFile](const json &args) {
            auto info = resolvePreviewFile(args);
            if (!info.has_value())
                return McpToolResult::Error("Target SDK preview file not found.");
            std::string err;
            if (!mStudioPreview->SaveFileNoPrompt(info->File, &err))
                return McpToolResult::Error(err.empty() ? "Failed to save preview file." : err);
            return McpToolResult::OkJson({
                { "saved", true },
                { "title", info->Title.toStdString() },
                { "key", info->Key.toStdString() }
            });
        }
    });

    mcp->RegisterTool({
        "sdk_preview_close",
        "Closes an open SDK Studio preview file (refuses if dirty unless discard_changes=true).",
        {
            { "type", "object" },
            { "properties", {
                { "preview", { { "description", "Optional preview index, key, or title (defaults to active preview)." } } },
                { "discard_changes", { { "type", "boolean" }, { "default", false } } }
            } }
        },
        { .DestructiveHint = true },
        [this, resolvePreviewFile](const json &args) {
            auto info = resolvePreviewFile(args);
            if (!info.has_value())
                return McpToolResult::Error("Target SDK preview file not found.");
            std::string title = info->Title.toStdString();
            std::string err;
            if (!mStudioPreview->CloseFileNoPrompt(info->File, args.value("discard_changes", false), &err))
                return McpToolResult::Error(err.empty() ? "Failed to close preview file." : err);
            return McpToolResult::OkJson({ { "closed", true }, { "title", title } });
        }
    });

    mcp->RegisterTool({
        "sdk_preview_undo",
        "Undoes the last ChangeHistory edit on an open SDK Studio preview file.",
        {
            { "type", "object" },
            { "properties", {
                { "preview", { { "description", "Optional preview index, key, or title (defaults to active preview)." } } }
            } }
        },
        {},
        [this, resolvePreviewFile](const json &args) {
            auto info = resolvePreviewFile(args);
            if (!info.has_value() || info->History == nullptr)
                return McpToolResult::Error("Target SDK preview file not found.");
            if (!info->History->CanUndo())
                return McpToolResult::Error("Nothing to undo on preview '" + info->Title.toStdString() + "'.");
            const bool ok = mStudioPreview->ApplyHistoryForFile(info->File, false);
            UpdateUndoActions();
            return McpToolResult::OkJson({
                { "undone", ok },
                { "title", info->Title.toStdString() },
                { "can_undo", info->History->CanUndo() },
                { "can_redo", info->History->CanRedo() }
            });
        }
    });

    mcp->RegisterTool({
        "sdk_preview_redo",
        "Redoes the last undone ChangeHistory edit on an open SDK Studio preview file.",
        {
            { "type", "object" },
            { "properties", {
                { "preview", { { "description", "Optional preview index, key, or title (defaults to active preview)." } } }
            } }
        },
        {},
        [this, resolvePreviewFile](const json &args) {
            auto info = resolvePreviewFile(args);
            if (!info.has_value() || info->History == nullptr)
                return McpToolResult::Error("Target SDK preview file not found.");
            if (!info->History->CanRedo())
                return McpToolResult::Error("Nothing to redo on preview '" + info->Title.toStdString() + "'.");
            const bool ok = mStudioPreview->ApplyHistoryForFile(info->File, true);
            UpdateUndoActions();
            return McpToolResult::OkJson({
                { "redone", ok },
                { "title", info->Title.toStdString() },
                { "can_undo", info->History->CanUndo() },
                { "can_redo", info->History->CanRedo() }
            });
        }
    });

    mcp->RegisterTool({
        "sdk_preview_write_script",
        "Updates a script's Source (and optionally Disabled) inside an open SDK Studio preview file and records a ChangeHistory undo entry.",
        {
            { "type", "object" },
            { "properties", {
                { "preview", { { "description", "Optional preview index, key, or title (defaults to active preview)." } } },
                { "path", { { "type", "string" }, { "description", "Instance path to the script." } } },
                { "source", { { "type", "string" } } },
                { "disabled", { { "type", "boolean" } } }
            } },
            { "required", json::array({ "path", "source" }) }
        },
        { .DestructiveHint = true },
        [this, resolvePreviewFile](const json &args) {
            if (!args.contains("path") || !args["path"].is_string() ||
                !args.contains("source") || !args["source"].is_string())
                return McpToolResult::Error("Missing required string parameters 'path' and 'source'.");
            auto info = resolvePreviewFile(args);
            if (!info.has_value() || info->File == nullptr)
                return McpToolResult::Error("Target SDK preview file not found.");

            const std::string path = args["path"].get<std::string>();
            Roblox::Instance *inst = ResolvePreviewPath(info->File, path);
            if (inst == nullptr)
                return McpToolResult::Error("Instance not found in preview at path: " + path);

            std::optional<Roblox::Property> prevSource;
            if (Roblox::Property *p = inst->GetProperty("Source"))
                prevSource = *p;
            std::optional<Roblox::Property> prevDisabled;
            const bool hasDisabled = args.contains("disabled") && args["disabled"].is_boolean();
            if (hasDisabled) {
                if (Roblox::Property *p = inst->GetProperty("Disabled"))
                    prevDisabled = *p;
            }

            std::string err;
            if (!ApplyPreviewProperty(inst, "Source", args["source"], "protectedstring", err))
                return McpToolResult::Error(err);
            if (hasDisabled)
                inst->SetPropertyValue<bool>("Disabled", Roblox::PropertyType::Bool, "bool", args["disabled"].get<bool>());

            Roblox::Property newSource = *inst->GetProperty("Source");
            std::optional<Roblox::Property> newDisabled;
            if (hasDisabled)
                newDisabled = *inst->GetProperty("Disabled");

            if (info->History != nullptr) {
                Roblox::RobloxFile *file = info->File;
                std::string instPath = PreviewInstancePath(inst, file);
                info->History->Record("Edit Script (MCP)",
                    [file, instPath, prevSource, prevDisabled, hasDisabled]() -> bool {
                        Roblox::Instance *cur = ResolvePreviewPath(file, instPath);
                        if (cur == nullptr)
                            return false;
                        if (prevSource.has_value())
                            cur->AddProperty(*prevSource);
                        else
                            cur->RemoveProperty("Source");
                        if (hasDisabled) {
                            if (prevDisabled.has_value())
                                cur->AddProperty(*prevDisabled);
                            else
                                cur->RemoveProperty("Disabled");
                        }
                        return true;
                    },
                    [file, instPath, newSource, newDisabled, hasDisabled]() -> bool {
                        Roblox::Instance *cur = ResolvePreviewPath(file, instPath);
                        if (cur == nullptr)
                            return false;
                        cur->AddProperty(newSource);
                        if (hasDisabled && newDisabled.has_value())
                            cur->AddProperty(*newDisabled);
                        return true;
                    });
            }

            mStudioPreview->NotifyFileMutated(info->File, inst);
            UpdateUndoActions();
            return McpToolResult::OkJson({
                { "updated", true },
                { "title", info->Title.toStdString() },
                { "path", PreviewInstancePath(inst, info->File) },
                { "can_undo", info->History != nullptr && info->History->CanUndo() }
            });
        }
    });

    mcp->RegisterTool({
        "sdk_preview_set_property",
        "Sets a property on an instance inside an open SDK Studio preview file and records a ChangeHistory undo entry.",
        {
            { "type", "object" },
            { "properties", {
                { "preview", { { "description", "Optional preview index, key, or title (defaults to active preview)." } } },
                { "path", { { "type", "string" } } },
                { "property", { { "type", "string" } } },
                { "value", { { "description", "New property value." } } },
                { "type", { { "type", "string" }, { "default", "" } } }
            } },
            { "required", json::array({ "path", "property", "value" }) }
        },
        { .DestructiveHint = true },
        [this, resolvePreviewFile](const json &args) {
            if (!args.contains("path") || !args["path"].is_string() ||
                !args.contains("property") || !args["property"].is_string() ||
                !args.contains("value"))
                return McpToolResult::Error("Missing required parameters 'path', 'property', or 'value'.");
            auto info = resolvePreviewFile(args);
            if (!info.has_value() || info->File == nullptr)
                return McpToolResult::Error("Target SDK preview file not found.");

            const std::string path = args["path"].get<std::string>();
            Roblox::Instance *inst = ResolvePreviewPath(info->File, path);
            if (inst == nullptr)
                return McpToolResult::Error("Instance not found in preview at path: " + path);

            const std::string propName = args["property"].get<std::string>();
            const std::string prevName = inst->Name;
            std::optional<Roblox::Property> prevProp;
            if (Roblox::Property *p = inst->GetProperty(propName))
                prevProp = *p;

            std::string err;
            if (!ApplyPreviewProperty(inst, propName, args["value"], args.value("type", ""), err))
                return McpToolResult::Error(err);

            const std::string newName = inst->Name;
            std::optional<Roblox::Property> newProp;
            if (Roblox::Property *p = inst->GetProperty(propName))
                newProp = *p;

            if (info->History != nullptr) {
                Roblox::RobloxFile *file = info->File;
                std::string oldPath = path;
                std::string newPath = PreviewInstancePath(inst, file);
                info->History->Record(QString("Set %1 (MCP)").arg(QString::fromStdString(propName)),
                    [file, newPath, propName, prevName, prevProp]() -> bool {
                        Roblox::Instance *cur = ResolvePreviewPath(file, newPath);
                        if (cur == nullptr)
                            return false;
                        if (propName == "Name")
                            cur->SetName(prevName);
                        else if (prevProp.has_value())
                            cur->AddProperty(*prevProp);
                        else
                            cur->RemoveProperty(propName);
                        return true;
                    },
                    [file, oldPath, propName, newName, newProp]() -> bool {
                        Roblox::Instance *cur = ResolvePreviewPath(file, oldPath);
                        if (cur == nullptr)
                            return false;
                        if (propName == "Name")
                            cur->SetName(newName);
                        else if (newProp.has_value())
                            cur->AddProperty(*newProp);
                        return true;
                    });
            }

            mStudioPreview->NotifyFileMutated(info->File, inst);
            UpdateUndoActions();
            return McpToolResult::OkJson({
                { "updated", true },
                { "title", info->Title.toStdString() },
                { "path", PreviewInstancePath(inst, info->File) },
                { "property", propName },
                { "can_undo", info->History != nullptr && info->History->CanUndo() }
            });
        }
    });

    mcp->RegisterTool({
        "sdk_preview_create_instance",
        "Creates an instance inside an open SDK Studio preview file and records a ChangeHistory undo entry.",
        {
            { "type", "object" },
            { "properties", {
                { "preview", { { "description", "Optional preview index, key, or title (defaults to active preview)." } } },
                { "parent_path", { { "type", "string" }, { "default", "" } } },
                { "class_name", { { "type", "string" } } },
                { "name", { { "type", "string" } } },
                { "properties", { { "type", "object" } } }
            } },
            { "required", json::array({ "class_name", "name" }) }
        },
        { .DestructiveHint = true },
        [this, resolvePreviewFile](const json &args) {
            if (!args.contains("class_name") || !args["class_name"].is_string() ||
                !args.contains("name") || !args["name"].is_string())
                return McpToolResult::Error("Missing required string parameters 'class_name' and 'name'.");
            auto info = resolvePreviewFile(args);
            if (!info.has_value() || info->File == nullptr)
                return McpToolResult::Error("Target SDK preview file not found.");

            const std::string parentPath = args.value("parent_path", "");
            Roblox::Instance *parent = ResolvePreviewPath(info->File, parentPath);
            if (parent == nullptr)
                return McpToolResult::Error("Parent instance not found in preview at path: " + parentPath);

            Roblox::Instance *created = info->File->CreateInstance(
                args["class_name"].get<std::string>(), args["name"].get<std::string>(), parent);
            if (created == nullptr)
                return McpToolResult::Error("Failed to create instance.");

            if (args.contains("properties") && args["properties"].is_object()) {
                std::string err;
                for (const auto &[k, v] : args["properties"].items()) {
                    if (!ApplyPreviewProperty(created, k, v, "", err)) {
                        info->File->DestroySubtree(created);
                        return McpToolResult::Error("Failed to set property '" + k + "': " + err);
                    }
                }
            }

            const std::string createdPath = PreviewInstancePath(created, info->File);
            if (info->History != nullptr) {
                Roblox::RobloxFile *file = info->File;
                PreviewSubtreeSnapshot snap = CapturePreviewSubtree(created);
                std::string pPath = PreviewInstancePath(parent, file);
                RobloxFilePreviewController *preview = mStudioPreview;
                info->History->Record(QString("Insert %1 (MCP)").arg(QString::fromStdString(snap.ClassName)),
                    [file, createdPath, preview]() -> bool {
                        Roblox::Instance *cur = ResolvePreviewPath(file, createdPath);
                        if (cur == nullptr || cur == file)
                            return false;
                        preview->PrepareSubtreeRemoval(cur);
                        file->DestroySubtree(cur);
                        return true;
                    },
                    [file, pPath, snap]() -> bool {
                        Roblox::Instance *p = ResolvePreviewPath(file, pPath);
                        return p != nullptr && RestorePreviewSubtree(file, snap, p) != nullptr;
                    });
            }

            mStudioPreview->NotifyFileMutated(info->File);
            UpdateUndoActions();
            return McpToolResult::OkJson({
                { "created", true },
                { "title", info->Title.toStdString() },
                { "path", createdPath },
                { "can_undo", info->History != nullptr && info->History->CanUndo() }
            });
        }
    });

    mcp->RegisterTool({
        "sdk_preview_destroy_instance",
        "Destroys an instance subtree inside an open SDK Studio preview file and records a ChangeHistory undo entry.",
        {
            { "type", "object" },
            { "properties", {
                { "preview", { { "description", "Optional preview index, key, or title (defaults to active preview)." } } },
                { "path", { { "type", "string" } } }
            } },
            { "required", json::array({ "path" }) }
        },
        { .DestructiveHint = true },
        [this, resolvePreviewFile](const json &args) {
            if (!args.contains("path") || !args["path"].is_string())
                return McpToolResult::Error("Missing required string parameter 'path'.");
            auto info = resolvePreviewFile(args);
            if (!info.has_value() || info->File == nullptr)
                return McpToolResult::Error("Target SDK preview file not found.");

            const std::string path = args["path"].get<std::string>();
            Roblox::Instance *inst = ResolvePreviewPath(info->File, path);
            if (inst == nullptr || inst == info->File)
                return McpToolResult::Error("Instance not found or cannot destroy DataModel root.");

            Roblox::Instance *parent = inst->GetParent();
            const std::string parentPath = PreviewInstancePath(parent, info->File);
            const std::string targetPath = PreviewInstancePath(inst, info->File);
            size_t oldIndex = 0;
            if (parent != nullptr) {
                const std::vector<Roblox::Instance *> siblings = parent->GetChildren();
                oldIndex = static_cast<size_t>(std::find(siblings.begin(), siblings.end(), inst) - siblings.begin());
            }
            PreviewSubtreeSnapshot snap = CapturePreviewSubtree(inst);
            mStudioPreview->PrepareSubtreeRemoval(inst);
            info->File->DestroySubtree(inst);

            if (info->History != nullptr) {
                Roblox::RobloxFile *file = info->File;
                RobloxFilePreviewController *preview = mStudioPreview;
                info->History->Record(QString("Delete %1 (MCP)").arg(QString::fromStdString(snap.Name)),
                    [file, parentPath, snap, oldIndex]() -> bool {
                        Roblox::Instance *p = ResolvePreviewPath(file, parentPath);
                        if (p == nullptr)
                            return false;
                        Roblox::Instance *restored = RestorePreviewSubtree(file, snap, p);
                        if (restored == nullptr)
                            return false;
                        MoveChildToIndex(p, restored, oldIndex);
                        return true;
                    },
                    [file, targetPath, preview]() -> bool {
                        Roblox::Instance *cur = ResolvePreviewPath(file, targetPath);
                        if (cur == nullptr || cur == file)
                            return false;
                        preview->PrepareSubtreeRemoval(cur);
                        file->DestroySubtree(cur);
                        return true;
                    });
            }

            mStudioPreview->NotifyFileMutated(info->File);
            UpdateUndoActions();
            return McpToolResult::OkJson({
                { "destroyed", true },
                { "title", info->Title.toStdString() },
                { "path", targetPath },
                { "can_undo", info->History != nullptr && info->History->CanUndo() }
            });
        }
    });
}

void Sdk::UnregisterMcpTools() {
    if (gApp == nullptr || gApp->GetCore() == nullptr)
        return;
    McpServer *mcp = gApp->GetCore()->GetMcpServer();
    if (mcp == nullptr)
        return;

    mcp->UnregisterResource(kSdkProjectsUri);
    for (const char *name : kSdkToolNames)
        mcp->UnregisterTool(name);
}

void Sdk::UpdateMcpStatusButton() {
    if (mMcpStatusButton == nullptr || gApp == nullptr || gApp->GetCore() == nullptr)
        return;
    McpServer *mcp = gApp->GetCore()->GetMcpServer();
    if (mcp != nullptr && mcp->IsRunning()) {
        const QString url = QString("http://%1:%2/mcp")
            .arg(QString::fromStdString(mcp->GetAddress()))
            .arg(mcp->GetBoundPort());
        mMcpStatusButton->setIcon(FluentIcon("circle_small_filled"));
        mMcpStatusButton->setText(QString("MCP: %1").arg(url));
        mMcpStatusButton->setToolTip(
            QString("HTTP MCP server running (%1 tools, %2 resources). Click for status and settings.")
                .arg(mcp->GetToolCount())
                .arg(mcp->GetResourceCount()));
    } else {
        mMcpStatusButton->setIcon(FluentIcon("circle_small"));
        mMcpStatusButton->setText("MCP: Off");
        mMcpStatusButton->setToolTip("HTTP MCP server is stopped. Click for status and settings.");
    }
}

void Sdk::ShowMcpStatusDialog() {
    if (gApp == nullptr || gApp->GetCore() == nullptr)
        return;
    McpServer *mcp = gApp->GetCore()->GetMcpServer();
    Registry *reg = gApp->GetCore()->GetRegistry();

    QDialog dialog(this);
    dialog.setWindowTitle("MCP Server Status");
    dialog.setMinimumWidth(560);

    auto *layout = new QVBoxLayout(&dialog);
    auto *form = new QFormLayout();

    const bool running = mcp != nullptr && mcp->IsRunning();
    const std::string address = running
        ? mcp->GetAddress()
        : (reg != nullptr ? reg->GetKeyValue<std::string>("mcp.address").value_or("127.0.0.1") : "127.0.0.1");
    const uint16_t port = running
        ? mcp->GetBoundPort()
        : (reg != nullptr ? reg->GetKeyValue<uint16_t>("mcp.port").value_or(9090) : static_cast<uint16_t>(9090));
    const QString endpoint = QString("http://%1:%2/mcp%3")
        .arg(QString::fromStdString(address))
        .arg(port)
        .arg(running ? "" : " (stopped)");
    const QString clientUrl = ClientReachableUrl(address, port);
    const std::string token = mcp != nullptr
        ? mcp->GetToken()
        : (reg != nullptr ? reg->GetKeyValue<std::string>("mcp.token").value_or("") : "");

    auto *statusVal = new QLabel(running ? "Running" : "Stopped", &dialog);
    auto *endpointVal = new QLabel(endpoint, &dialog);
    endpointVal->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto *protoVal = new QLabel("MCP 2026-07-28 (Streamable HTTP)", &dialog);
    const bool hasToken = !token.empty();
    auto *authVal = new QLabel(hasToken ? "Bearer token required" : "None (loopback addresses only)", &dialog);
    auto *capsVal = new QLabel(
        mcp != nullptr
            ? QString("%1 tools, %2 resources").arg(mcp->GetToolCount()).arg(mcp->GetResourceCount())
            : "Unavailable",
        &dialog);

    form->addRow("Status:", statusVal);
    form->addRow("Endpoint:", endpointVal);
    form->addRow("Protocol:", protoVal);
    form->addRow("Authentication:", authVal);
    form->addRow("Registered:", capsVal);
    layout->addLayout(form);

    auto *connectHeading = new QLabel("<b>Connect an AI tool</b>", &dialog);
    layout->addSpacing(8);
    layout->addWidget(connectHeading);

    auto *clientRow = new QHBoxLayout();
    auto *clientPicker = new QComboBox(&dialog);
    clientRow->addWidget(new QLabel("Client:", &dialog));
    clientRow->addWidget(clientPicker, 1);
    layout->addLayout(clientRow);

    auto *stepsLabel = new QLabel(&dialog);
    stepsLabel->setWordWrap(true);
    stepsLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(stepsLabel);

    auto *snippetView = new QPlainTextEdit(&dialog);
    snippetView->setReadOnly(true);
    snippetView->setLineWrapMode(QPlainTextEdit::NoWrap);
    snippetView->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    snippetView->setMinimumHeight(160);
    layout->addWidget(snippetView);

    auto *snippetActions = new QHBoxLayout();
    auto *noteLabel = new QLabel(&dialog);
    noteLabel->setWordWrap(true);
    noteLabel->setText(running
        ? "Your client needs to support MCP 2026-07-28. If it can't connect, it may not support that version yet."
        : "The server is stopped. Turn it on in MCP Settings before connecting.");
    auto *copySnippetBtn = new QPushButton("Copy", &dialog);
    snippetActions->addWidget(noteLabel, 1);
    snippetActions->addWidget(copySnippetBtn, 0, Qt::AlignTop);
    layout->addLayout(snippetActions);

    const std::vector<McpClientGuide> guides = BuildMcpClientGuides(clientUrl, token);
    for (const McpClientGuide &guide : guides)
        clientPicker->addItem(guide.Name);
    auto showGuide = [stepsLabel, snippetView, guides](int index) {
        if (index < 0 || static_cast<size_t>(index) >= guides.size())
            return;
        stepsLabel->setText(guides[static_cast<size_t>(index)].Steps);
        snippetView->setPlainText(guides[static_cast<size_t>(index)].Snippet);
    };
    connect(clientPicker, &QComboBox::currentIndexChanged, &dialog, showGuide);
    showGuide(0);
    connect(copySnippetBtn, &QPushButton::clicked, &dialog, [snippetView]() {
        if (QClipboard *cb = QApplication::clipboard(); cb != nullptr)
            cb->setText(snippetView->toPlainText());
    });

    auto *buttons = new QHBoxLayout();
    if (running) {
        auto *copyBtn = new QPushButton("Copy URL", &dialog);
        connect(copyBtn, &QPushButton::clicked, &dialog, [clientUrl]() {
            if (QClipboard *cb = QApplication::clipboard(); cb != nullptr)
                cb->setText(clientUrl);
        });
        buttons->addWidget(copyBtn);
    }
    buttons->addStretch();

    bool openSettings = false;
    auto *settingsBtn = new QPushButton("MCP Settings...", &dialog);
    settingsBtn->setDefault(true);
    settingsBtn->setProperty("accent", true);
    connect(settingsBtn, &QPushButton::clicked, &dialog, [&]() {
        openSettings = true;
        dialog.accept();
    });

    auto *closeBtn = new QPushButton("Close", &dialog);
    connect(closeBtn, &QPushButton::clicked, &dialog, &QDialog::reject);

    buttons->addWidget(settingsBtn);
    buttons->addWidget(closeBtn);
    layout->addLayout(buttons);

    dialog.exec();
    if (openSettings) {
        SettingsDialog settings(this);
        settings.SelectPage("MCP Server");
        settings.exec();
    }
    UpdateMcpStatusButton();
}
