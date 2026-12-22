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
// File: PluginOverviewWidget.cpp
// Description: Overview and visual manifest editor tab for a PluginProject.
#include "PluginOverviewWidget.h"
#include "../PluginManifest.h"
#include "../PluginProject.h"
#include "../../../../Style/FluentIcon.h"
#include "Application.h"
#include "Sdk/Sdk.h"

#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Paths.h>
#include <NoobWarrior/PluginManager.h>
#include <NoobWarrior/FileSystem/ArchiveDbFileSystem.h>
#include <NoobWarrior/FileSystem/StdFileSystem.h>

#include <QApplication>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QImage>
#include <QInputDialog>
#include <QMessageBox>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QToolButton>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>

using namespace NoobWarrior;

namespace {
QLabel* MakeSectionTitle(const QString &text, QWidget *parent) {
    auto *label = new QLabel(text, parent);
    label->setFont(QFont(QApplication::font().family(), 13, QFont::Bold));
    return label;
}

QString PermissionTooltip(Permission perm, bool dangerous) {
    QString desc;
    switch (perm) {
    case Permission::AccessAllPluginDataUrl:
        desc = "Access plugin data URLs outside this plugin's own data folder.";
        break;
    case Permission::AccessAllPluginUrl:
        desc = "Access URLs belonging to other plugins in addition to its own.";
        break;
    case Permission::AccessLocalFile:
        desc = "Read local files on the user's computer through URLs.";
        break;
    case Permission::Database:
        desc = "Open mounted EmuDbs, including the master database (accounts, sessions, forums).";
        break;
    case Permission::Registry:
        desc = "Write registry keys outside this plugin's own plugin.<identifier> namespace.";
        break;
    case Permission::Accounts:
        desc = "Read user accounts and manage registration, invite keys, and shell tickets.";
        break;
    case Permission::Email:
        desc = "Send outgoing email and configure the outgoing mail password.";
        break;
    case Permission::FileBrowser:
        desc = "List, read, and modify files under the data and install folders (including registry.luau) and read logs.";
        break;
    case Permission::ManagePlugins:
        desc = "Enable and disable other installed plugins.";
        break;
    case Permission::Engine:
        desc = "Launch Roblox engine client or server processes.";
        break;
    case Permission::NetServer:
        desc = "Create and listen on HTTP servers.";
        break;
    case Permission::NetClient:
        desc = "Make outgoing TCP/IP and HTTP client requests.";
        break;
    case Permission::OsShell:
        desc = "Execute operating system shell commands.";
        break;
    case Permission::NoobShell:
        desc = "Execute noobWarrior shell commands and scheduled tasks.";
        break;
    case Permission::ScreenRecord:
        desc = "Capture screenshots of the desktop or a specific application window.";
        break;
    case Permission::AudioRecord:
        desc = "Record audio from the desktop or a specific application.";
        break;
    case Permission::Mcp:
        desc = "Register and remove tools and resources on the MCP server.";
        break;
    }
    if (dangerous)
        desc += "\n\nHigh-privilege permission — users are warned before enabling this plugin.";
    return desc;
}

std::string FindFirstScriptInDir(VirtualFileSystem *vfs, const std::string &dir) {
    if (vfs == nullptr)
        return {};
    std::vector<FSEntryInfo> entries = vfs->GetEntriesInDirectory(dir);
    std::sort(entries.begin(), entries.end(), [](const FSEntryInfo &a, const FSEntryInfo &b) {
        if (a.Type != b.Type)
            return a.Type == FSEntryInfo::Type::File;
        return a.Name < b.Name;
    });
    for (const FSEntryInfo &e : entries) {
        if (!e.Exists)
            continue;
        if (e.Type == FSEntryInfo::Type::File) {
            if (e.Name.ends_with(".luau") || e.Name.ends_with(".lua"))
                return e.Path;
        }
    }
    for (const FSEntryInfo &e : entries) {
        if (e.Exists && e.Type == FSEntryInfo::Type::Directory) {
            std::string found = FindFirstScriptInDir(vfs, e.Path);
            if (!found.empty())
                return found;
        }
    }
    return {};
}

int CountVfsFiles(VirtualFileSystem *vfs, const std::string &dir = "/") {
    if (vfs == nullptr)
        return 0;
    int count = 0;
    for (const FSEntryInfo &e : vfs->GetEntriesInDirectory(dir)) {
        if (!e.Exists)
            continue;
        if (e.Type == FSEntryInfo::Type::Directory)
            count += CountVfsFiles(vfs, e.Path);
        else
            count++;
    }
    return count;
}
}

PluginOverviewWidget::PluginOverviewWidget(PluginProject *project, QWidget *parent)
    : QWidget(parent), mProject(project)
{
    setWindowTitle("Overview");
    InitWidgets();
    Refresh();
}

void PluginOverviewWidget::InitWidgets() {
    mTopLayout = new QVBoxLayout(this);
    mTopLayout->setContentsMargins(20, 16, 20, 20);
    mTopLayout->setSpacing(4);

    mTitleHeader = new QLabel("Plugin", this);
    mTitleHeader->setFont(QFont(QApplication::font().family(), 20, QFont::DemiBold));
    mTopLayout->addWidget(mTitleHeader);

    mPathHeader = new QLabel(this);
    mPathHeader->setForegroundRole(QPalette::PlaceholderText);
    mPathHeader->setWordWrap(true);
    mPathHeader->setTextInteractionFlags(Qt::TextSelectableByMouse);
    mTopLayout->addWidget(mPathHeader);

    mManifestErrorLabel = new QLabel(this);
    mManifestErrorLabel->setWordWrap(true);
    mManifestErrorLabel->setStyleSheet(
        "QLabel { color: #f5b942; background-color: rgba(245, 185, 66, 28); "
        "border: 1px solid rgba(245, 185, 66, 90); border-radius: 4px; padding: 6px 8px; }");
    mManifestErrorLabel->setVisible(false);
    connect(mManifestErrorLabel, &QLabel::linkActivated, this, [this]() {
        if (mProject != nullptr && mProject->GetSdk() != nullptr)
            mProject->GetSdk()->ShowProblems();
    });
    mTopLayout->addWidget(mManifestErrorLabel);

    mTopLayout->addSpacing(8);

    mGridLayout = new QGridLayout();
    mGridLayout->setSpacing(12);
    mTopLayout->addLayout(mGridLayout);

    InitMetadataBox();
    InitStructureBox();
    InitPackagingBox();
    InitPermissionsBox();

    mGridLayout->setColumnStretch(0, 1);
    mGridLayout->setColumnStretch(1, 1);

    mTopLayout->addStretch();
}

void PluginOverviewWidget::InitMetadataBox() {
    auto *box = new QGroupBox(this);
    auto *boxLayout = new QVBoxLayout(box);
    boxLayout->setSpacing(10);
    boxLayout->addWidget(MakeSectionTitle("Manifest Metadata", box));

    auto *row = new QHBoxLayout();
    auto *iconCol = new QVBoxLayout();
    iconCol->setSpacing(6);

    mIconLabel = new QLabel(box);
    mIconLabel->setFixedSize(96, 96);
    mIconLabel->setAlignment(Qt::AlignCenter);
    iconCol->addWidget(mIconLabel, 0, Qt::AlignHCenter);

    mChangeIconButton = new QPushButton("Change Icon", box);
    connect(mChangeIconButton, &QPushButton::clicked, this, &PluginOverviewWidget::ChangeIcon);
    iconCol->addWidget(mChangeIconButton);

    mResetIconButton = new QPushButton("Reset Icon", box);
    connect(mResetIconButton, &QPushButton::clicked, this, &PluginOverviewWidget::ResetIcon);
    iconCol->addWidget(mResetIconButton);
    iconCol->addStretch();

    auto *form = new QFormLayout();
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    form->setSpacing(8);
    mIdentifierField = new QLineEdit(box);
    mIdentifierField->setPlaceholderText("myplugin@example.com");
    mTitleField = new QLineEdit(box);
    mTitleField->setPlaceholderText("My Plugin");
    mVersionField = new QLineEdit(box);
    mVersionField->setMaximumWidth(120);
    mAuthorsField = new QLineEdit(box);
    mAuthorsField->setPlaceholderText("author@example.com (comma-separated)");
    mDescriptionField = new QPlainTextEdit(box);
    mDescriptionField->setMinimumHeight(64);
    mDescriptionField->setMaximumHeight(110);
    mDescriptionField->installEventFilter(this);

    connect(mIdentifierField, &QLineEdit::editingFinished, this, &PluginOverviewWidget::CommitManifestEdits);
    connect(mTitleField, &QLineEdit::editingFinished, this, &PluginOverviewWidget::CommitManifestEdits);
    connect(mVersionField, &QLineEdit::editingFinished, this, &PluginOverviewWidget::CommitManifestEdits);
    connect(mAuthorsField, &QLineEdit::editingFinished, this, &PluginOverviewWidget::CommitManifestEdits);
    connect(mTitleField, &QLineEdit::textChanged, this, [this](const QString &t) {
        if (!t.trimmed().isEmpty())
            mTitleHeader->setText(t);
    });

    auto *titleVerRow = new QHBoxLayout();
    titleVerRow->setContentsMargins(0, 0, 0, 0);
    titleVerRow->setSpacing(8);
    titleVerRow->addWidget(mTitleField, 1);
    auto *verLabel = new QLabel("Version", box);
    titleVerRow->addWidget(verLabel);
    titleVerRow->addWidget(mVersionField);

    form->addRow("Identifier", mIdentifierField);
    form->addRow("Title", titleVerRow);
    form->addRow("Authors", mAuthorsField);
    form->addRow("Description", mDescriptionField);

    row->addLayout(iconCol);
    row->addSpacing(16);
    row->addLayout(form, 1);

    boxLayout->addLayout(row);
    // Span full width so long identifiers and descriptions never clip horizontally.
    mGridLayout->addWidget(box, 0, 0, 1, 2);
}

void PluginOverviewWidget::InitStructureBox() {
    auto *box = new QGroupBox(this);
    auto *boxLayout = new QVBoxLayout(box);
    boxLayout->setSpacing(8);
    boxLayout->addWidget(MakeSectionTitle("Structure", box));

    mSummaryLabel = new QLabel(box);
    mSummaryLabel->setWordWrap(true);
    mSummaryLabel->setForegroundRole(QPalette::PlaceholderText);
    boxLayout->addWidget(mSummaryLabel);

    mStructureLinksLayout = new QVBoxLayout();
    mStructureLinksLayout->setContentsMargins(0, 2, 0, 2);
    mStructureLinksLayout->setSpacing(2);
    boxLayout->addLayout(mStructureLinksLayout);

    auto *actions = new QGridLayout();
    actions->setSpacing(6);
    mAddAutorunButton = new QPushButton(FluentIcon("play"), "Add Autorun Script...", box);
    connect(mAddAutorunButton, &QPushButton::clicked, this, &PluginOverviewWidget::PromptAddAutorunScript);
    actions->addWidget(mAddAutorunButton, 0, 0);

    mAddDataModelButton = new QPushButton(FluentIcon("cube_multiple"), "Add DataModel...", box);
    connect(mAddDataModelButton, &QPushButton::clicked, this, &PluginOverviewWidget::PromptAddDataModel);
    actions->addWidget(mAddDataModelButton, 0, 1);

    mEditRawManifestButton = new QPushButton(FluentIcon("document_text"), "Edit manifest.luau", box);
    connect(mEditRawManifestButton, &QPushButton::clicked, this, [this]() {
        if (mProject != nullptr)
            mProject->OpenFile(PluginManifest::FindManifestPath(mProject->GetVfs()));
    });
    actions->addWidget(mEditRawManifestButton, 1, 0, 1, 2);

    boxLayout->addLayout(actions);
    boxLayout->addStretch();
    mGridLayout->addWidget(box, 1, 0);
}

void PluginOverviewWidget::InitPermissionsBox() {
    auto *box = new QGroupBox(this);
    auto *boxLayout = new QVBoxLayout(box);
    boxLayout->setSpacing(8);
    boxLayout->addWidget(MakeSectionTitle("Declared Permissions", box));

    auto *hint = new QLabel(
        "Permissions this plugin requests when enabled. Hover over any permission for details; (!) marks high-privilege access.", box);
    hint->setWordWrap(true);
    hint->setForegroundRole(QPalette::PlaceholderText);
    boxLayout->addWidget(hint);

    auto *grid = new QGridLayout();
    grid->setHorizontalSpacing(16);
    grid->setVerticalSpacing(6);
    constexpr int kCols = 3;
    for (size_t i = 0; i < kPermissions.size(); ++i) {
        const PermissionInfo &info = kPermissions[i];
        QString label = QString::fromUtf8(info.Name.data(), static_cast<qsizetype>(info.Name.size()));
        if (info.Dangerous)
            label += " (!)";
        auto *check = new QCheckBox(label, box);
        check->setToolTip(PermissionTooltip(info.Value, info.Dangerous));
        connect(check, &QCheckBox::toggled, this, [this](bool) {
            if (!mRefreshing)
                CommitManifestEdits();
        });
        mPermissionChecks.push_back({ info.Value, check });
        grid->addWidget(check, static_cast<int>(i / kCols), static_cast<int>(i % kCols));
    }
    boxLayout->addLayout(grid);
    // Span full width in 3 columns so all 17 permissions fit cleanly without vertical crowding.
    mGridLayout->addWidget(box, 2, 0, 1, 2);
}

void PluginOverviewWidget::InitPackagingBox() {
    auto *box = new QGroupBox(this);
    auto *boxLayout = new QVBoxLayout(box);
    boxLayout->setSpacing(8);
    boxLayout->addWidget(MakeSectionTitle("Runtime & Packaging", box));

    auto *form = new QFormLayout();
    form->setSpacing(6);
    mFormatLabel = new QLabel(box);
    mFormatLabel->setWordWrap(true);
    mMountStatusLabel = new QLabel(box);
    mMountStatusLabel->setWordWrap(true);
    form->addRow("Storage", mFormatLabel);
    form->addRow("Emulator", mMountStatusLabel);
    boxLayout->addLayout(form);

    auto *btnGrid = new QGridLayout();
    btnGrid->setSpacing(6);

    mEnableToggleButton = new QPushButton("Enable Plugin", box);
    connect(mEnableToggleButton, &QPushButton::clicked, this, &PluginOverviewWidget::ToggleEnableInEmulator);
    mReloadPluginButton = new QPushButton(FluentIcon("arrow_clockwise"), "Save && Reload", box);
    mReloadPluginButton->setToolTip("Save pending changes and reload this plugin in the emulator (F5).");
    connect(mReloadPluginButton, &QPushButton::clicked, this, &PluginOverviewWidget::ReloadInEmulator);

    mExportArchiveButton = new QPushButton(FluentIcon("save"), "Export as .nwp...", box);
    mExportArchiveButton->setToolTip("Package this plugin into a compressed .nwp (ArchiveDbFileSystem) file.");
    connect(mExportArchiveButton, &QPushButton::clicked, this, &PluginOverviewWidget::ExportAsArchive);

    mUnpackFolderButton = new QPushButton(FluentIcon("folder_open"), "Unpack to Folder...", box);
    mUnpackFolderButton->setToolTip("Extract every file in this plugin to a folder on disk (useful for Git or external editors).");
    connect(mUnpackFolderButton, &QPushButton::clicked, this, &PluginOverviewWidget::UnpackToFolder);

    btnGrid->addWidget(mEnableToggleButton, 0, 0);
    btnGrid->addWidget(mReloadPluginButton, 0, 1);
    btnGrid->addWidget(mExportArchiveButton, 1, 0);
    btnGrid->addWidget(mUnpackFolderButton, 1, 1);
    boxLayout->addLayout(btnGrid);

    mReloadOnChangeCheck = new QCheckBox("Reload when files change", box);
    mReloadOnChangeCheck->setToolTip("While this plugin is enabled, reload it whenever its files change, including from another editor. Applies to every plugin you open.");
    connect(mReloadOnChangeCheck, &QCheckBox::toggled, this, [](bool checked) {
        gApp->GetCore()->GetRegistry()->SetKeyValue("sdk.reload_plugins_on_save", checked);
    });
    boxLayout->addWidget(mReloadOnChangeCheck);

    boxLayout->addStretch();
    mGridLayout->addWidget(box, 1, 1);
}

void PluginOverviewWidget::PromptAddAutorunScript() {
    if (mProject == nullptr || !mProject->IsWritable())
        return;
    bool ok = false;
    QString rel = QInputDialog::getText(this, "New Autorun Script",
        "Script path (relative to plugin root):", QLineEdit::Normal, "luau/main.luau", &ok);
    if (!ok || rel.trimmed().isEmpty())
        return;
    std::string relPath = ArchiveDbFileSystem::NormalizePath(rel.trimmed().toStdString());
    std::string vfsPath = "/" + relPath;
    std::optional<PluginManifest> manifest = mProject->LoadManifestForEdit();
    if (!manifest)
        return;

    ChangeHistory::ScopedRecording recording(mProject->GetChangeHistory(), "Add Autorun Script");
    if (!mProject->GetVfs()->EntryExists(vfsPath)) {
        const std::string starter = "-- Runs when this plugin is loaded by noobWarrior\nprint(\"Hello from plugin!\")\n";
        if (!mProject->WriteFileRecorded(vfsPath, { starter.begin(), starter.end() }, "Add Autorun Script")) {
            QMessageBox::critical(this, "New Autorun Script", "Failed to create script file.");
            return;
        }
    }
    if (std::find(manifest->Autorun.begin(), manifest->Autorun.end(), relPath) == manifest->Autorun.end())
        manifest->Autorun.push_back(relPath);
    mProject->WriteManifest(*manifest, "Add Autorun Script");
    recording.Commit();
    mProject->OpenFile(vfsPath);
}

void PluginOverviewWidget::PromptAddDataModel() {
    if (mProject == nullptr || !mProject->IsWritable())
        return;
    bool ok = false;
    QString dir = QInputDialog::getText(this, "Add DataModel Folder",
        "Folder path (relative to plugin root):", QLineEdit::Normal, "datamodel", &ok);
    if (!ok || dir.trimmed().isEmpty())
        return;
    std::string relDir = ArchiveDbFileSystem::NormalizePath(dir.trimmed().toStdString());
    std::optional<PluginManifest> manifest = mProject->LoadManifestForEdit();
    if (!manifest)
        return;

    ChangeHistory::ScopedRecording recording(mProject->GetChangeHistory(), "Add DataModel Folder");
    if (!mProject->CreateDirectoriesRecorded("/" + relDir + "/ServerScriptService", "Add DataModel Folder")) {
        QMessageBox::critical(this, "Add DataModel Folder", "Could not create the folder.");
        return;
    }
    bool exists = false;
    for (const auto &dm : manifest->DataModels) {
        if (ArchiveDbFileSystem::NormalizePath(dm.Dir) == relDir)
            exists = true;
    }
    if (!exists)
        manifest->DataModels.push_back({ relDir, "Server", true });
    mProject->WriteManifest(*manifest, "Add DataModel Folder");
    recording.Commit();
}

void PluginOverviewWidget::RebuildStructureLinks(const PluginManifest *manifest) {
    if (mStructureLinksLayout == nullptr)
        return;
    while (QLayoutItem *item = mStructureLinksLayout->takeAt(0)) {
        if (QWidget *w = item->widget())
            w->deleteLater();
        delete item;
    }
    if (mProject == nullptr || mProject->GetVfs() == nullptr)
        return;

    auto addLink = [this](const QIcon &icon, const QString &label, const QString &tooltip, std::function<void()> onClick) {
        auto *btn = new QToolButton(this);
        btn->setAutoRaise(true);
        btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        btn->setIcon(icon);
        btn->setText(label);
        btn->setToolTip(tooltip);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(btn, &QToolButton::clicked, this, std::move(onClick));
        mStructureLinksLayout->addWidget(btn);
    };

    const std::string manifestPath = PluginManifest::FindManifestPath(mProject->GetVfs());
    const QString manifestName = QFileInfo(QString::fromStdString(manifestPath)).fileName();
    addLink(FluentIcon("settings"), manifestName, "Open plugin manifest in the script editor", [this, manifestPath]() {
        if (mProject != nullptr)
            mProject->OpenFile(manifestPath);
    });

    if (manifest == nullptr)
        return;

    int shownScripts = 0;
    constexpr int kMaxQuickScripts = 4;
    for (const std::string &rel : manifest->Autorun) {
        if (shownScripts >= kMaxQuickScripts)
            break;
        const std::string norm = "/" + ArchiveDbFileSystem::NormalizePath(rel);
        const bool exists = mProject->GetVfs()->EntryExists(norm);
        const QString text = QString::fromStdString(rel) + (exists ? "" : " (missing)");
        addLink(FluentIcon("play"), text,
            exists ? QString("Open %1").arg(QString::fromStdString(norm)) : "Declared in manifest but not found in plugin files",
            [this, norm, exists]() {
                if (exists && mProject != nullptr)
                    mProject->OpenFile(norm);
            });
        shownScripts++;
    }

    for (const auto &dm : manifest->DataModels) {
        const std::string normDir = "/" + ArchiveDbFileSystem::NormalizePath(dm.Dir);
        const std::string firstScript = FindFirstScriptInDir(mProject->GetVfs(), normDir);
        const QString label = QString("%1 (%2)").arg(
            QString::fromStdString(dm.Dir),
            dm.Side.empty() ? QString("Server") : QString::fromStdString(dm.Side));
        addLink(FluentIcon("cube_multiple"), label,
            firstScript.empty()
                ? QString("DataModel folder %1").arg(QString::fromStdString(normDir))
                : QString("Open %1").arg(QString::fromStdString(firstScript)),
            [this, firstScript]() {
                if (!firstScript.empty() && mProject != nullptr)
                    mProject->OpenFile(firstScript);
            });
    }
}

bool PluginOverviewWidget::eventFilter(QObject *watched, QEvent *event) {
    if (watched == mDescriptionField && event->type() == QEvent::FocusOut && !mRefreshing)
        CommitManifestEdits();
    return QWidget::eventFilter(watched, event);
}

void PluginOverviewWidget::ShowIcon(const std::string &iconRelPath) {
    QPixmap pm;
    if (mProject != nullptr && mProject->GetVfs() != nullptr) {
        std::vector<std::string> candidates;
        if (!iconRelPath.empty())
            candidates.push_back("/" + ArchiveDbFileSystem::NormalizePath(iconRelPath));
        candidates.push_back("/icon.png");
        for (const std::string &c : candidates) {
            std::vector<unsigned char> bytes;
            if (PluginManifest::ReadVfsFile(mProject->GetVfs(), c, &bytes) && !bytes.empty()) {
                QImage img;
                if (img.loadFromData(bytes.data(), static_cast<int>(bytes.size()))) {
                    pm = QPixmap::fromImage(img).scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                    break;
                }
            }
        }
    }
    if (pm.isNull())
        pm = FluentIcon("puzzle_piece").pixmap(72, 72);
    mIconLabel->setPixmap(pm);
}

void PluginOverviewWidget::UpdateProblemsLabel(bool manifestParsed, const QString &parseError) {
    if (!manifestParsed) {
        mManifestErrorLabel->setText(QString("Could not parse manifest: %1").arg(parseError.toHtmlEscaped()));
        mManifestErrorLabel->setVisible(true);
        return;
    }
    const std::size_t count = mProject->GetProblems().size();
    mManifestErrorLabel->setVisible(count > 0);
    mManifestErrorLabel->setText(QString("Found %1 problem%2 in this plugin. <a href=\"problems\">Show %3</a>")
        .arg(count).arg(count == 1 ? "" : "s", count == 1 ? "it" : "them"));
}

void PluginOverviewWidget::Refresh() {
    if (mProject == nullptr || mProject->Fail())
        return;

    mRefreshing = true;

    const bool writable = mProject->IsWritable();
    std::string parseErr;
    std::optional<PluginManifest> manifest = PluginManifest::LoadFromVfs(mProject->GetVfs(), &parseErr);

    mPathHeader->setText(mProject->GetFilePath().empty()
        ? "In-memory plugin (not saved to disk yet)"
        : QString::fromStdString(mProject->GetFilePath().string()));

    if (!manifest.has_value()) {
        mTitleHeader->setText(mProject->GetTitle());
        ShowIcon("");
        mSummaryLabel->setText(QString("%1 file%2 total").arg(CountVfsFiles(mProject->GetVfs())).arg(CountVfsFiles(mProject->GetVfs()) == 1 ? "" : "s"));
        RebuildStructureLinks(nullptr);
    } else {
        mTitleHeader->setText(manifest->Title.empty() ? mProject->GetTitle() : QString::fromStdString(manifest->Title));

        {
            QSignalBlocker b1(mIdentifierField), b2(mTitleField), b3(mVersionField), b4(mAuthorsField), b5(mDescriptionField);
            if (!mIdentifierField->isModified())
                mIdentifierField->setText(QString::fromStdString(manifest->Identifier));
            if (!mTitleField->isModified())
                mTitleField->setText(QString::fromStdString(manifest->Title));
            if (!mVersionField->isModified())
                mVersionField->setText(QString::fromStdString(manifest->Version));

            QStringList authors;
            for (const std::string &a : manifest->Authors)
                authors << QString::fromStdString(a);
            if (!mAuthorsField->isModified())
                mAuthorsField->setText(authors.join(", "));
            if (!mDescriptionField->document()->isModified()) {
                mDescriptionField->setPlainText(QString::fromStdString(manifest->Description));
                mDescriptionField->document()->setModified(false);
            }
        }

        ShowIcon(manifest->Icon);

        mStoredPermissions = { manifest->Permissions.begin(), manifest->Permissions.end() };
        for (auto &[perm, check] : mPermissionChecks) {
            QSignalBlocker blocker(check);
            std::string name(GetPermissionInfo(perm).Name);
            bool has = std::find(manifest->Permissions.begin(), manifest->Permissions.end(), name) != manifest->Permissions.end();
            check->setChecked(has);
        }

        const int totalFiles = CountVfsFiles(mProject->GetVfs());
        const size_t engineCount = manifest->EngineAutorunClient.size()
            + manifest->EngineAutorunServer.size()
            + manifest->EngineAutorunShared.size();
        mSummaryLabel->setText(QString(
            "%1 file%2 · %3 autorun · %4 engine · %5 DataModel%6 · %7 database%8")
            .arg(totalFiles).arg(totalFiles == 1 ? "" : "s")
            .arg(manifest->Autorun.size())
            .arg(engineCount)
            .arg(manifest->DataModels.size()).arg(manifest->DataModels.size() == 1 ? "" : "s")
            .arg(manifest->Databases.size()).arg(manifest->Databases.size() == 1 ? "" : "s"));
        RebuildStructureLinks(&(*manifest));
    }

    UpdateProblemsLabel(manifest.has_value(), QString::fromStdString(parseErr));
    {
        QSignalBlocker blocker(mReloadOnChangeCheck);
        mReloadOnChangeCheck->setChecked(gApp->GetCore()->GetRegistry()->GetKeyValue<bool>("sdk.reload_plugins_on_save").value_or(false));
    }

    const bool editable = writable &&
        (manifest.has_value() || !mProject->GetVfs()->EntryExists(PluginManifest::FindManifestPath(mProject->GetVfs())));
    mIdentifierField->setReadOnly(!editable);
    mTitleField->setReadOnly(!editable);
    mVersionField->setReadOnly(!editable);
    mAuthorsField->setReadOnly(!editable);
    mDescriptionField->setReadOnly(!editable);
    for (auto &[perm, check] : mPermissionChecks)
        check->setEnabled(editable);
    mChangeIconButton->setEnabled(editable);
    mResetIconButton->setEnabled(editable);
    mAddAutorunButton->setEnabled(editable);
    mAddDataModelButton->setEnabled(editable);

    if (mProject->IsArchiveBacked()) {
        mFormatLabel->setText("Plugin Archive (.nwp)");
        mFormatLabel->setToolTip("Compressed ArchiveDbFileSystem archive. Press Ctrl+S to commit changes to disk.");
    } else if (mProject->IsDirectoryBacked()) {
        mFormatLabel->setText("Unpacked Plugin Folder");
        mFormatLabel->setToolTip("Loose files on disk (StdFileSystem). Changes are written directly.");
    } else {
        mFormatLabel->setText("Read-only Archive (.zip)");
        mFormatLabel->setToolTip("Zip archives are read-only. Use Export as .nwp... to create an editable copy.");
    }

    // Check whether this plugin lives in the plugins folder and is currently mounted.
    PluginManager *pm = gApp->GetCore()->GetPluginManager();
    const std::string identifier = manifest ? manifest->Identifier : std::string();
    Plugin *mounted = FindMountedCopy();
    const bool blockedByOther = mounted == nullptr && !identifier.empty() && pm->GetPluginFromIdentifier(identifier) != nullptr;

    if (mounted != nullptr) {
        mMountStatusLabel->setText("Enabled and loaded in the emulator.");
        mEnableToggleButton->setText("Disable Plugin");
        mEnableToggleButton->setEnabled(!mounted->IsPrivileged());
        mReloadPluginButton->setEnabled(true);
    } else if (blockedByOther) {
        mMountStatusLabel->setText("Another plugin with this identifier is already loaded.");
        mEnableToggleButton->setText("Enable Plugin");
        mEnableToggleButton->setEnabled(false);
        mReloadPluginButton->setEnabled(false);
    } else if (IsInPluginsFolder()) {
        mMountStatusLabel->setText("Installed in plugins folder (not enabled yet).");
        mEnableToggleButton->setText("Enable Plugin");
        mEnableToggleButton->setEnabled(true);
        mReloadPluginButton->setEnabled(false);
    } else {
        const bool saved = !mProject->GetFilePath().empty();
        mMountStatusLabel->setText(!saved ? "Save this plugin to enable it."
            : pm->IsPluginLinked(mProject->GetFilePath()) ? "Linked to noobWarrior from this folder (not enabled yet)."
            : "Outside the plugins folder. Enabling it links it, so it runs from where it is.");
        mEnableToggleButton->setText("Enable Plugin");
        mEnableToggleButton->setEnabled(saved);
        mReloadPluginButton->setEnabled(false);
    }

    mRefreshing = false;
}

bool PluginOverviewWidget::CommitManifestEdits() {
    if (mRefreshing || mCommitting || mProject == nullptr || !mProject->IsWritable())
        return true;
    QScopedValueRollback<bool> committing(mCommitting, true);

    const std::vector<QLineEdit*> lineFields = { mIdentifierField, mTitleField, mVersionField, mAuthorsField };
    std::vector<QLineEdit*> modifiedFields;
    for (QLineEdit *field : lineFields) {
        if (field->isModified())
            modifiedFields.push_back(field);
    }
    const bool descriptionModified = mDescriptionField->document()->isModified();
    const auto isModified = [&](QLineEdit *field) {
        return std::find(modifiedFields.begin(), modifiedFields.end(), field) != modifiedFields.end();
    };

    std::vector<std::pair<std::string, bool>> permissions;
    for (const auto &[perm, check] : mPermissionChecks) {
        const std::string name(GetPermissionInfo(perm).Name);
        const bool stored = mStoredPermissions.contains(name);
        if (check->isChecked() != stored)
            permissions.emplace_back(name, check->isChecked());
    }
    if (modifiedFields.empty() && !descriptionModified && permissions.empty())
        return true;

    const auto setModified = [&](bool modified) {
        for (QLineEdit *field : modifiedFields)
            field->setModified(modified);
        if (descriptionModified)
            mDescriptionField->document()->setModified(modified);
    };
    setModified(false);

    const std::string identifier = mIdentifierField->text().trimmed().toStdString();
    const std::string title = mTitleField->text().trimmed().toStdString();
    const std::string version = mVersionField->text().trimmed().toStdString();
    const std::string description = mDescriptionField->toPlainText().toStdString();
    const QStringList authors = mAuthorsField->text().split(',', Qt::SkipEmptyParts);

    std::optional<PluginManifest> current = mProject->LoadManifestForEdit();
    if (!current) {
        setModified(true);
        Refresh();
        return false;
    }

    PluginManifest updated = *current;
    if (isModified(mIdentifierField))
        updated.Identifier = identifier;
    if (isModified(mTitleField))
        updated.Title = title;
    if (isModified(mVersionField))
        updated.Version = version.empty() ? "v1.0" : version;
    if (descriptionModified)
        updated.Description = description;
    if (isModified(mAuthorsField)) {
        updated.Authors.clear();
        for (const QString &part : authors) {
            if (const QString author = part.trimmed(); !author.isEmpty())
                updated.Authors.push_back(author.toStdString());
        }
    }
    for (const auto &[name, enabled] : permissions) {
        std::erase(updated.Permissions, name);
        if (enabled)
            updated.Permissions.push_back(name);
    }

    if (updated == *current) {
        Refresh();
        return true;
    }
    if (!mProject->WriteManifest(updated, "Edit Plugin Manifest")) {
        Refresh();
        return false;
    }
    return true;
}

void PluginOverviewWidget::ChangeIcon() {
    if (mProject == nullptr || !mProject->IsWritable())
        return;

    QString filePath = QFileDialog::getOpenFileName(this, "Change Plugin Icon", QString(),
        "Image Files (*.png *.jpg *.jpeg *.bmp *.gif)");
    if (filePath.isEmpty())
        return;

    std::ifstream in(filePath.toStdString(), std::ios::binary);
    if (!in.is_open())
        return;
    std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

    QString ext = QFileInfo(filePath).suffix().toLower();
    if (ext.isEmpty()) ext = "png";
    std::string destRel = "icon." + ext.toStdString();
    std::optional<PluginManifest> manifest = mProject->LoadManifestForEdit();
    if (!manifest)
        return;
    ChangeHistory::ScopedRecording recording(mProject->GetChangeHistory(), "Change Plugin Icon");
    if (!mProject->WriteFileRecorded("/" + destRel, bytes, "Change Plugin Icon")) {
        QMessageBox::critical(this, "Change Icon", "Could not write icon into plugin.");
        return;
    }

    manifest->Icon = destRel;
    mProject->WriteManifest(*manifest, "Change Plugin Icon");
    recording.Commit();
}

void PluginOverviewWidget::ResetIcon() {
    if (mProject == nullptr || !mProject->IsWritable())
        return;

    std::optional<PluginManifest> manifest = mProject->LoadManifestForEdit();
    if (!manifest)
        return;
    ChangeHistory::ScopedRecording recording(mProject->GetChangeHistory(), "Reset Plugin Icon");
    if (!manifest->Icon.empty()) {
        const std::string iconPath = "/" + ArchiveDbFileSystem::NormalizePath(manifest->Icon);
        manifest->Icon.clear();
        if (mProject->WriteManifest(*manifest, "Reset Plugin Icon"))
            mProject->DeleteFileRecorded(iconPath, "Reset Plugin Icon");
    } else {
        mProject->DeleteFileRecorded("/icon.png", "Reset Plugin Icon");
    }
    recording.Commit();
    mProject->NotifyStructureChanged();
}

void PluginOverviewWidget::ExportAsArchive() {
    if (mProject == nullptr)
        return;

    QString suggested = QString::fromStdString((gApp->GetCore()->GetUserDataDir() / NW_PATH_PLUGINS).string());
    if (!mProject->GetFilePath().empty()) {
        std::filesystem::path stem = mProject->GetFilePath().stem();
        if (!stem.empty())
            suggested = QString::fromStdString((gApp->GetCore()->GetUserDataDir() / NW_PATH_PLUGINS / (stem.string() + ".nwp")).string());
    }

    QString dest = QFileDialog::getSaveFileName(this, "Export Plugin Archive", suggested,
        "noobWarrior Plugin Archive (*.nwp *.sqlar)");
    if (dest.isEmpty())
        return;
    if (!dest.endsWith(".nwp", Qt::CaseInsensitive) && !dest.endsWith(".sqlar", Qt::CaseInsensitive))
        dest += ".nwp";

    if (!mProject->SaveAs(std::filesystem::path(dest.toStdString()))) {
        QMessageBox::critical(this, "Export Failed", mProject->GetSaveFailMsg());
        return;
    }
    QMessageBox::information(this, "Exported", QString("Plugin archive exported to:\n%1").arg(dest));
}

void PluginOverviewWidget::UnpackToFolder() {
    if (mProject == nullptr || mProject->GetVfs() == nullptr)
        return;

    QString dir = QFileDialog::getExistingDirectory(this, "Unpack Plugin To Folder",
        QString::fromStdString((gApp->GetCore()->GetUserDataDir() / NW_PATH_PLUGINS).string()));
    if (dir.isEmpty())
        return;

    std::filesystem::path destRoot = std::filesystem::path(dir.toStdString());
    std::string subName = mProject->GetFilePath().stem().string();
    if (subName.empty())
        subName = "plugin";
    std::filesystem::path dest = destRoot / subName;
    std::error_code ec;
    if (std::filesystem::exists(dest, ec) && !(std::filesystem::is_directory(dest, ec) && std::filesystem::is_empty(dest, ec))) {
        if (QMessageBox::warning(this, "Unpack Plugin To Folder",
                QString("This location already contains files:\n%1\n\nFiles with the same names will be overwritten. Continue?")
                    .arg(QString::fromStdString(dest.string())),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return;
    }
    if (!mProject->FlushOpenEditors()) {
        QMessageBox::warning(this, "Unpack Failed", "One or more open files could not be written.");
        return;
    }
    std::filesystem::create_directories(dest, ec);

    StdFileSystem dstFs(dest);
    if (!PluginManifest::CopyVfsTree(mProject->GetVfs(), &dstFs, "/")) {
        QMessageBox::warning(this, "Unpack Failed", "Some files could not be unpacked.");
        return;
    }
    QMessageBox::information(this, "Unpacked", QString("Plugin unpacked to:\n%1").arg(QString::fromStdString(dest.string())));
}

bool PluginOverviewWidget::IsInPluginsFolder() const {
    if (mProject->GetFilePath().empty())
        return false;
    std::error_code ec;
    return std::filesystem::equivalent(mProject->GetFilePath().parent_path(),
        gApp->GetCore()->GetUserDataDir() / NW_PATH_PLUGINS, ec);
}

Plugin* PluginOverviewWidget::FindMountedCopy() const {
    if (mProject->GetFilePath().empty())
        return nullptr;
    for (Plugin *plugin : gApp->GetCore()->GetPluginManager()->GetMountedPlugins()) {
        std::error_code ec;
        if (std::filesystem::equivalent(plugin->GetFilePath(), mProject->GetFilePath(), ec))
            return plugin;
    }
    return nullptr;
}

void PluginOverviewWidget::ToggleEnableInEmulator() {
    if (mProject == nullptr || mProject->GetFilePath().empty())
        return;

    if (mProject->IsWritable() && !mProject->Save()) {
        QMessageBox::critical(this, "Save Failed", mProject->GetSaveFailMsg());
        return;
    }

    std::optional<PluginManifest> manifest = PluginManifest::LoadFromVfs(mProject->GetVfs());
    if (!manifest || manifest->Identifier.empty()) {
        QMessageBox::warning(this, "Invalid Manifest", "Set a valid plugin identifier in the manifest first.");
        return;
    }

    PluginManager *pm = gApp->GetCore()->GetPluginManager();
    if (Plugin *mounted = FindMountedCopy(); mounted != nullptr) {
        DisableInEmulator(mounted);
        Refresh();
        return;
    }

    const std::filesystem::path path = mProject->GetFilePath();
    const bool wasLinked = pm->IsPluginLinked(path);
    if (!pm->LinkPlugin(path))
        return;
    const std::string name = pm->GetSelectionName(path);
    pm->SetPluginSelected(name, true);
    if (std::string error; !pm->Load(path, &error)) {
        pm->SetPluginSelected(name, false);
        if (!wasLinked)
            pm->UnlinkPlugin(path);
        QMessageBox::warning(this, "Load Failed", QString("This plugin wasn't loaded because %1").arg(QString::fromStdString(error)));
        Refresh();
        return;
    }
    mProject->MarkFilesSeen();
    Refresh();
    if (Sdk *sdk = mProject->GetSdk(); sdk != nullptr && sdk->GetNotifications() != nullptr) {
        sdk->GetNotifications()->Notify("Plugin Enabled",
            QString("\"%1\" is now enabled and loaded in the emulator.").arg(mProject->GetTitle()));
    }
}

void PluginOverviewWidget::DisableInEmulator(Plugin *mounted) {
    if (mounted->IsPrivileged())
        return;
    PluginManager *pm = gApp->GetCore()->GetPluginManager();
    std::vector<Plugin*> affected = pm->GetDependents(mounted->GetIdentifier());
    if (!affected.empty()) {
        QStringList titles;
        for (Plugin *dependent : affected)
            titles << QString::fromStdString(dependent->GetProperties().Title);
        if (QMessageBox::question(this, "Disable Plugin",
                QString("These plugins need this one, so they'll be disabled too:\n\n%1").arg(titles.join("\n")),
                QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Ok)
            return;
    }
    affected.insert(affected.begin(), mounted);
    for (auto it = affected.rbegin(); it != affected.rend(); ++it) {
        pm->SetPluginSelected(pm->GetSelectionName((*it)->GetFilePath()), false);
        pm->Unmount(*it);
    }
}

void PluginOverviewWidget::ReloadAfterChange() {
    Plugin *mounted = FindMountedCopy();
    if (mounted == nullptr || !mReloadOnChangeCheck->isChecked())
        return;
    QString error;
    const auto &problems = mProject->GetProblems();
    const auto broken = std::ranges::find(problems, PluginProblem::Severity::Error, &PluginProblem::Level);
    if (broken != problems.end())
        error = QString::fromStdString(broken->Describe());
    else if (std::string reason; !gApp->GetCore()->GetPluginManager()->Reload(mounted, &reason))
        error = QString::fromStdString(reason);
    Refresh();
    if (Sdk *sdk = mProject->GetSdk(); sdk != nullptr && sdk->GetNotifications() != nullptr) {
        sdk->GetNotifications()->Notify(error.isEmpty() ? "Plugin Reloaded" : "Plugin Not Reloaded",
            error.isEmpty() ? QString("\"%1\" changed and was reloaded.").arg(mProject->GetTitle()) : error);
    }
}

void PluginOverviewWidget::ReloadInEmulator() {
    if (mProject == nullptr || mProject->GetFilePath().empty())
        return;

    if (FindMountedCopy() == nullptr) {
        QMessageBox::information(this, "Plugin Not Enabled", "Enable this plugin before reloading it in the emulator.");
        return;
    }

    if (mProject->IsWritable() && !mProject->Save()) {
        QMessageBox::critical(this, "Save Failed", mProject->GetSaveFailMsg());
        return;
    }

    std::optional<PluginManifest> manifest = PluginManifest::LoadFromVfs(mProject->GetVfs());
    if (!manifest || manifest->Identifier.empty())
        return;

    // Saving may have reloaded it already.
    Plugin *mounted = FindMountedCopy();
    mProject->MarkFilesSeen();
    if (std::string error; !gApp->GetCore()->GetPluginManager()->Reload(mounted, &error)) {
        QMessageBox::warning(this, "Reload Failed", QString("This plugin wasn't reloaded because %1").arg(QString::fromStdString(error)));
        Refresh();
        return;
    }
    Refresh();
    if (Sdk *sdk = mProject->GetSdk(); sdk != nullptr && sdk->GetNotifications() != nullptr) {
        sdk->GetNotifications()->Notify("Plugin Reloaded",
            QString("\"%1\" was saved and reloaded in the emulator.").arg(mProject->GetTitle()));
    }
}
