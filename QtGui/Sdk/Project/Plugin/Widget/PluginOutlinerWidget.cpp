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
// File: PluginOutlinerWidget.cpp
// Description: JetBrains-style dockable Project Outliner for PluginProject (semantic Outline + raw Files tree).
#include "PluginOutlinerWidget.h"
#include "../PluginManifest.h"
#include "../PluginProject.h"
#include "../../../../Style/FluentIcon.h"
#include "Sdk/Sdk.h"

#include <NoobWarrior/EmuDb/EmuDb.h>
#include <NoobWarrior/FileSystem/ArchiveDbFileSystem.h>
#include <NoobWarrior/FileSystem/StdFileSystem.h>

#include <QDropEvent>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <functional>

using namespace NoobWarrior;

namespace {
constexpr int kVfsPathRole  = Qt::UserRole + 1; // Real VFS path to open/rename/delete
constexpr int kKindRole     = Qt::UserRole + 2; // NodeKind
constexpr int kDirRole      = Qt::UserRole + 3; // Directory to create new children inside
constexpr int kStateKeyRole = Qt::UserRole + 4; // Stable key for preserving expanded state
constexpr int kDataModelRole = Qt::UserRole + 5; // bool: whether item sits inside a DataModel tree

enum class NodeKind {
    Root,
    Manifest,
    SectionAutorun,
    SectionEngine,
    SectionEngineClient,
    SectionEngineServer,
    SectionEngineShared,
    SectionDataModel,
    DataModelMount,
    SectionDatabases,
    SectionStyles,
    SectionOther,
    Directory,
    File,
    CollapsedScriptDir
};

std::string NormPath(const std::string &p) {
    std::string n = ArchiveDbFileSystem::NormalizePath(p);
    return n.empty() ? "/" : "/" + n;
}

std::string LowerStr(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string ParentOf(const std::string &normPath) {
    if (normPath.empty() || normPath == "/")
        return "/";
    size_t slash = normPath.find_last_of('/');
    if (slash == std::string::npos || slash == 0)
        return "/";
    return normPath.substr(0, slash);
}

std::string JoinPath(const std::string &dir, const std::string &name) {
    if (dir.empty() || dir == "/")
        return NormPath("/" + name);
    return NormPath(dir + "/" + name);
}

struct VfsSubtreeSnapshot {
    std::string Path;
    bool IsDirectory { false };
    std::vector<unsigned char> Data;
    std::vector<VfsSubtreeSnapshot> Children;
};

VfsSubtreeSnapshot CaptureSubtree(VirtualFileSystem *vfs, const std::string &path) {
    VfsSubtreeSnapshot snap;
    snap.Path = NormPath(path);
    FSEntryInfo info = vfs->GetEntryFromPath(snap.Path);
    snap.IsDirectory = info.Type == FSEntryInfo::Type::Directory;
    if (snap.IsDirectory) {
        for (const FSEntryInfo &child : vfs->GetEntriesInDirectory(snap.Path)) {
            if (child.Exists)
                snap.Children.push_back(CaptureSubtree(vfs, child.Path));
        }
    } else {
        PluginManifest::ReadVfsFile(vfs, snap.Path, &snap.Data);
    }
    return snap;
}

bool RestoreSubtree(VirtualFileSystem *vfs, const VfsSubtreeSnapshot &snap) {
    if (snap.IsDirectory) {
        if (vfs->CreateDirectories(snap.Path) != VirtualFileSystem::Response::Success)
            return false;
        for (const VfsSubtreeSnapshot &child : snap.Children) {
            if (!RestoreSubtree(vfs, child))
                return false;
        }
        return true;
    }
    return vfs->WriteFile(snap.Path, snap.Data) == VirtualFileSystem::Response::Success;
}

// A QTreeWidget subclass that supports dragging items to move them inside the VFS
// and dropping external OS files straight into a folder.
class OutlinerTreeWidget : public QTreeWidget {
public:
    using QTreeWidget::QTreeWidget;
    std::function<void(const std::string &srcPath, const std::string &destDir)> OnMoveEntry;
    std::function<void(const QStringList &localFiles, const std::string &destDir)> OnImportLocalFiles;
    std::function<bool()> IsWritableCb;

protected:
    void dragEnterEvent(QDragEnterEvent *event) override {
        if (IsWritableCb && !IsWritableCb()) {
            event->ignore();
            return;
        }
        if (event->mimeData()->hasUrls() || event->source() == this) {
            event->acceptProposedAction();
            return;
        }
        QTreeWidget::dragEnterEvent(event);
    }

    void dragMoveEvent(QDragMoveEvent *event) override {
        if (IsWritableCb && !IsWritableCb()) {
            event->ignore();
            return;
        }
        if (event->mimeData()->hasUrls() || event->source() == this) {
            event->acceptProposedAction();
            return;
        }
        QTreeWidget::dragMoveEvent(event);
    }

    void dropEvent(QDropEvent *event) override {
        if (IsWritableCb && !IsWritableCb()) {
            event->ignore();
            return;
        }
        QTreeWidgetItem *target = itemAt(event->position().toPoint());
        std::string destDir = "/";
        if (target != nullptr) {
            QString d = target->data(0, kDirRole).toString();
            if (!d.isEmpty())
                destDir = d.toStdString();
        }

        if (event->mimeData()->hasUrls()) {
            QStringList files;
            for (const QUrl &url : event->mimeData()->urls()) {
                QString local = url.toLocalFile();
                if (!local.isEmpty())
                    files << local;
            }
            if (!files.isEmpty() && OnImportLocalFiles)
                OnImportLocalFiles(files, destDir);
            event->setDropAction(Qt::CopyAction);
            event->accept();
            return;
        }

        if (event->source() == this) {
            QTreeWidgetItem *dragged = currentItem();
            if (dragged != nullptr && dragged != target) {
                const auto kind = static_cast<NodeKind>(dragged->data(0, kKindRole).toInt());
                QString src;
                if (kind == NodeKind::CollapsedScriptDir)
                    src = dragged->data(0, kDirRole).toString();
                else if (kind == NodeKind::File || kind == NodeKind::Directory)
                    src = dragged->data(0, kVfsPathRole).toString();
                if (!src.isEmpty() && OnMoveEntry)
                    OnMoveEntry(src.toStdString(), destDir);
            }
            event->setDropAction(Qt::CopyAction);
            event->accept();
            return;
        }
        event->ignore();
    }
};
}

PluginOutlinerWidget::PluginOutlinerWidget(QWidget *parent) : QDockWidget(parent) {
    setWindowTitle("Plugin Outliner");
    InitWidgets();
    Refresh();
}

void PluginOutlinerWidget::InitWidgets() {
    mMainWidget = new QWidget(this);
    setWidget(mMainWidget);

    auto *layout = new QVBoxLayout(mMainWidget);
    layout->setContentsMargins(2, 2, 2, 2);
    layout->setSpacing(4);

    // ---- Compact single-row header: Filter input + action buttons ----
    auto *topRow = new QHBoxLayout();
    topRow->setContentsMargins(0, 0, 0, 0);
    topRow->setSpacing(2);

    mSearchEdit = new QLineEdit(mMainWidget);
    mSearchEdit->setPlaceholderText("Filter outline...");
    mSearchEdit->setClearButtonEnabled(true);
    topRow->addWidget(mSearchEdit, 1);

    auto makeBtn = [this](const QString &icon, const QString &tip) {
        auto *btn = new QToolButton(mMainWidget);
        btn->setIcon(FluentIcon(icon));
        btn->setToolTip(tip);
        btn->setAutoRaise(true);
        return btn;
    };

    mNewButton = makeBtn("document_add", "New script, service, or folder...");
    mLocateButton = makeBtn("search", "Select opened file in outliner");
    mCollapseButton = makeBtn("arrow_up", "Collapse all");
    mRefreshButton = makeBtn("arrow_clockwise", "Refresh");

    topRow->addWidget(mNewButton);
    topRow->addWidget(mLocateButton);
    topRow->addWidget(mCollapseButton);
    topRow->addWidget(mRefreshButton);
    layout->addLayout(topRow);

    mStack = new QStackedWidget(mMainWidget);

    auto *tree = new OutlinerTreeWidget(mStack);
    tree->setHeaderHidden(true);
    tree->setUniformRowHeights(true);
    tree->setAnimated(true);
    tree->setIndentation(16);
    tree->setIconSize(QSize(16, 16));
    tree->setSelectionMode(QAbstractItemView::SingleSelection);
    tree->setContextMenuPolicy(Qt::CustomContextMenu);
    tree->setDragEnabled(true);
    tree->setAcceptDrops(true);
    tree->setDropIndicatorShown(true);
    tree->setDragDropMode(QAbstractItemView::DragDrop);
    tree->installEventFilter(this);

    tree->IsWritableCb = [this]() {
        PluginProject *p = GetFocusedPlugin();
        return p != nullptr && p->IsWritable();
    };
    tree->OnMoveEntry = [this](const std::string &srcPath, const std::string &destDir) {
        DoMoveEntry(srcPath, destDir);
    };
    tree->OnImportLocalFiles = [this](const QStringList &localFiles, const std::string &destDir) {
        PluginProject *project = GetFocusedPlugin();
        if (project == nullptr || !project->IsWritable())
            return;
        project->ImportLocalFiles(localFiles, destDir, this);
    };

    mTree = tree;

    mPlaceholderLabel = new QLabel("Open or create a plugin project (.nwp or folder) to view its outline.", mStack);
    mPlaceholderLabel->setAlignment(Qt::AlignCenter);
    mPlaceholderLabel->setWordWrap(true);
    mPlaceholderLabel->setForegroundRole(QPalette::PlaceholderText);

    mStack->addWidget(mTree);
    mStack->addWidget(mPlaceholderLabel);
    layout->addWidget(mStack, 1);

    connect(mNewButton, &QToolButton::clicked, this, [this]() {
        ShowNewMenu(mNewButton->mapToGlobal(QPoint(0, mNewButton->height())));
    });
    connect(mLocateButton, &QToolButton::clicked, this, &PluginOutlinerWidget::LocateActiveFile);
    connect(mCollapseButton, &QToolButton::clicked, this, [this]() {
        mTree->collapseAll();
        if (mTree->topLevelItemCount() > 0)
            mTree->topLevelItem(0)->setExpanded(true);
    });
    connect(mRefreshButton, &QToolButton::clicked, this, &PluginOutlinerWidget::Refresh);
    connect(mSearchEdit, &QLineEdit::textChanged, this, [this]() { ApplyFilter(); });

    connect(mTree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item, int) {
        PluginProject *project = GetFocusedPlugin();
        if (project == nullptr || item == nullptr)
            return;
        const auto kind = static_cast<NodeKind>(item->data(0, kKindRole).toInt());
        const QString vfsPath = item->data(0, kVfsPathRole).toString();
        if (kind == NodeKind::Manifest || kind == NodeKind::File || kind == NodeKind::CollapsedScriptDir) {
            if (!vfsPath.isEmpty())
                project->OpenFile(vfsPath.toStdString());
        }
    });

    connect(mTree, &QWidget::customContextMenuRequested, this, &PluginOutlinerWidget::ShowContextMenu);
}

bool PluginOutlinerWidget::eventFilter(QObject *watched, QEvent *event) {
    if (watched == mTree && event->type() == QEvent::KeyPress) {
        auto *keyEvent = static_cast<QKeyEvent*>(event);
        QTreeWidgetItem *cur = mTree->currentItem();
        if (cur != nullptr) {
            const QString vfsPath = cur->data(0, kVfsPathRole).toString();
            const auto kind = static_cast<NodeKind>(cur->data(0, kKindRole).toInt());
            if (!vfsPath.isEmpty() && (kind == NodeKind::File || kind == NodeKind::Directory)) {
                if (keyEvent->key() == Qt::Key_F2) {
                    DoRenameEntry(vfsPath.toStdString());
                    return true;
                }
                if (keyEvent->key() == Qt::Key_Delete) {
                    DoDeleteEntry(vfsPath.toStdString());
                    return true;
                }
            }
            if ((keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter) && !vfsPath.isEmpty()) {
                if (PluginProject *project = GetFocusedPlugin())
                    project->OpenFile(vfsPath.toStdString());
                return true;
            }
        }
    }
    return QDockWidget::eventFilter(watched, event);
}

PluginProject* PluginOutlinerWidget::GetFocusedPlugin() const {
    auto *sdk = dynamic_cast<Sdk*>(parent());
    if (sdk == nullptr)
        return nullptr;
    return dynamic_cast<PluginProject*>(sdk->GetFocusedProject());
}

void PluginOutlinerWidget::Refresh() {
    Populate();
}

void PluginOutlinerWidget::SaveExpandedState(std::set<QString> &out) const {
    std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem *item) {
        if (item == nullptr)
            return;
        if (item->isExpanded()) {
            QString key = item->data(0, kStateKeyRole).toString();
            if (!key.isEmpty())
                out.insert(key);
        }
        for (int i = 0; i < item->childCount(); ++i)
            walk(item->child(i));
    };
    for (int i = 0; i < mTree->topLevelItemCount(); ++i)
        walk(mTree->topLevelItem(i));
}

void PluginOutlinerWidget::RestoreExpandedState(const std::set<QString> &expanded) {
    if (expanded.empty())
        return;
    std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem *item) {
        if (item == nullptr)
            return;
        QString key = item->data(0, kStateKeyRole).toString();
        if (!key.isEmpty() && expanded.contains(key))
            item->setExpanded(true);
        for (int i = 0; i < item->childCount(); ++i)
            walk(item->child(i));
    };
    for (int i = 0; i < mTree->topLevelItemCount(); ++i)
        walk(mTree->topLevelItem(i));
}

void PluginOutlinerWidget::Populate() {
    PluginProject *project = GetFocusedPlugin();
    const bool hasPlugin = project != nullptr && !project->Fail();
    mNewButton->setEnabled(hasPlugin && project->IsWritable());
    mLocateButton->setEnabled(hasPlugin);
    mCollapseButton->setEnabled(hasPlugin);
    mRefreshButton->setEnabled(hasPlugin);
    mSearchEdit->setEnabled(hasPlugin);

    if (!hasPlugin) {
        mTree->clear();
        mStack->setCurrentWidget(mPlaceholderLabel);
        return;
    }

    std::set<QString> expanded;
    SaveExpandedState(expanded);
    const bool firstBuild = expanded.empty();

    mStack->setCurrentWidget(mTree);
    mTree->clear();

    PopulateOutline(project);

    if (firstBuild) {
        // Expand root and top-level semantic sections by default for an instant overview.
        for (int i = 0; i < mTree->topLevelItemCount(); ++i) {
            QTreeWidgetItem *root = mTree->topLevelItem(i);
            root->setExpanded(true);
            for (int j = 0; j < root->childCount(); ++j)
                root->child(j)->setExpanded(true);
        }
    } else {
        RestoreExpandedState(expanded);
    }

    ApplyFilter();
}

void PluginOutlinerWidget::PopulateOutline(PluginProject *project) {
    VirtualFileSystem *vfs = project->GetVfs();
    std::optional<PluginManifest> manifest = PluginManifest::LoadFromVfs(vfs);

    QString rootLabel = project->GetTitle();
    if (manifest && !manifest->Title.empty()) {
        rootLabel = QString::fromStdString(manifest->Title);
        if (!manifest->Identifier.empty())
            rootLabel += QString("  [%1]").arg(QString::fromStdString(manifest->Identifier));
    }

    auto *root = new QTreeWidgetItem(mTree);
    root->setText(0, rootLabel);
    root->setIcon(0, FluentIcon("puzzle_piece"));
    QFont boldFont = root->font(0);
    boldFont.setBold(true);
    root->setFont(0, boldFont);
    root->setData(0, kKindRole, static_cast<int>(NodeKind::Root));
    root->setData(0, kDirRole, "/");
    root->setData(0, kStateKeyRole, "root");

    std::set<std::string> claimedPaths;

    // 1. Manifest
    const std::string manifestPath = PluginManifest::FindManifestPath(vfs);
    claimedPaths.insert(NormPath(manifestPath));
    auto *manifestItem = new QTreeWidgetItem(root);
    manifestItem->setText(0, QFileInfo(QString::fromStdString(manifestPath)).fileName());
    manifestItem->setIcon(0, FluentIcon("settings"));
    manifestItem->setData(0, kVfsPathRole, QString::fromStdString(manifestPath));
    manifestItem->setData(0, kKindRole, static_cast<int>(NodeKind::Manifest));
    manifestItem->setData(0, kDirRole, "/");
    manifestItem->setData(0, kStateKeyRole, "manifest");
    manifestItem->setToolTip(0, "Plugin manifest (double-click to edit raw Luau)");

    auto makeSection = [&](QTreeWidgetItem *parent, const QString &label, const QIcon &icon,
                           NodeKind kind, const QString &defaultDir, const QString &stateKey) {
        auto *sec = new QTreeWidgetItem(parent);
        sec->setText(0, label);
        sec->setIcon(0, icon);
        sec->setData(0, kKindRole, static_cast<int>(kind));
        sec->setData(0, kDirRole, defaultDir);
        sec->setData(0, kStateKeyRole, stateKey);
        return sec;
    };

    auto addFileRef = [&](QTreeWidgetItem *parent, const std::string &rawPath) {
        std::string norm = NormPath(rawPath);
        claimedPaths.insert(norm);
        auto *item = new QTreeWidgetItem(parent);
        const bool exists = vfs->EntryExists(norm);
        item->setText(0, QString::fromStdString(rawPath) + (exists ? "" : " (missing)"));
        item->setIcon(0, IconForFile(norm, false));
        item->setData(0, kVfsPathRole, QString::fromStdString(norm));
        item->setData(0, kKindRole, static_cast<int>(NodeKind::File));
        item->setData(0, kDirRole, QString::fromStdString(ParentOf(norm)));
        item->setData(0, kStateKeyRole, QString::fromStdString("ref:" + norm));
        if (!exists)
            item->setForeground(0, QBrush(QColor(220, 120, 80)));
    };

    // 2. Autorun Scripts
    auto *autorunSec = makeSection(root, "Autorun Scripts", FluentIcon("play"),
                                   NodeKind::SectionAutorun, "/luau", "sec:autorun");
    if (manifest) {
        for (const std::string &script : manifest->Autorun)
            addFileRef(autorunSec, script);
    }

    // 3. Engine Scripts (shown when present or via context menu)
    const bool hasEngine = manifest &&
        (!manifest->EngineAutorunClient.empty() || !manifest->EngineAutorunServer.empty() || !manifest->EngineAutorunShared.empty());
    if (hasEngine) {
        auto *engSec = makeSection(root, "Engine Scripts", FluentIcon("window_dev_tools"),
                                   NodeKind::SectionEngine, "/engine_scripts", "sec:engine");
        auto *clientSec = makeSection(engSec, "Client", FluentIcon("person"),
                                      NodeKind::SectionEngineClient, "/engine_scripts", "sec:engine:client");
        for (const std::string &s : manifest->EngineAutorunClient)
            addFileRef(clientSec, s);

        auto *serverSec = makeSection(engSec, "Server", FluentIcon("server"),
                                      NodeKind::SectionEngineServer, "/engine_scripts", "sec:engine:server");
        for (const std::string &s : manifest->EngineAutorunServer)
            addFileRef(serverSec, s);

        auto *sharedSec = makeSection(engSec, "Shared", FluentIcon("globe"),
                                      NodeKind::SectionEngineShared, "/engine_scripts", "sec:engine:shared");
        for (const std::string &s : manifest->EngineAutorunShared)
            addFileRef(sharedSec, s);
    }

    // 4. DataModel (Rojo-shaped service & script hierarchy using Roblox Studio icons!)
    auto *dmSec = makeSection(root, "DataModel", FluentIcon("cube_multiple"),
                              NodeKind::SectionDataModel, "/datamodel", "sec:datamodel");
    if (manifest) {
        for (const PluginManifest::DataModelMount &dm : manifest->DataModels) {
            std::string dmRoot = NormPath(dm.Dir);
            claimedPaths.insert(dmRoot);
            auto *mountItem = new QTreeWidgetItem(dmSec);
            mountItem->setText(0, QString("%1 (%2)")
                .arg(QString::fromStdString(dm.Dir), QString::fromStdString(dm.Side)));
            mountItem->setIcon(0, QIcon(":/images/studio/DataModel.png"));
            mountItem->setData(0, kVfsPathRole, QString::fromStdString(dmRoot));
            mountItem->setData(0, kKindRole, static_cast<int>(NodeKind::DataModelMount));
            mountItem->setData(0, kDirRole, QString::fromStdString(dmRoot));
            mountItem->setData(0, kStateKeyRole, QString::fromStdString("dm:" + dmRoot));
            mountItem->setData(0, kDataModelRole, true);

            if (vfs->EntryExists(dmRoot))
                PopulateVfsDirectory(vfs, mountItem, dmRoot, /*dataModelMode=*/true, &claimedPaths);
            else
                mountItem->setForeground(0, QBrush(QColor(220, 120, 80)));
        }
    }

    // 5. Databases
    auto *dbSec = makeSection(root, "Databases", FluentIcon("database"),
                              NodeKind::SectionDatabases, "/databases", "sec:databases");
    if (manifest) {
        for (const PluginManifest::DeclaredDatabase &db : manifest->Databases) {
            std::string norm = NormPath(db.Url);
            claimedPaths.insert(norm);
            auto *item = new QTreeWidgetItem(dbSec);
            QString flags;
            if (db.Required) flags += "required";
            if (db.Writable) flags += (flags.isEmpty() ? "writable" : ", writable");
            QString label = QString::fromStdString(db.Url);
            if (!flags.isEmpty())
                label += QString(" (%1)").arg(flags);
            item->setText(0, label);
            item->setIcon(0, FluentIcon("database"));
            item->setData(0, kVfsPathRole, QString::fromStdString(norm));
            item->setData(0, kKindRole, static_cast<int>(NodeKind::File));
            item->setData(0, kDirRole, QString::fromStdString(ParentOf(norm)));
            item->setData(0, kStateKeyRole, QString::fromStdString("db:" + norm));
        }
    }

    // 6. Styles (shown if declared)
    if (manifest && !manifest->Styles.empty()) {
        auto *styleSec = makeSection(root, "Styles", FluentIcon("apps_list"),
                                     NodeKind::SectionStyles, "/styles", "sec:styles");
        for (const PluginManifest::StyleEntry &st : manifest->Styles) {
            if (!st.File.empty())
                addFileRef(styleSec, st.File);
        }
    }

    // Dim empty semantic sections so populated areas stand out immediately.
    const QBrush mutedBrush = mTree->palette().brush(QPalette::Disabled, QPalette::Text);
    if (autorunSec->childCount() == 0)
        autorunSec->setForeground(0, mutedBrush);
    if (dmSec->childCount() == 0)
        dmSec->setForeground(0, mutedBrush);
    if (dbSec->childCount() == 0)
        dbSec->setForeground(0, mutedBrush);

    // 7. Other Files (only shown when there are unclaimed files outside the semantic sections above)
    auto *otherSec = new QTreeWidgetItem();
    otherSec->setText(0, "Other Files");
    otherSec->setIcon(0, FluentIcon("folder"));
    otherSec->setData(0, kKindRole, static_cast<int>(NodeKind::SectionOther));
    otherSec->setData(0, kDirRole, "/");
    otherSec->setData(0, kStateKeyRole, "sec:other");

    std::function<void(QTreeWidgetItem*, const std::string&)> addUnclaimed =
        [&](QTreeWidgetItem *parentItem, const std::string &dirPath) {
            std::vector<FSEntryInfo> entries = vfs->GetEntriesInDirectory(dirPath);
            std::sort(entries.begin(), entries.end(), [](const FSEntryInfo &a, const FSEntryInfo &b) {
                if (a.Type != b.Type)
                    return a.Type == FSEntryInfo::Type::Directory;
                return LowerStr(a.Name) < LowerStr(b.Name);
            });

            for (const FSEntryInfo &e : entries) {
                if (!e.Exists)
                    continue;
                std::string norm = NormPath(e.Path);
                if (claimedPaths.contains(norm))
                    continue;
                if (e.Type == FSEntryInfo::Type::Directory) {
                    auto *dirItem = new QTreeWidgetItem();
                    dirItem->setText(0, QString::fromStdString(e.Name));
                    dirItem->setIcon(0, FluentIcon("folder"));
                    dirItem->setData(0, kVfsPathRole, QString::fromStdString(norm));
                    dirItem->setData(0, kKindRole, static_cast<int>(NodeKind::Directory));
                    dirItem->setData(0, kDirRole, QString::fromStdString(norm));
                    dirItem->setData(0, kStateKeyRole, QString::fromStdString("other:" + norm));
                    addUnclaimed(dirItem, norm);
                    if (dirItem->childCount() > 0 || vfs->GetEntriesInDirectory(norm).empty())
                        parentItem->addChild(dirItem);
                    else
                        delete dirItem;
                } else {
                    auto *fileItem = new QTreeWidgetItem(parentItem);
                    fileItem->setText(0, QString::fromStdString(e.Name));
                    fileItem->setIcon(0, IconForFile(norm, false));
                    fileItem->setData(0, kVfsPathRole, QString::fromStdString(norm));
                    fileItem->setData(0, kKindRole, static_cast<int>(NodeKind::File));
                    fileItem->setData(0, kDirRole, QString::fromStdString(ParentOf(norm)));
                    fileItem->setData(0, kStateKeyRole, QString::fromStdString("other:" + norm));
                }
            }
        };
    addUnclaimed(otherSec, "/");
    if (otherSec->childCount() > 0)
        root->addChild(otherSec);
    else
        delete otherSec;
}

void PluginOutlinerWidget::PopulateVfsDirectory(VirtualFileSystem *vfs, QTreeWidgetItem *parentItem,
                                                const std::string &dirPath, bool dataModelMode,
                                                std::set<std::string> *visitedPaths) {
    std::vector<FSEntryInfo> entries = vfs->GetEntriesInDirectory(dirPath);
    std::sort(entries.begin(), entries.end(), [](const FSEntryInfo &a, const FSEntryInfo &b) {
        if (a.Type != b.Type)
            return a.Type == FSEntryInfo::Type::Directory;
        return LowerStr(a.Name) < LowerStr(b.Name);
    });

    for (const FSEntryInfo &entry : entries) {
        if (!entry.Exists)
            continue;
        const std::string norm = NormPath(entry.Path);
        if (visitedPaths != nullptr)
            visitedPaths->insert(norm);

        if (entry.Type == FSEntryInfo::Type::Directory) {
            // In DataModel Outline mode, check if this folder has a Rojo init.* script so we can collapse it into one Script node.
            std::string initScriptPath;
            std::string initScriptName;
            if (dataModelMode) {
                static const char *kInitNames[] = {
                    "init.server.luau", "init.server.lua",
                    "init.client.luau", "init.client.lua",
                    "init.luau", "init.lua"
                };
                for (const char *candidate : kInitNames) {
                    std::string p = JoinPath(norm, candidate);
                    if (vfs->EntryExists(p)) {
                        initScriptPath = p;
                        initScriptName = candidate;
                        break;
                    }
                }
            }

            auto *dirItem = new QTreeWidgetItem(parentItem);
            dirItem->setText(0, QString::fromStdString(entry.Name));
            dirItem->setIcon(0, dataModelMode ? IconForDataModelDir(entry.Name, initScriptName) : FluentIcon("folder"));
            dirItem->setData(0, kDirRole, QString::fromStdString(norm));
            dirItem->setData(0, kStateKeyRole, QString::fromStdString((dataModelMode ? "dm:" : "fs:") + norm));
            dirItem->setData(0, kDataModelRole, dataModelMode);

            if (!initScriptPath.empty()) {
                dirItem->setData(0, kVfsPathRole, QString::fromStdString(initScriptPath));
                dirItem->setData(0, kKindRole, static_cast<int>(NodeKind::CollapsedScriptDir));
                dirItem->setToolTip(0, QString::fromStdString(initScriptPath) + " (double-click to open)");
                if (visitedPaths != nullptr)
                    visitedPaths->insert(initScriptPath);
            } else {
                dirItem->setData(0, kVfsPathRole, QString::fromStdString(norm));
                dirItem->setData(0, kKindRole, static_cast<int>(NodeKind::Directory));
            }

            // Populate children (skipping the collapsed init script itself).
            std::vector<FSEntryInfo> subEntries = vfs->GetEntriesInDirectory(norm);
            std::sort(subEntries.begin(), subEntries.end(), [](const FSEntryInfo &a, const FSEntryInfo &b) {
                if (a.Type != b.Type)
                    return a.Type == FSEntryInfo::Type::Directory;
                return LowerStr(a.Name) < LowerStr(b.Name);
            });
            for (const FSEntryInfo &sub : subEntries) {
                if (!sub.Exists)
                    continue;
                std::string subNorm = NormPath(sub.Path);
                if (!initScriptPath.empty() && subNorm == initScriptPath)
                    continue;
                if (sub.Type == FSEntryInfo::Type::Directory) {
                    // Recurse via helper by creating the directory item directly on dirItem.
                    if (visitedPaths != nullptr)
                        visitedPaths->insert(subNorm);
                    std::string subInitPath, subInitName;
                    if (dataModelMode) {
                        static const char *kInitNames[] = {
                            "init.server.luau", "init.server.lua",
                            "init.client.luau", "init.client.lua",
                            "init.luau", "init.lua"
                        };
                        for (const char *candidate : kInitNames) {
                            std::string p = JoinPath(subNorm, candidate);
                            if (vfs->EntryExists(p)) {
                                subInitPath = p;
                                subInitName = candidate;
                                break;
                            }
                        }
                    }
                    auto *subDirItem = new QTreeWidgetItem(dirItem);
                    subDirItem->setText(0, QString::fromStdString(sub.Name));
                    subDirItem->setIcon(0, dataModelMode ? IconForDataModelDir(sub.Name, subInitName) : FluentIcon("folder"));
                    subDirItem->setData(0, kDirRole, QString::fromStdString(subNorm));
                    subDirItem->setData(0, kStateKeyRole, QString::fromStdString((dataModelMode ? "dm:" : "fs:") + subNorm));
                    subDirItem->setData(0, kDataModelRole, dataModelMode);
                    if (!subInitPath.empty()) {
                        subDirItem->setData(0, kVfsPathRole, QString::fromStdString(subInitPath));
                        subDirItem->setData(0, kKindRole, static_cast<int>(NodeKind::CollapsedScriptDir));
                        subDirItem->setToolTip(0, QString::fromStdString(subInitPath));
                        if (visitedPaths != nullptr)
                            visitedPaths->insert(subInitPath);
                    } else {
                        subDirItem->setData(0, kVfsPathRole, QString::fromStdString(subNorm));
                        subDirItem->setData(0, kKindRole, static_cast<int>(NodeKind::Directory));
                    }
                    PopulateVfsDirectory(vfs, subDirItem, subNorm, dataModelMode, visitedPaths);
                    // Remove duplicate init child if PopulateVfsDirectory added it.
                    if (!subInitPath.empty()) {
                        for (int k = subDirItem->childCount() - 1; k >= 0; --k) {
                            if (subDirItem->child(k)->data(0, kVfsPathRole).toString().toStdString() == subInitPath)
                                delete subDirItem->takeChild(k);
                        }
                    }
                } else {
                    if (visitedPaths != nullptr)
                        visitedPaths->insert(subNorm);
                    auto *fileItem = new QTreeWidgetItem(dirItem);
                    QString displayName = QString::fromStdString(sub.Name);
                    if (dataModelMode) {
                        for (const char *suffix : { ".server.luau", ".server.lua", ".client.luau", ".client.lua", ".luau", ".lua" }) {
                            if (displayName.endsWith(suffix, Qt::CaseInsensitive)) {
                                displayName.chop(static_cast<qsizetype>(std::strlen(suffix)));
                                break;
                            }
                        }
                    }
                    fileItem->setText(0, displayName);
                    fileItem->setIcon(0, IconForFile(subNorm, dataModelMode));
                    fileItem->setData(0, kVfsPathRole, QString::fromStdString(subNorm));
                    fileItem->setData(0, kKindRole, static_cast<int>(NodeKind::File));
                    fileItem->setData(0, kDirRole, QString::fromStdString(ParentOf(subNorm)));
                    fileItem->setData(0, kStateKeyRole, QString::fromStdString((dataModelMode ? "dm:" : "fs:") + subNorm));
                    fileItem->setData(0, kDataModelRole, dataModelMode);
                    fileItem->setToolTip(0, QString::fromStdString(subNorm));
                }
            }
        } else {
            auto *fileItem = new QTreeWidgetItem(parentItem);
            QString displayName = QString::fromStdString(entry.Name);
            if (dataModelMode) {
                for (const char *suffix : { ".server.luau", ".server.lua", ".client.luau", ".client.lua", ".luau", ".lua" }) {
                    if (displayName.endsWith(suffix, Qt::CaseInsensitive)) {
                        displayName.chop(static_cast<qsizetype>(std::strlen(suffix)));
                        break;
                    }
                }
            }
            fileItem->setText(0, displayName);
            fileItem->setIcon(0, IconForFile(norm, dataModelMode));
            fileItem->setData(0, kVfsPathRole, QString::fromStdString(norm));
            fileItem->setData(0, kKindRole, static_cast<int>(NodeKind::File));
            fileItem->setData(0, kDirRole, QString::fromStdString(ParentOf(norm)));
            fileItem->setData(0, kStateKeyRole, QString::fromStdString((dataModelMode ? "dm:" : "fs:") + norm));
            fileItem->setData(0, kDataModelRole, dataModelMode);
            fileItem->setToolTip(0, QString::fromStdString(norm));
        }
    }
}

void PluginOutlinerWidget::ApplyFilter() {
    const QString filter = mSearchEdit->text().trimmed();
    for (int i = 0; i < mTree->topLevelItemCount(); ++i)
        FilterItemRecursive(mTree->topLevelItem(i), filter);
}

bool PluginOutlinerWidget::FilterItemRecursive(QTreeWidgetItem *item, const QString &filter) {
    if (item == nullptr)
        return false;
    if (filter.isEmpty()) {
        item->setHidden(false);
        for (int i = 0; i < item->childCount(); ++i)
            FilterItemRecursive(item->child(i), filter);
        return true;
    }

    bool anyChildVisible = false;
    for (int i = 0; i < item->childCount(); ++i) {
        if (FilterItemRecursive(item->child(i), filter))
            anyChildVisible = true;
    }

    const bool selfMatches = item->text(0).contains(filter, Qt::CaseInsensitive) ||
        item->data(0, kVfsPathRole).toString().contains(filter, Qt::CaseInsensitive);
    const bool visible = selfMatches || anyChildVisible;
    item->setHidden(!visible);
    if (anyChildVisible)
        item->setExpanded(true);
    return visible;
}

void PluginOutlinerWidget::LocateActiveFile() {
    PluginProject *project = GetFocusedPlugin();
    if (project == nullptr)
        return;
    SelectPath(project->GetActiveFilePath());
}

bool PluginOutlinerWidget::SelectPath(const QString &vfsPath) {
    if (vfsPath.isEmpty())
        return false;

    std::function<QTreeWidgetItem*(QTreeWidgetItem*)> findItem = [&](QTreeWidgetItem *item) -> QTreeWidgetItem* {
        if (item == nullptr)
            return nullptr;
        if (item->data(0, kVfsPathRole).toString() == vfsPath)
            return item;
        for (int i = 0; i < item->childCount(); ++i) {
            if (QTreeWidgetItem *found = findItem(item->child(i)))
                return found;
        }
        return nullptr;
    };

    for (int i = 0; i < mTree->topLevelItemCount(); ++i) {
        if (QTreeWidgetItem *found = findItem(mTree->topLevelItem(i))) {
            for (QTreeWidgetItem *p = found->parent(); p != nullptr; p = p->parent())
                p->setExpanded(true);
            mTree->setCurrentItem(found);
            mTree->scrollToItem(found);
            return true;
        }
    }
    return false;
}

QIcon PluginOutlinerWidget::IconForFile(const std::string &vfsPath, bool dataModelMode) const {
    const std::string lower = LowerStr(vfsPath);
    if (dataModelMode) {
        if (lower.ends_with(".server.luau") || lower.ends_with(".server.lua"))
            return QIcon(":/images/studio/Script.png");
        if (lower.ends_with(".client.luau") || lower.ends_with(".client.lua"))
            return QIcon(":/images/studio/LocalScript.png");
        if (lower.ends_with(".luau") || lower.ends_with(".lua"))
            return QIcon(":/images/studio/ModuleScript.png");
        if (lower.ends_with(".rbxm") || lower.ends_with(".rbxmx"))
            return QIcon(":/images/studio/Model.png");
    }
    if (lower.ends_with("/manifest.luau") || lower.ends_with("/manifest.lua"))
        return FluentIcon("settings");
    if (lower.ends_with(".luau") || lower.ends_with(".lua"))
        return FluentIcon("document_text");
    if (lower.ends_with(".nwdb"))
        return FluentIcon("database");
    if (lower.ends_with(".rbxm") || lower.ends_with(".rbxmx") || lower.ends_with(".rbxl") || lower.ends_with(".rbxlx"))
        return FluentIcon("cube");
    if (lower.ends_with(".png") || lower.ends_with(".jpg") || lower.ends_with(".jpeg") ||
        lower.ends_with(".gif") || lower.ends_with(".bmp") || lower.ends_with(".webp") || lower.ends_with(".svg"))
        return FluentIcon("eye");
    return FluentIcon("document");
}

QIcon PluginOutlinerWidget::IconForDataModelDir(const std::string &dirName, const std::string &initScriptName) const {
    if (!initScriptName.empty()) {
        std::string lower = LowerStr(initScriptName);
        if (lower.ends_with(".server.luau") || lower.ends_with(".server.lua"))
            return QIcon(":/images/studio/Script.png");
        if (lower.ends_with(".client.luau") || lower.ends_with(".client.lua"))
            return QIcon(":/images/studio/LocalScript.png");
        return QIcon(":/images/studio/ModuleScript.png");
    }
    QString studioIconPath = QString(":/images/studio/%1.png").arg(QString::fromStdString(dirName));
    if (QFileInfo::exists(studioIconPath))
        return QIcon(studioIconPath);
    return QIcon(":/images/studio/Folder.png");
}

void PluginOutlinerWidget::ShowNewMenu(const QPoint &globalPos) {
    PluginProject *project = GetFocusedPlugin();
    if (project == nullptr || !project->IsWritable())
        return;

    std::string targetDir = "/";
    bool inDataModel = false;
    if (QTreeWidgetItem *cur = mTree->currentItem()) {
        QString d = cur->data(0, kDirRole).toString();
        if (!d.isEmpty())
            targetDir = d.toStdString();
        inDataModel = cur->data(0, kDataModelRole).toBool();
    }

    QMenu menu(this);
    QAction *newAutorun = menu.addAction(FluentIcon("play"), "New Autorun Script...");
    connect(newAutorun, &QAction::triggered, this, &PluginOutlinerWidget::DoNewAutorunScript);

    QAction *newDmMount = menu.addAction(FluentIcon("cube_multiple"), "Add DataModel Folder...");
    connect(newDmMount, &QAction::triggered, this, &PluginOutlinerWidget::DoAddDataModelMount);

    menu.addSeparator();

    if (inDataModel) {
        QAction *srv = menu.addAction(QIcon(":/images/studio/Script.png"), "New Server Script (.server.luau)...");
        connect(srv, &QAction::triggered, this, [this, targetDir]() {
            DoNewFile(targetDir, "Script.server.luau", "-- Server script\n", "New Server Script");
        });
        QAction *cli = menu.addAction(QIcon(":/images/studio/LocalScript.png"), "New Local Script (.client.luau)...");
        connect(cli, &QAction::triggered, this, [this, targetDir]() {
            DoNewFile(targetDir, "LocalScript.client.luau", "-- Local script\n", "New Local Script");
        });
        QAction *mod = menu.addAction(QIcon(":/images/studio/ModuleScript.png"), "New Module Script (.luau)...");
        connect(mod, &QAction::triggered, this, [this, targetDir]() {
            DoNewFile(targetDir, "Module.luau", "local Module = {}\n\nreturn Module\n", "New Module Script");
        });
        menu.addSeparator();
    }

    QAction *newScript = menu.addAction(FluentIcon("document_text"), "New Luau File...");
    connect(newScript, &QAction::triggered, this, [this, targetDir]() {
        DoNewFile(targetDir, "script.luau", "", "New Luau File");
    });

    QAction *newFolder = menu.addAction(FluentIcon("folder_add"), "New Folder...");
    connect(newFolder, &QAction::triggered, this, [this, targetDir]() {
        DoNewFolder(targetDir);
    });

    menu.addSeparator();
    QAction *importFiles = menu.addAction(FluentIcon("arrow_import"), "Import File(s)...");
    connect(importFiles, &QAction::triggered, this, [this, targetDir]() { DoImportFiles(targetDir); });

    QAction *newDb = menu.addAction(FluentIcon("database"), "New Database...");
    connect(newDb, &QAction::triggered, this, &PluginOutlinerWidget::DoNewDatabase);

    QAction *importDb = menu.addAction(FluentIcon("database"), "Import Database (.nwdb)...");
    connect(importDb, &QAction::triggered, this, &PluginOutlinerWidget::DoImportDatabase);

    menu.exec(globalPos);
}

void PluginOutlinerWidget::ShowContextMenu(const QPoint &pos) {
    PluginProject *project = GetFocusedPlugin();
    if (project == nullptr)
        return;

    QTreeWidgetItem *item = mTree->itemAt(pos);
    const bool writable = project->IsWritable();
    const QPoint globalPos = mTree->viewport()->mapToGlobal(pos);

    if (item == nullptr) {
        if (writable)
            ShowNewMenu(globalPos);
        return;
    }

    const auto kind = static_cast<NodeKind>(item->data(0, kKindRole).toInt());
    const std::string vfsPath = item->data(0, kVfsPathRole).toString().toStdString();
    const std::string targetDir = item->data(0, kDirRole).toString().isEmpty()
        ? "/"
        : item->data(0, kDirRole).toString().toStdString();
    const bool inDataModel = item->data(0, kDataModelRole).toBool();

    QMenu menu(this);

    if (kind == NodeKind::File || kind == NodeKind::Manifest || kind == NodeKind::CollapsedScriptDir) {
        QAction *openAct = menu.addAction(FluentIcon("document_text"), "Open");
        connect(openAct, &QAction::triggered, this, [project, vfsPath]() { project->OpenFile(vfsPath); });
    }

    if (writable) {
        if (kind == NodeKind::SectionAutorun) {
            QAction *act = menu.addAction(FluentIcon("play"), "New Autorun Script...");
            connect(act, &QAction::triggered, this, &PluginOutlinerWidget::DoNewAutorunScript);
        } else if (kind == NodeKind::SectionEngineClient) {
            QAction *act = menu.addAction(FluentIcon("document_add"), "New Client Engine Script...");
            connect(act, &QAction::triggered, this, [this]() { DoNewEngineScript("client"); });
        } else if (kind == NodeKind::SectionEngineServer) {
            QAction *act = menu.addAction(FluentIcon("document_add"), "New Server Engine Script...");
            connect(act, &QAction::triggered, this, [this]() { DoNewEngineScript("server"); });
        } else if (kind == NodeKind::SectionEngineShared) {
            QAction *act = menu.addAction(FluentIcon("document_add"), "New Shared Engine Script...");
            connect(act, &QAction::triggered, this, [this]() { DoNewEngineScript("shared"); });
        } else if (kind == NodeKind::SectionDataModel) {
            QAction *act = menu.addAction(FluentIcon("folder_add"), "Add DataModel Folder...");
            connect(act, &QAction::triggered, this, &PluginOutlinerWidget::DoAddDataModelMount);
        } else if (kind == NodeKind::SectionDatabases) {
            QAction *newDb = menu.addAction(FluentIcon("document_add"), "New Database...");
            connect(newDb, &QAction::triggered, this, &PluginOutlinerWidget::DoNewDatabase);
            QAction *act = menu.addAction(FluentIcon("arrow_import"), "Import Database (.nwdb)...");
            connect(act, &QAction::triggered, this, &PluginOutlinerWidget::DoImportDatabase);
        } else {
            QMenu *newMenu = menu.addMenu(FluentIcon("document_add"), "New");
            if (inDataModel) {
                QAction *srv = newMenu->addAction(QIcon(":/images/studio/Script.png"), "Server Script (.server.luau)...");
                connect(srv, &QAction::triggered, this, [this, targetDir]() {
                    DoNewFile(targetDir, "Script.server.luau", "-- Server script\n", "New Server Script");
                });
                QAction *cli = newMenu->addAction(QIcon(":/images/studio/LocalScript.png"), "Local Script (.client.luau)...");
                connect(cli, &QAction::triggered, this, [this, targetDir]() {
                    DoNewFile(targetDir, "LocalScript.client.luau", "-- Local script\n", "New Local Script");
                });
                QAction *mod = newMenu->addAction(QIcon(":/images/studio/ModuleScript.png"), "Module Script (.luau)...");
                connect(mod, &QAction::triggered, this, [this, targetDir]() {
                    DoNewFile(targetDir, "Module.luau", "local Module = {}\n\nreturn Module\n", "New Module Script");
                });

                if (kind == NodeKind::DataModelMount) {
                    newMenu->addSeparator();
                    QMenu *svcMenu = newMenu->addMenu(QIcon(":/images/studio/DataModel.png"), "Add Roblox Service");
                    const QStringList services = {
                        "ServerScriptService",
                        "ReplicatedStorage",
                        "StarterPlayer/StarterPlayerScripts",
                        "StarterPlayer/StarterCharacterScripts",
                        "StarterGui",
                        "StarterPack",
                        "Workspace",
                        "ServerStorage",
                        "ReplicatedFirst"
                    };
                    for (const QString &svc : services) {
                        QString leaf = svc.section('/', -1);
                        QAction *svcAct = svcMenu->addAction(QIcon(QString(":/images/studio/%1.png").arg(leaf)), svc);
                        connect(svcAct, &QAction::triggered, this, [this, targetDir, svc]() {
                            DoAddRobloxService(targetDir, svc);
                        });
                    }
                }
                newMenu->addSeparator();
            }

            QAction *newFile = newMenu->addAction(FluentIcon("document_text"), "Luau Script...");
            connect(newFile, &QAction::triggered, this, [this, targetDir]() {
                DoNewFile(targetDir, "script.luau", "", "New Luau Script");
            });
            QAction *newFolder = newMenu->addAction(FluentIcon("folder_add"), "Folder...");
            connect(newFolder, &QAction::triggered, this, [this, targetDir]() { DoNewFolder(targetDir); });

            QAction *imp = menu.addAction(FluentIcon("arrow_import"), "Import File(s)...");
            connect(imp, &QAction::triggered, this, [this, targetDir]() { DoImportFiles(targetDir); });
        }
    }

    const bool canExportOrModify = !vfsPath.empty() && vfsPath != "/" &&
        (kind == NodeKind::File || kind == NodeKind::Directory || kind == NodeKind::CollapsedScriptDir || kind == NodeKind::DataModelMount || kind == NodeKind::Manifest);

    if (canExportOrModify) {
        menu.addSeparator();
        QAction *exportAct = menu.addAction(FluentIcon("arrow_download"), "Export...");
        connect(exportAct, &QAction::triggered, this, [this, vfsPath]() { DoExportEntry(vfsPath); });

        if (writable && kind != NodeKind::Manifest) {
            const std::string targetPath = (kind == NodeKind::CollapsedScriptDir) ? targetDir : vfsPath;
            QAction *renameAct = menu.addAction(FluentIcon("rename"), "Rename...");
            connect(renameAct, &QAction::triggered, this, [this, targetPath]() { DoRenameEntry(targetPath); });

            QAction *deleteAct = menu.addAction(FluentIcon("delete"), "Delete");
            connect(deleteAct, &QAction::triggered, this, [this, targetPath]() { DoDeleteEntry(targetPath); });
        }
    }

    if (!menu.isEmpty())
        menu.exec(globalPos);
}

void PluginOutlinerWidget::DoNewFile(const std::string &targetDir, const QString &defaultName,
                                     const std::string &initialContent, const QString &promptTitle) {
    PluginProject *project = GetFocusedPlugin();
    if (project == nullptr || !project->IsWritable())
        return;

    QString suggestedName = defaultName;
    if (std::optional<PluginManifest> manifest = PluginManifest::LoadFromVfs(project->GetVfs())) {
        const std::string target = NormPath(targetDir) + "/";
        const bool inDataModel = std::any_of(manifest->DataModels.begin(), manifest->DataModels.end(), [&](const auto &mount) {
            return target.starts_with(NormPath(mount.Dir) + "/");
        });
        if (inDataModel)
            suggestedName = QString::fromStdString(PluginManifest::ScriptNameFromIdentifier(manifest->Identifier)) + "_" + defaultName;
    }

    bool ok = false;
    QString name = QInputDialog::getText(this, promptTitle, "File name:", QLineEdit::Normal, suggestedName, &ok);
    if (!ok || name.trimmed().isEmpty())
        return;

    const std::string destPath = JoinPath(targetDir, name.trimmed().toStdString());
    VirtualFileSystem *vfs = project->GetVfs();
    if (vfs->EntryExists(destPath)) {
        QMessageBox::warning(this, promptTitle, QString("\"%1\" already exists.").arg(QString::fromStdString(destPath)));
        return;
    }

    std::vector<unsigned char> bytes(initialContent.begin(), initialContent.end());
    if (vfs->WriteFile(destPath, bytes) != VirtualFileSystem::Response::Success) {
        QMessageBox::critical(this, promptTitle, "Could not create the file.");
        return;
    }

    project->GetChangeHistory()->Record(QString("New File %1").arg(name.trimmed()),
        [vfs, destPath]() { return vfs->DeleteEntry(destPath) == VirtualFileSystem::Response::Success; },
        [vfs, destPath, bytes]() { return vfs->WriteFile(destPath, bytes) == VirtualFileSystem::Response::Success; });

    project->NotifyStructureChanged();
    project->OpenFile(destPath);
}

void PluginOutlinerWidget::DoNewFolder(const std::string &targetDir) {
    PluginProject *project = GetFocusedPlugin();
    if (project == nullptr || !project->IsWritable())
        return;

    bool ok = false;
    QString name = QInputDialog::getText(this, "New Folder", "Folder name:", QLineEdit::Normal, "NewFolder", &ok);
    if (!ok || name.trimmed().isEmpty())
        return;

    const std::string destPath = JoinPath(targetDir, name.trimmed().toStdString());
    VirtualFileSystem *vfs = project->GetVfs();
    if (vfs->EntryExists(destPath)) {
        QMessageBox::warning(this, "New Folder", QString("\"%1\" already exists.").arg(QString::fromStdString(destPath)));
        return;
    }

    if (vfs->CreateDirectories(destPath) != VirtualFileSystem::Response::Success) {
        QMessageBox::critical(this, "New Folder", "Could not create the folder.");
        return;
    }

    project->GetChangeHistory()->Record(QString("New Folder %1").arg(name.trimmed()),
        [vfs, destPath]() { return vfs->DeleteEntry(destPath) == VirtualFileSystem::Response::Success; },
        [vfs, destPath]() { return vfs->CreateDirectories(destPath) == VirtualFileSystem::Response::Success; });

    project->NotifyStructureChanged();
}

void PluginOutlinerWidget::DoNewAutorunScript() {
    PluginProject *project = GetFocusedPlugin();
    if (project == nullptr || !project->IsWritable())
        return;

    bool ok = false;
    QString rel = QInputDialog::getText(this, "New Autorun Script",
        "Script path (relative to plugin root):", QLineEdit::Normal, "luau/main.luau", &ok);
    if (!ok || rel.trimmed().isEmpty())
        return;

    std::string relPath = ArchiveDbFileSystem::NormalizePath(rel.trimmed().toStdString());
    std::string vfsPath = "/" + relPath;
    std::optional<PluginManifest> manifest = project->LoadManifestForEdit();
    if (!manifest)
        return;

    ChangeHistory::ScopedRecording recording(project->GetChangeHistory(), "Add Autorun Script");
    if (!project->GetVfs()->EntryExists(vfsPath)) {
        const std::string starter = "-- Runs when this plugin is loaded by noobWarrior\nprint(\"Plugin loaded!\")\n";
        if (!project->WriteFileRecorded(vfsPath, { starter.begin(), starter.end() }, "Add Autorun Script")) {
            QMessageBox::critical(this, "New Autorun Script", "Failed to create script file.");
            return;
        }
    }

    if (std::find(manifest->Autorun.begin(), manifest->Autorun.end(), relPath) == manifest->Autorun.end())
        manifest->Autorun.push_back(relPath);
    project->WriteManifest(*manifest, "Add Autorun Script");
    recording.Commit();
    project->OpenFile(vfsPath);
}

void PluginOutlinerWidget::DoNewEngineScript(const std::string &side) {
    PluginProject *project = GetFocusedPlugin();
    if (project == nullptr || !project->IsWritable())
        return;

    bool ok = false;
    QString defaultPath = QString("engine_scripts/%1.luau").arg(QString::fromStdString(side));
    QString rel = QInputDialog::getText(this, "New Engine Script",
        "Script path (relative to plugin root):", QLineEdit::Normal, defaultPath, &ok);
    if (!ok || rel.trimmed().isEmpty())
        return;

    std::string relPath = ArchiveDbFileSystem::NormalizePath(rel.trimmed().toStdString());
    std::string vfsPath = "/" + relPath;
    std::optional<PluginManifest> manifest = project->LoadManifestForEdit();
    if (!manifest)
        return;

    ChangeHistory::ScopedRecording recording(project->GetChangeHistory(), "Add Engine Script");
    if (!project->GetVfs()->EntryExists(vfsPath)) {
        const std::string starter = "-- Engine autorun script (" + side + ")\n";
        if (!project->WriteFileRecorded(vfsPath, { starter.begin(), starter.end() }, "Add Engine Script")) {
            QMessageBox::critical(this, "New Engine Script", "Failed to create script file.");
            return;
        }
    }

    auto &vec = (side == "client") ? manifest->EngineAutorunClient
              : (side == "shared") ? manifest->EngineAutorunShared
                                   : manifest->EngineAutorunServer;
    if (std::find(vec.begin(), vec.end(), relPath) == vec.end())
        vec.push_back(relPath);
    project->WriteManifest(*manifest, "Add Engine Script");
    recording.Commit();
    project->OpenFile(vfsPath);
}

void PluginOutlinerWidget::DoAddDataModelMount() {
    PluginProject *project = GetFocusedPlugin();
    if (project == nullptr || !project->IsWritable())
        return;

    bool ok = false;
    QString dir = QInputDialog::getText(this, "Add DataModel Folder",
        "Folder path (relative to plugin root):", QLineEdit::Normal, "datamodel", &ok);
    if (!ok || dir.trimmed().isEmpty())
        return;

    std::string relDir = ArchiveDbFileSystem::NormalizePath(dir.trimmed().toStdString());
    std::optional<PluginManifest> manifest = project->LoadManifestForEdit();
    if (!manifest)
        return;

    ChangeHistory::ScopedRecording recording(project->GetChangeHistory(), "Add DataModel Folder");
    if (!project->CreateDirectoriesRecorded("/" + relDir + "/ServerScriptService", "Add DataModel Folder")) {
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
    project->WriteManifest(*manifest, "Add DataModel Folder");
    recording.Commit();
}

void PluginOutlinerWidget::DoAddRobloxService(const std::string &mountDir, const QString &servicePath) {
    PluginProject *project = GetFocusedPlugin();
    if (project == nullptr || !project->IsWritable())
        return;

    std::string destPath = JoinPath(mountDir, servicePath.toStdString());
    if (!project->CreateDirectoriesRecorded(destPath, QString("Add %1").arg(servicePath))) {
        QMessageBox::warning(this, "Add Service", "Could not create service folder.");
        return;
    }
    project->NotifyStructureChanged();
}

void PluginOutlinerWidget::DoImportFiles(const std::string &targetDir) {
    PluginProject *project = GetFocusedPlugin();
    if (project == nullptr || !project->IsWritable())
        return;

    QStringList files = QFileDialog::getOpenFileNames(this, "Import File(s)", QString(), "All Files (*.*)");
    if (files.isEmpty())
        return;

    project->ImportLocalFiles(files, targetDir, this);
}

void PluginOutlinerWidget::DoNewDatabase() {
    PluginProject *project = GetFocusedPlugin();
    if (project == nullptr || !project->IsWritable())
        return;

    bool ok = false;
    QString name = QInputDialog::getText(this, "New Database", "File name:", QLineEdit::Normal, "database.nwdb", &ok).trimmed();
    if (!ok || name.isEmpty())
        return;
    if (!name.endsWith(".nwdb", Qt::CaseInsensitive))
        name += ".nwdb";
    const QString title = name.chopped(5);
    if (title.isEmpty() || name.contains(QRegularExpression("[\\\\/:*?\"<>|]"))) {
        QMessageBox::warning(this, "New Database", "That isn't a valid file name.");
        return;
    }

    const std::string vfsPath = JoinPath("/databases", name.toStdString());
    if (project->GetVfs()->EntryExists(vfsPath)) {
        QMessageBox::warning(this, "New Database", QString("\"%1\" already exists.").arg(QString::fromStdString(vfsPath)));
        return;
    }

    QTemporaryDir tempDir;
    const std::filesystem::path tempPath = std::filesystem::path(tempDir.path().toStdString()) / "new.nwdb";
    bool created = false;
    if (tempDir.isValid()) {
        EmuDb db(tempPath.string(), false);
        if (!db.Fail()) {
            db.SetTitle(title.toStdString());
            if (std::optional<PluginManifest> manifest = PluginManifest::LoadFromVfs(project->GetVfs());
                manifest && !manifest->Authors.empty())
                db.SetAuthor(manifest->Authors.front());
            created = db.WriteChangesToDisk() == SqlDb::Response::Success;
        }
    }
    std::ifstream in(tempPath, std::ios::binary);
    if (!created || !in.is_open()) {
        QMessageBox::critical(this, "New Database", "Could not create the database.");
        return;
    }
    const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();

    if (AddDatabase(project, vfsPath, bytes, "New Database"))
        SelectPath(QString::fromStdString(vfsPath));
}

void PluginOutlinerWidget::DoImportDatabase() {
    PluginProject *project = GetFocusedPlugin();
    if (project == nullptr || !project->IsWritable())
        return;

    QString file = QFileDialog::getOpenFileName(this, "Import Database", QString(), "noobWarrior Database (*.nwdb)");
    if (file.isEmpty())
        return;

    std::filesystem::path src(file.toStdString());
    std::ifstream in(src, std::ios::binary);
    if (!in.is_open()) {
        QMessageBox::critical(this, "Import Database", "Could not open the selected .nwdb file.");
        return;
    }
    std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::string vfsPath = "/databases/" + src.filename().string();

    if (project->GetVfs()->EntryExists(vfsPath) &&
        QMessageBox::question(this, "Import Database",
            QString("\"%1\" already exists in this plugin. Replace it?").arg(QString::fromStdString(vfsPath)),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
        return;
    AddDatabase(project, vfsPath, bytes, "Import Database");
}

bool PluginOutlinerWidget::AddDatabase(PluginProject *project, const std::string &vfsPath,
                                       const std::vector<unsigned char> &bytes, const QString &label) {
    std::optional<PluginManifest> manifest = project->LoadManifestForEdit();
    if (!manifest)
        return false;

    ChangeHistory::ScopedRecording recording(project->GetChangeHistory(), label);
    if (!project->WriteFileRecorded(vfsPath, bytes, label)) {
        QMessageBox::critical(this, label, "Failed to write database into the plugin.");
        return false;
    }

    bool found = false;
    for (const auto &db : manifest->Databases) {
        if (NormPath(db.Url) == vfsPath)
            found = true;
    }
    if (!found) {
        manifest->Databases.push_back({ vfsPath, false, false });
        project->WriteManifest(*manifest, label);
    }
    recording.Commit();
    project->NotifyStructureChanged();
    return true;
}

void PluginOutlinerWidget::DoExportEntry(const std::string &vfsPath) {
    PluginProject *project = GetFocusedPlugin();
    if (project == nullptr)
        return;

    VirtualFileSystem *vfs = project->GetVfs();
    FSEntryInfo info = vfs->GetEntryFromPath(vfsPath);
    if (!info.Exists)
        return;

    if (info.Type == FSEntryInfo::Type::Directory) {
        QString dir = QFileDialog::getExistingDirectory(this, "Export Folder To");
        if (dir.isEmpty())
            return;
        std::filesystem::path dest = std::filesystem::path(dir.toStdString()) / info.Name;
        std::error_code ec;
        std::filesystem::create_directories(dest, ec);
        StdFileSystem dstFs(dest);
        if (!PluginManifest::CopyVfsTree(vfs, &dstFs, vfsPath))
            QMessageBox::warning(this, "Export Failed", "Some files could not be exported.");
        return;
    }

    QString dest = QFileDialog::getSaveFileName(this, "Export File", QString::fromStdString(info.Name));
    if (dest.isEmpty())
        return;
    std::vector<unsigned char> data;
    if (!PluginManifest::ReadVfsFile(vfs, vfsPath, &data)) {
        QMessageBox::critical(this, "Export Failed", "Could not read file from plugin.");
        return;
    }
    std::ofstream out(dest.toStdString(), std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        QMessageBox::critical(this, "Export Failed", "Could not open destination file for writing.");
        return;
    }
    if (!data.empty())
        out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

void PluginOutlinerWidget::DoRenameEntry(const std::string &vfsPath) {
    PluginProject *project = GetFocusedPlugin();
    if (project == nullptr || !project->IsWritable())
        return;

    const std::string normOld = NormPath(vfsPath);
    if (normOld == "/")
        return;

    QString currentName = QFileInfo(QString::fromStdString(normOld)).fileName();
    bool ok = false;
    QString newName = QInputDialog::getText(this, "Rename", "New name:", QLineEdit::Normal, currentName, &ok);
    if (!ok || newName.trimmed().isEmpty() || newName.trimmed() == currentName)
        return;
    if (newName.contains('/') || newName.contains('\\')) {
        QMessageBox::warning(this, "Rename", "Name cannot contain path separators.");
        return;
    }

    const std::string normNew = JoinPath(ParentOf(normOld), newName.trimmed().toStdString());
    if (!project->RenameEntryRecorded(normOld, normNew, QString("Rename %1").arg(currentName))) {
        QMessageBox::warning(this, "Rename Failed", "Could not rename entry (target name may already exist).");
        return;
    }
    project->NotifyStructureChanged();
}

void PluginOutlinerWidget::DoDeleteEntry(const std::string &vfsPath) {
    PluginProject *project = GetFocusedPlugin();
    if (project == nullptr || !project->IsWritable())
        return;

    const std::string norm = NormPath(vfsPath);
    if (norm == "/")
        return;

    auto res = QMessageBox::warning(this, "Delete",
        QString("Are you sure you want to delete \"%1\"?").arg(QString::fromStdString(norm)),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (res != QMessageBox::Yes)
        return;

    VirtualFileSystem *vfs = project->GetVfs();
    VfsSubtreeSnapshot snap = CaptureSubtree(vfs, norm);
    if (vfs->DeleteEntry(norm) != VirtualFileSystem::Response::Success) {
        QMessageBox::warning(this, "Delete Failed", "Could not delete the selected entry.");
        return;
    }

    project->NotifyEntryDeleted(norm);
    project->GetChangeHistory()->Record(QString("Delete %1").arg(QFileInfo(QString::fromStdString(norm)).fileName()),
        [vfs, snap]() { return RestoreSubtree(vfs, snap); },
        [vfs, norm]() { return vfs->DeleteEntry(norm) == VirtualFileSystem::Response::Success; });
    project->NotifyStructureChanged();
}

void PluginOutlinerWidget::DoMoveEntry(const std::string &srcPath, const std::string &destDir) {
    PluginProject *project = GetFocusedPlugin();
    if (project == nullptr || !project->IsWritable())
        return;

    const std::string normSrc = NormPath(srcPath);
    const std::string normDestDir = NormPath(destDir);
    if (normSrc == "/" || ParentOf(normSrc) == normDestDir)
        return;

    const std::string leaf = QFileInfo(QString::fromStdString(normSrc)).fileName().toStdString();
    const std::string normDest = JoinPath(normDestDir, leaf);
    if (normSrc == normDest)
        return;

    if (!project->RenameEntryRecorded(normSrc, normDest, QString("Move %1").arg(QString::fromStdString(leaf)))) {
        QMessageBox::warning(this, "Move Failed", "Could not move entry to the target folder.");
        return;
    }
    project->NotifyStructureChanged();
}
