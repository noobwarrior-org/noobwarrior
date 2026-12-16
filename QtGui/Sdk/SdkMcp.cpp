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
#include "Sdk/Studio/SourceEditorContainer.h"
#include "Settings/SettingsDialog.h"

#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include <NoobWarrior/Mcp/McpServer.h>
#include <NoobWarrior/NoobWarrior.h>

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

#include <nlohmann/json.hpp>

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
    "sdk_refresh"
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
}

bool Sdk::OpenProjectFromPath(const std::filesystem::path &path, OpenDbMode mode, std::string *errorOut) {
    auto fail = [&](std::string msg) {
        if (errorOut != nullptr)
            *errorOut = std::move(msg);
        return false;
    };

    if (Project *existing = GetProjectFromPath(path); existing != nullptr) {
        FocusProject(existing);
        return true;
    }

    std::ifstream file(path, std::ios::binary);
    if (file.fail())
        return fail("Could not open file: " + path.string());
    std::string header(6, '\0');
    file.read(header.data(), 6);
    file.close();

    if (header.compare("SQLite") != 0)
        return fail("File is not a valid SQLite/.nwdb project.");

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
            ChangeHistory *hist = proj->GetChangeHistory();
            list.push_back({
                { "index", i },
                { "title", proj->GetTitle().toStdString() },
                { "file_path", proj->GetFilePath().string() },
                { "focused", proj == mFocusedProject },
                { "dirty", proj->IsDirty() },
                { "shared_live", dbProj != nullptr && dbProj->IsShared() },
                { "backing_up", IsBackingUp(proj) },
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
        "Opens a .nwdb project in the noobWarrior SDK window without showing modal prompts.",
        {
            { "type", "object" },
            { "properties", {
                { "path", { { "type", "string" }, { "description", "Path to the .nwdb database file." } } },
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
