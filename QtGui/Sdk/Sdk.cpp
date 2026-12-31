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
// File: Sdk.cpp
// Started by: Hattozo
// Started on: 12/15/2024
// Description: Qt window that lets users view and edit noobWarrior databases and plugins
#include "Sdk.h"
#include "NoobWarrior/SqlDb/SqlDb.h"
#include "Sdk/Project/EmuDb/EmuDbProject.h"
#include "Sdk/Project/EmuDb/Widget/OverviewWidget.h"
#include "Sdk/Project/Plugin/PluginProject.h"
#include "Sdk/Project/Plugin/Widget/PluginOutlinerWidget.h"
#include "Sdk/Project/Plugin/Widget/PluginOverviewWidget.h"
#include "Sdk/GameCreator.h"
#include "Sdk/PublishWorkshopDialog.h"
#include "ServerHost/HostServerDialog.h"
#include <NoobWarrior/FileSystem/ArchiveDbFileSystem.h>
#include <NoobWarrior/Paths.h>
#include "Sdk/Item/Browser/ItemBrowserWidget.h"
#include "Sdk/Item/ItemDialog.h"
#include "Sdk/Backup/BackupDialog.h"
#include "Sdk/Backup/BackupTask.h"
#include "Sdk/Item/ItemOpenSaveDialog.h"
#include "Sdk/OutputDockWidget.h"
#include "Sdk/ProblemsDockWidget.h"
#include "Sdk/ShellDockWidget.h"
#include "Sdk/Studio/RobloxFilePreviewController.h"
#include "Sdk/Studio/RobloxFilePreviewWindow.h"
#include "Sdk/Project/Wizard/ProjectWizard.h"
#include "Application.h"
#include "Style/FluentIcon.h"
#include <NoobWarrior/EmuDb/EmuDbManager.h>
#include "Dialog/AuthTokenDialog.h"
#include "Dialog/AboutDialog.h"
#include "ExecuteSqlDialog.h"
#include "ScrubDatabaseDialog.h"

#include <NoobWarrior/NoobWarrior.h>

#include <QMenuBar>
#include <QLabel>
#include <QSize>
#include <QVBoxLayout>
#include <QTabWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>

#include <optional>
#include <QCloseEvent>
#include <QToolBar>
#include <QPushButton>
#include <QMimeData>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>

#include <format>
#include <fstream>

#define ADD_ITEMTYPE(typeName, iconStr, itemType) \
    QString typeName##_Name = QString::fromStdString(#typeName); \
    auto typeName##_InsertAction = new QAction(QIcon(iconStr), typeName##_Name, mInsertMenu); \
    typeName##_InsertAction->setObjectName("RequireProjectButton"); \
    mInsertMenu->addAction(typeName##_InsertAction); \
    connect(typeName##_InsertAction, &QAction::triggered, [this]() { \
        auto *dbProj = dynamic_cast<EmuDbProject*>(mFocusedProject); \
        if (dbProj != nullptr) { \
            ItemDialog dialog(dbProj->GetDb(), itemType, std::nullopt, this); \
            dialog.exec(); \
        } else QMessageBox::critical(this, "Cannot Insert Item", "The current project is not a valid database.", QMessageBox::Ok); \
    }); \
    mInsertItemTypeActions.push_back(typeName##_InsertAction);

using namespace NoobWarrior;

static QIcon GetIconFromItemType(ItemType type) {
    switch (type) {
    case ItemType::Asset: return FluentIcon("cube_add");
    case ItemType::Badge: return FluentIcon("ribbon_add");
    case ItemType::Bundle: return FluentIcon("box_multiple", ":/images/silk/package_add.png");
    case ItemType::DevProduct: return FluentIcon("key_multiple", ":/images/silk/key_add.png");
    case ItemType::Group: return FluentIcon("people_team");
    case ItemType::Outfit: return FluentIcon("clothes_hanger");
    case ItemType::Pass: return FluentIcon("ticket_diagonal", ":/images/silk/vcard_add.png");
    case ItemType::Set: return FluentIcon("cube_multiple");
    case ItemType::Universe: return FluentIcon("globe_add", ":/images/silk/world_add.png");
    case ItemType::User: return FluentIcon("person_add");
    default: return FluentIcon("document");
    }
};

Sdk::Sdk(QWidget *parent) : QMainWindow(parent),
    mFocusedProject(nullptr),
    mTabWidget(nullptr),
    mWelcomeWidget(nullptr),
    mItemBrowser(nullptr),
    mFileManager(nullptr),
    mNotifications(new NotificationManager(this))
{
    setWindowTitle("noobWarrior SDK");
    setAcceptDrops(true);
    // setWindowState(Qt::WindowMaximized);
    InitMenus();
    InitWidgets();

    statusBar()->setContentsMargins(0, 0, 0, 0);
    mMcpStatusButton = new QToolButton(this);
    mMcpStatusButton->setAutoRaise(true);
    mMcpStatusButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    connect(mMcpStatusButton, &QToolButton::clicked, this, [this]() { ShowMcpStatusDialog(); });
    statusBar()->addPermanentWidget(mMcpStatusButton);
    statusBar()->addPermanentWidget(new NotificationHistoryButton(mNotifications, this));

    qApp->installEventFilter(this);
    connect(qApp, &QApplication::focusChanged, this, [this]() { UpdateUndoActions(); });
    RegisterMcpTools();
    UpdateMcpStatusButton();

    auto *mcpStatusTimer = new QTimer(this);
    mcpStatusTimer->setInterval(2000);
    connect(mcpStatusTimer, &QTimer::timeout, this, [this]() { UpdateMcpStatusButton(); });
    mcpStatusTimer->start();
}

Sdk::~Sdk() {
    UnregisterMcpTools();
    // Backup tasks write into project databases from worker threads; tear them down (their
    // destructor cancels and drains the worker) before the databases they target are freed.
    for (BackupTask* task : findChildren<BackupTask*>())
        delete task;

    // RemoveProject erases from mProjects, so iterate a copy rather than the live vector.
    std::vector<Project*> projects = mProjects;
    for (Project* proj : projects) {
        bool success = RemoveProject(proj);
        if (success) {
            NOOBWARRIOR_FREE_PTR(proj)
        }
    }
}

void Sdk::closeEvent(QCloseEvent *event) {
    // Dirty previews first: destruction delivers no closeEvent to prompt through.
    if (mStudioPreview != nullptr && !mStudioPreview->ConfirmCloseAll()) {
        event->ignore();
        return;
    }
    for (RobloxFilePreviewWindow* previewWindow :
         findChildren<RobloxFilePreviewWindow*>(Qt::FindDirectChildrenOnly)) {
        if (!previewWindow->close()) {
            event->ignore();
            return;
        }
    }

    bool refusedCancelOnOneProject = false;
    // TryToRemoveProject erases from mProjects, so iterate a copy rather than the live vector.
    std::vector<Project*> projects = mProjects;
    for (Project* proj : projects) {
        if (TryToRemoveProject(proj)) {
            NOOBWARRIOR_FREE_PTR(proj)
        } else {
            refusedCancelOnOneProject = true;
            break;
        }
    }
    !refusedCancelOnOneProject ? event->accept() : event->ignore();
}

void Sdk::paintEvent(QPaintEvent *event) {
    QMainWindow::paintEvent(event);

    if (mFocusedProject != nullptr) {
        QString title = mFocusedProject->GetTitle() + (mFocusedProject->IsDirty() ? "*" : "");
        setWindowTitle(
            QString("%1 - noobWarrior SDK")
            .arg(title)
        );
        int tabIndex = mTabWidget->indexOf(mFocusedProject->mTabWidget);
        if (tabIndex != -1) {
            mTabWidget->setTabText(tabIndex, title);
        }
    } else setWindowTitle(QString("noobWarrior SDK"));
}

bool Sdk::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::ShortcutOverride) {
        if (auto *widget = qobject_cast<QWidget*>(watched); widget != nullptr && isAncestorOf(widget)) {
            bool isEditableText = false;
            if (auto *lineEdit = qobject_cast<QLineEdit*>(widget))
                isEditableText = !lineEdit->isReadOnly();
            else if (auto *plainEdit = qobject_cast<QPlainTextEdit*>(widget))
                isEditableText = !plainEdit->isReadOnly();
            else if (auto *textEdit = qobject_cast<QTextEdit*>(widget))
                isEditableText = !textEdit->isReadOnly();

            if (isEditableText) {
                auto *keyEvent = static_cast<QKeyEvent*>(event);
                if (keyEvent->matches(QKeySequence::Undo) || keyEvent->matches(QKeySequence::Redo)) {
                    event->accept();
                    return true;
                }
            }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void Sdk::dragEnterEvent(QDragEnterEvent *event) {
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    } else {
        event->ignore();
    }
}

void Sdk::dragMoveEvent(QDragMoveEvent *event) {
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    } else {
        event->ignore();
    }
}

void Sdk::dropEvent(QDropEvent *event) {
    QMainWindow::dropEvent(event);
    if (event->mimeData()->hasUrls()) {
        for (const QUrl &url : event->mimeData()->urls()) {
            const QString localPath = url.toLocalFile();
            if (localPath.isEmpty())
                continue;

            if (localPath.endsWith(".rbxl", Qt::CaseInsensitive) || localPath.endsWith(".rbxlx", Qt::CaseInsensitive)) {
                auto *dbProj = dynamic_cast<EmuDbProject*>(mFocusedProject);
                if (dbProj != nullptr) {
                    QMessageBox box(QMessageBox::Question, "Import Place File",
                        QString("How would you like to import \"%1\" into \"%2\"?")
                            .arg(QFileInfo(localPath).fileName(), dbProj->GetTitle()),
                        QMessageBox::NoButton, this);
                    QPushButton *gameBtn = box.addButton("New Game (Universe + Place)", QMessageBox::AcceptRole);
                    QPushButton *placeBtn = box.addButton("Standalone Place Asset", QMessageBox::ActionRole);
                    box.addButton(QMessageBox::Cancel);
                    box.setDefaultButton(gameBtn);
                    box.exec();

                    if (box.clickedButton() == gameBtn) {
                        AddGameDialog dialog(dbProj->GetDb(), this, localPath, this);
                        if (dialog.exec() == QDialog::Accepted)
                            Refresh(true);
                    } else if (box.clickedButton() == placeBtn) {
                        ItemDialog dialog(dbProj->GetDb(), ItemType::Asset, std::nullopt, this);
                        dialog.AddInitialDataFile(localPath);
                        if (dialog.exec() == QDialog::Accepted)
                            Refresh(true);
                    }
                } else {
                    ProjectWizard wizard(this, localPath);
                    wizard.exec();
                }
                continue;
            }

            AddProjectFromPath(std::filesystem::path(localPath.toStdString()));
        }
        event->acceptProposedAction();
    } else {
        event->ignore();
    }
}

bool Sdk::AddProject(Project* project) {
    if (project == nullptr)
        return false;

    auto it = std::find(mProjects.begin(), mProjects.end(), project);
    if (it != mProjects.end()) {
        gApp->GetCore()->Out("Sdk", "Tried adding project but it is already parented to the SDK!");
        return false;
    }

    if (project->Fail()) {
        gApp->GetCore()->Out("Sdk", "Tried adding project but it is in fail mode! Msg: \"{}\"", project->GetOpenFailMsg().toStdString());
        QMessageBox::critical(this, "Failed To Open Project", QString("The project could not be opened.\n%1").arg(project->GetOpenFailMsg()));
        return false;
    }
    project->mSdk = this;

    mProjects.push_back(project);
    mFocusedProject = project;
    connect(project->GetChangeHistory(), &ChangeHistory::Changed, this, [this]() {
        UpdateUndoActions();
        repaint();
    });

    if ((dynamic_cast<EmuDbProject*>(project) != nullptr || dynamic_cast<PluginProject*>(project) != nullptr)
        && !project->GetFilePath().empty())
        AddRecentProject(project->GetFilePath());

    mTabWidget->setCurrentIndex(mTabWidget->addTab(project->mTabWidget, project->GetIcon(), project->GetTitle()));
    project->OnShown();
    if (dynamic_cast<PluginProject*>(project) != nullptr && mPluginOutliner != nullptr) {
        mPluginOutliner->setVisible(true);
        mPluginOutliner->raise();
    }
    Refresh();
    return true;
}

bool Sdk::AddProjectFromPath(const std::filesystem::path &requestedPath) {
    const std::filesystem::path path = PluginManifest::ResolveProjectPath(requestedPath);
    if (Project* existing = GetProjectFromPath(path); existing != nullptr) {
        FocusProject(existing);
        return true;
    }

    // Plugin folder (directory containing manifest.luau or manifest.lua)
    std::error_code dirEc;
    if (std::filesystem::is_directory(path, dirEc)) {
        if (std::filesystem::exists(path / "manifest.luau", dirEc) ||
            std::filesystem::exists(path / "manifest.lua", dirEc)) {
            auto *project = new PluginProject(path.string());
            if (!AddProject(project)) {
                NOOBWARRIOR_FREE_PTR(project)
                return false;
            }
            return true;
        }
        QMessageBox::critical(this, "Cannot Open Project",
            "The selected folder does not contain a manifest.luau or manifest.lua file.", QMessageBox::Ok);
        return false;
    }

    std::ifstream file(path, std::ios::binary);
    if (file.fail())
        return false;
    std::string header(6, '\0');
    file.read(header.data(), 6);
    file.close();

    // Check if this is a SQLite ArchiveDbFileSystem plugin (.nwp / .sqlar) before treating it as an EmuDb (.nwdb).
    if (header.compare("SQLite") == 0) {
        std::string ext = path.extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ext == ".nwp" || ext == ".sqlar" || ArchiveDbFileSystem::IsArchiveDbFile(path)) {
            auto *project = new PluginProject(path.string());
            if (!AddProject(project)) {
                NOOBWARRIOR_FREE_PTR(project)
                return false;
            }
            return true;
        }

        EmuDb *shared = nullptr;
        std::optional<EmuDbProject::Remount> remount;
        EmuDbManager *manager = gApp->GetCore()->GetEmuDbManager();
        if (EmuDb *mounted = manager->GetDbFromFilePath(path)) {
            const QString name = QString::fromStdString(mounted->GetFileName());
            const bool isMaster = mounted == manager->GetMasterDatabase();
            const bool required = manager->IsLocked(mounted);
            const bool canUnmount = !isMaster && !required;

            QMessageBox box(QMessageBox::Question, "Database Is In Use",
                QString("\"%1\" is mounted, so the server is using it right now.").arg(name),
                QMessageBox::NoButton, this);
            QString info = "<p><b>Edit live</b> uses the server's own connection. Changes take effect on the "
                           "running server immediately, there's nothing to save and no undo.</p>";
            if (canUnmount) {
                info += "<p><b>Unmount and open</b> takes it away from the server while you edit, with the usual "
                        "Save step. Its items and games are unavailable until you close it here, and then it's "
                        "mounted again in the same place.</p>";
            } else {
                info += isMaster
                    ? "<p>This is the master database, which holds accounts and logins, so it can only be edited live.</p>"
                    : "<p>A plugin requires this database, so it can only be edited live.</p>";
            }
            box.setInformativeText(info);
            QPushButton *live = box.addButton("Edit Live", QMessageBox::AcceptRole);
            QPushButton *takeOver = canUnmount ? box.addButton("Unmount and Open", QMessageBox::ActionRole) : nullptr;
            box.addButton(QMessageBox::Cancel);
            box.setDefaultButton(live);
            box.exec();

            if (box.clickedButton() == live) {
                shared = mounted;
            } else if (takeOver != nullptr && box.clickedButton() == takeOver) {
                const std::vector<EmuDb*> order = manager->GetMountedDatabases();
                const auto position = std::find(order.begin(), order.end(), mounted);
                const EmuDbManager::MountInfo *mountInfo = manager->GetMountInfo(mounted);
                remount = EmuDbProject::Remount {
                    mounted->GetFilePath(),
                    static_cast<unsigned int>(position - order.begin()),
                    mountInfo != nullptr ? *mountInfo : EmuDbManager::MountInfo {},
                    mounted->IsReadOnly() ? SqlDb::OpenMode::ReadOnly : SqlDb::OpenMode::ReadWrite,
                };
                if (!manager->Unmount(mounted)) {
                    QMessageBox::warning(this, "Database Is In Use", QString("\"%1\" couldn't be unmounted.").arg(name));
                    return false;
                }
                delete mounted;
            } else {
                return false;
            }
        }
        auto *project = new EmuDbProject(path.string(), shared);
        if (remount.has_value())
            project->RemountOnClose(std::move(*remount));
        if (!AddProject(project)) {
            NOOBWARRIOR_FREE_PTR(project)
            return false;
        }
        return true;
    }

    // Zip plugin archive (.zip containing manifest.luau / manifest.lua)
    if (header.size() >= 2 && header[0] == 'P' && header[1] == 'K') {
        auto *project = new PluginProject(path.string());
        if (!project->Fail() && (project->GetVfs()->EntryExists("/manifest.luau") || project->GetVfs()->EntryExists("/manifest.lua"))) {
            if (!AddProject(project)) {
                NOOBWARRIOR_FREE_PTR(project)
                return false;
            }
            return true;
        }
        NOOBWARRIOR_FREE_PTR(project)
    }

    QMessageBox::critical(this, "Cannot Open Project", "The file could not be read as a valid project.", QMessageBox::Ok);
    return false;
}

Project* Sdk::GetProjectFromPath(const std::filesystem::path &path) {
    if (path.empty())
        return nullptr;

    for (Project* project : mProjects) {
        std::filesystem::path openPath = project->GetFilePath();
        if (openPath.empty())
            continue;
        std::error_code ec;
        if (std::filesystem::equivalent(openPath, path, ec))
            return project;
        if (ec && openPath == path)
            return project;
    }
    return nullptr;
}

bool Sdk::FocusProject(Project* project) {
    if (project == nullptr || mTabWidget == nullptr)
        return false;
    int index = mTabWidget->indexOf(project->mTabWidget);
    if (index == -1)
        return false;
    mTabWidget->setCurrentIndex(index);
    Refresh();
    return true;
}

/* Note: this function doesnt free it from memory. Call the C++ destructor on the project itself if you want that */
bool Sdk::RemoveProject(Project* project) {
    if (project == nullptr)
        return false;

    auto it = std::find(mProjects.begin(), mProjects.end(), project);
    if (it == mProjects.end()) {
        gApp->GetCore()->Out("Sdk", "Tried removing project but it isn't parented to the SDK!");
        return false;
    }

    // A backup still running against this project's database must not outlive it; deleting the
    // task cancels the run and drains its worker before we let go of the project.
    for (BackupTask* task : findChildren<BackupTask*>())
        if (task->GetProject() == project)
            delete task;

    mProjects.erase(it);
    mMountPromptedProjects.erase(project);

    project->OnHidden();
    int index = mTabWidget->indexOf(project->mTabWidget);
    if (index != -1) {
        mTabWidget->removeTab(index);
    }

    if (project == mFocusedProject)
        mFocusedProject = nullptr;

    Refresh();
    return true;
}

/* Note: this function doesnt free it from memory. Call the C++ destructor on the project itself if you want that */
bool Sdk::TryToRemoveProject(Project* project) {
    if (project == nullptr)
        return false;

    // Hosted script editors die with the project; IsDirty() knows nothing about their text.
    for (SourceEditorContainer* editor :
         project->GetTabWidget()->findChildren<SourceEditorContainer*>()) {
        if (!editor->IsDirty())
            continue;
        if (QMessageBox::question(this, nullptr,
                QString("\"%1\" hosts script editors with unapplied changes that will be lost. "
                        "Close anyway?").arg(project->GetTitle()),
                QMessageBox::Close | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Close)
            return false;
        break;
    }

    QMessageBox::StandardButton res;
    if (!project->IsDirty())
        goto close;
    else {
        res = QMessageBox::question( this, "Save Changes",
            QString("Do you want to save changes to \"%1\"?").arg(project->GetTitle()),
            QMessageBox::Cancel | QMessageBox::No | QMessageBox::Yes,
            QMessageBox::Yes);
        if (res == QMessageBox::Cancel) {
            return false;
        }
        if (res == QMessageBox::Yes)
            SaveProject(project);
close:
        RemoveProject(project);
        return true;
    }
}

bool Sdk::IsProjectOpen(Project* project) {
    return project != nullptr &&
           std::find(mProjects.begin(), mProjects.end(), project) != mProjects.end();
}

bool Sdk::SaveProject(Project* project) {
    if (project == nullptr)
        return false;

    bool success = project->Save();
    if (!success) {
        QString msg = project->GetSaveFailMsg();
        const QString title = dynamic_cast<PluginProject*>(project) != nullptr
            ? "Failed To Save Plugin"
            : "Failed To Save Database";
        QMessageBox::critical(this, title, QString("The project could not be saved to disk. %1").arg(msg));
        return false;
    }

    if (auto *dbProj = dynamic_cast<EmuDbProject*>(project);
        dbProj != nullptr && !dbProj->GetFilePath().empty() && mMountPromptedProjects.find(project) == mMountPromptedProjects.end()) {
        EmuDbManager *manager = gApp->GetCore()->GetEmuDbManager();
        if (manager->GetDbFromFilePath(dbProj->GetFilePath()) == nullptr &&
            dbProj->GetDb()->CountItems(ItemType::Universe) > 0) {
            mMountPromptedProjects.insert(project);
            mNotifications->Notify(
                "Database Saved",
                QString("\"%1\" is not mounted in the emulator yet. Mount it to play or host its games.").arg(dbProj->GetTitle()),
                {
                    {
                        "Mount in Emulator",
                        [this, dbProj]() {
                            if (IsProjectOpen(dbProj))
                                MountProjectInEmulator(dbProj);
                        }
                    }
                }
            );
        }
    }
    return success;
}

bool Sdk::MountProjectInEmulator(EmuDbProject *project) {
    if (project == nullptr || project->GetDb() == nullptr)
        return false;

    if (project->GetDb()->IsMemory() || project->GetFilePath().empty()) {
        QMessageBox::information(this, "Save First", "Save this database to disk before mounting it in the emulator.");
        return false;
    }

    if (project->IsDirty()) {
        if (!SaveProject(project))
            return false;
    }

    EmuDbManager *manager = gApp->GetCore()->GetEmuDbManager();
    if (manager->GetDbFromFilePath(project->GetFilePath()) != nullptr) {
        if (OverviewWidget *overview = project->GetOverviewWidget())
            overview->RefreshAll();
        return true;
    }

    const unsigned int priority = static_cast<unsigned int>(manager->GetMountedDatabases().size());
    SqlDb::FailReason fail = manager->Mount(project->GetFilePath(), priority);
    if (fail != SqlDb::FailReason::None) {
        QMessageBox::warning(this, "Mount Failed",
            QString("Could not mount \"%1\" in the emulator.").arg(project->GetTitle()));
        return false;
    }
    manager->SaveMountsToRegistry();
    mMountPromptedProjects.insert(project);

    if (OverviewWidget *overview = project->GetOverviewWidget())
        overview->RefreshAll();

    mNotifications->Notify("Database Mounted",
        QString("\"%1\" is now mounted in the emulator and ready to host.").arg(project->GetTitle()));
    return true;
}

void Sdk::OpenHostServerForDb(EmuDbProject *project, std::optional<int64_t> placeId) {
    if (project == nullptr || project->GetDb() == nullptr)
        return;

    if (project->GetDb()->IsMemory() || project->GetFilePath().empty()) {
        QMessageBox::information(this, "Save First", "Save this database to disk before hosting a server from it.");
        return;
    }

    if (project->IsDirty()) {
        QMessageBox::StandardButton res = QMessageBox::question(
            this, "Save Before Hosting",
            QString("\"%1\" has unsaved changes. Save them before hosting?").arg(project->GetTitle()),
            QMessageBox::Save | QMessageBox::Cancel, QMessageBox::Save);
        if (res != QMessageBox::Save || !SaveProject(project))
            return;
    }

    EmuDbManager *manager = gApp->GetCore()->GetEmuDbManager();
    if (manager->GetDbFromFilePath(project->GetFilePath()) == nullptr) {
        if (!MountProjectInEmulator(project))
            return;
    }

    auto *dialog = new HostServerDialog(nullptr);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->SelectDatabaseAndPlace(project->GetFilePath(), placeId);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

bool Sdk::TryToRemoveFocusedProject() {
    return TryToRemoveProject(mFocusedProject);
}

bool Sdk::SaveFocusedProject() {
    return SaveProject(mFocusedProject);
}

Project* Sdk::GetFocusedProject() {
    return mFocusedProject;
}

ChangeHistory* Sdk::FindChangeHistoryForDb(EmuDb* db) {
    if (db == nullptr)
        return nullptr;
    for (Project* project : mProjects) {
        if (auto *dbProj = dynamic_cast<EmuDbProject*>(project); dbProj != nullptr && dbProj->GetDb() == db)
            return project->GetChangeHistory();
    }
    return nullptr;
}

void Sdk::Refresh(bool refreshOverviewStats) {
    if (mTabWidget != nullptr) {
        QWidget* widget = mTabWidget->widget(mTabWidget->currentIndex());
        QVariant qvariant = widget->property("Project");
        Project* project = !qvariant.isNull() ? qvariant.value<Project*>() : nullptr;
        mFocusedProject = project;
        repaint();
    }

    auto *dbProj = dynamic_cast<EmuDbProject*>(mFocusedProject);
    auto *pluginProj = dynamic_cast<PluginProject*>(mFocusedProject);
    UpdateProjectActionStates(mFocusedProject != nullptr, dbProj != nullptr);
    if (dbProj != nullptr && refreshOverviewStats) {
        if (OverviewWidget *overview = dbProj->GetOverviewWidget())
            overview->RefreshAll();
    }

    if (mItemBrowser != nullptr)
        mItemBrowser->Refresh();

    if (mPluginOutliner != nullptr) {
        mPluginOutliner->Refresh();
        if (pluginProj != nullptr && mPluginOutliner->isVisible())
            mPluginOutliner->raise();
    }

    if (mFileManager != nullptr)
        mFileManager->Reload();

    RefreshProblems();
    UpdateUndoActions();
}

void Sdk::RefreshProblems() {
    if (mProblemsDock == nullptr)
        return;
    auto *plugin = dynamic_cast<PluginProject*>(mFocusedProject);
    mProblemsDock->SetProblems(plugin != nullptr ? &plugin->GetProblems() : nullptr);
}

void Sdk::ShowProblems() {
    mProblemsDock->show();
    mProblemsDock->raise();
}

ItemBrowserWidget *Sdk::GetItemBrowser() {
    return mItemBrowser;
}

PluginOutlinerWidget *Sdk::GetPluginOutliner() {
    return mPluginOutliner;
}

RobloxFilePreviewController *Sdk::GetStudioPreview() {
    return mStudioPreview;
}

NotificationManager *Sdk::GetNotifications() {
    return mNotifications;
}

QAction* Sdk::GetNewProjectAction() {
    return mNewProjectAction;
}

QAction* Sdk::GetOpenProjectAction() {
    return mOpenProjectAction;
}

QAction* Sdk::GetOpenPluginFolderAction() {
    return mOpenPluginFolderAction;
}

QAction* Sdk::GetBackupAction() {
    return mBackupAction;
}

bool Sdk::IsBackingUp(Project* project) {
    for (BackupTask* task : findChildren<BackupTask*>(Qt::FindDirectChildrenOnly))
        if (task->GetProject() == project)
            return true;
    return false;
}

void Sdk::UpdateUndoActions() {
    ChangeHistory* history = nullptr;
    if (mStudioPreview != nullptr && mStudioPreview->HasFocus()) {
        history = mStudioPreview->ActiveChangeHistory();
    } else if (mFocusedProject != nullptr && !IsBackingUp(mFocusedProject)) {
        history = mFocusedProject->GetChangeHistory();
    }
    const bool canUndo = history != nullptr && history->CanUndo();
    const bool canRedo = history != nullptr && history->CanRedo();

    mUndoAction->setEnabled(canUndo);
    mUndoAction->setText(canUndo && !history->GetUndoName().isEmpty()
        ? QString("Undo %1").arg(history->GetUndoName())
        : QString("Undo"));

    mRedoAction->setEnabled(canRedo);
    mRedoAction->setText(canRedo && !history->GetRedoName().isEmpty()
        ? QString("Redo %1").arg(history->GetRedoName())
        : QString("Redo"));
}

void Sdk::UndoFocusedProject(bool redo) {
    if (mStudioPreview != nullptr && mStudioPreview->HasFocus()) {
        if (!mStudioPreview->ApplyHistory(redo)) {
            QMessageBox::warning(this, redo ? "Redo Incomplete" : "Undo Incomplete",
                QString("Some parts of the change could not be %1.").arg(redo ? "redone" : "undone"));
        }
        UpdateUndoActions();
        return;
    }
    Project* project = mFocusedProject;
    if (project == nullptr || IsBackingUp(project))
        return;
    ChangeHistory* history = project->GetChangeHistory();
    const bool ok = redo ? history->Redo() : history->Undo();
    if (!ok) {
        QMessageBox::warning(this, redo ? "Redo Incomplete" : "Undo Incomplete",
            QString("Some parts of the change could not be %1.").arg(redo ? "redone" : "undone"));
    }
    project->OnHistoryApplied();
    Refresh();
    UpdateUndoActions();
}

QStringList Sdk::GetRecentProjects() {
    QStringList paths;
    auto recent = gApp->GetCore()->GetRegistry()->GetKeyValue<sol::table>("sdk.recent_projects");
    if (!recent.has_value())
        return paths;
    for (std::size_t index = 1; index <= recent->size(); index++) {
        sol::optional<std::string> path = recent->get<sol::optional<std::string>>(index);
        if (path.has_value() && !path->empty())
            paths << QString::fromStdString(*path);
    }
    return paths;
}

void Sdk::SetRecentProjects(const QStringList &paths) {
    Registry* registry = gApp->GetCore()->GetRegistry();

    int max = registry->GetKeyValue<int>("sdk.max_recent_projects").value_or(10);
    if (max < 0)
        max = 0;

    sol::table tbl = gApp->GetCore()->GetLuaState()->create_table();
    for (const QString &path : paths) {
        if (tbl.size() >= static_cast<std::size_t>(max))
            break;
        tbl.add(path.toStdString());
    }

    registry->SetKeyValue<sol::table>("sdk.recent_projects", tbl);
    registry->Save();
}

void Sdk::AddRecentProject(const std::filesystem::path &path) {
    if (path.empty())
        return;

    QString entry = QString::fromStdString(path.string());
    QStringList paths = GetRecentProjects();
#if defined(_WIN32)
    const Qt::CaseSensitivity sensitivity = Qt::CaseInsensitive;
#else
    const Qt::CaseSensitivity sensitivity = Qt::CaseSensitive;
#endif
    paths.removeIf([&](const QString &other) { return other.compare(entry, sensitivity) == 0; });
    paths.prepend(entry);

    SetRecentProjects(paths);
}

void Sdk::InitMenus() {
    mNewProjectAction = new QAction(FluentIcon("document_add"), "New Project");
    mOpenProjectAction = new QAction(FluentIcon("folder_open", ":/images/silk/page_white_edit.png"), "Open Project...");
    mOpenPluginFolderAction = new QAction(FluentIcon("puzzle_piece"), "Open Plugin Folder...");

    mSaveProjectAction = new QAction(FluentIcon("save"), "Save Project");
    mSaveProjectAction->setObjectName("RequireAnyProjectButton");

    mSaveAsProjectAction = new QAction(FluentIcon("save_edit"), "Save Project As...");
    mSaveAsProjectAction->setObjectName("RequireAnyProjectButton");

    mBackupAction = new QAction(FluentIcon("cloud_arrow_down"), "Backup from Roblox");
    mBackupAction->setObjectName("RequireProjectButton");

    mCloseProjectAction = new QAction(FluentIcon("document_dismiss"), "Close Current Project");
    mCloseProjectAction->setObjectName("RequireAnyProjectButton");

    mPublishAction = new QAction(FluentIcon("cloud_arrow_up"), "Publish to Workshop...");
    mPublishAction->setObjectName("RequireProjectButton");

#if !defined(__APPLE__) // disable this on mac since it creates fucky behaviors and crashes
    mExitAction = new QAction("Exit");
    mExitAction->setShortcut(QKeySequence("Alt+F4"));
    connect(mExitAction, &QAction::triggered, [this]() {
        close();
    });
#endif

    mNewProjectAction->setShortcut(QKeySequence("Ctrl+N"));
    mOpenProjectAction->setShortcut(QKeySequence("Ctrl+O"));
    mOpenPluginFolderAction->setShortcut(QKeySequence("Ctrl+Shift+O"));
    mCloseProjectAction->setShortcut(QKeySequence("Ctrl+W"));
    mSaveProjectAction->setShortcut(QKeySequence("Ctrl+S"));

    mCloseProjectAction->setObjectName("RequireAnyProjectButton");
    mSaveProjectAction->setObjectName("RequireAnyProjectButton");
    mSaveAsProjectAction->setObjectName("RequireAnyProjectButton");

    mFileMenu = menuBar()->addMenu(tr("&File"));
        mFileMenu->addAction(mNewProjectAction);
        mFileMenu->addAction(mOpenProjectAction);
        mFileMenu->addAction(mOpenPluginFolderAction);
    mFileMenu->addSeparator();
        mFileMenu->addAction(mSaveProjectAction);
        mFileMenu->addAction(mSaveAsProjectAction);
    mFileMenu->addSeparator();
        mFileMenu->addAction(mBackupAction);
        mFileMenu->addAction(mPublishAction);
    mFileMenu->addSeparator();
        mFileMenu->addAction(mCloseProjectAction);
    mFileMenu->addSeparator();
        mOpenPreviewAction = new QAction(FluentIcon("text_bullet_list_tree"), "Open Item in Explorer...");
        mOpenPreviewAction->setObjectName("RequireProjectButton");
        mSavePreviewAction = new QAction(FluentIcon("save"), "Save Preview to Database");
        mClosePreviewAction = new QAction(FluentIcon("dismiss"), "Close Preview File");
        mFileMenu->addAction(mOpenPreviewAction);
        mFileMenu->addAction(mSavePreviewAction);
        mFileMenu->addAction(mClosePreviewAction);
    mFileMenu->addSeparator();
        mFileMenu->addAction(mExitAction);

    mUndoAction = new QAction(FluentIcon("arrow_undo"), "Undo", this);
    mUndoAction->setShortcuts(QKeySequence::Undo);
    mUndoAction->setEnabled(false);
    mRedoAction = new QAction(FluentIcon("arrow_redo"), "Redo", this);
    mRedoAction->setShortcuts(QKeySequence::Redo);
    mRedoAction->setEnabled(false);
    connect(mUndoAction, &QAction::triggered, this, [this]() { UndoFocusedProject(false); });
    connect(mRedoAction, &QAction::triggered, this, [this]() { UndoFocusedProject(true); });

    mEditMenu = menuBar()->addMenu(tr("&Edit"));
    mEditMenu->addAction(mUndoAction);
    mEditMenu->addAction(mRedoAction);

    mItemBrowserViewAction = new QAction(FluentIcon("grid"), "Content Browser");
    mPluginOutlinerViewAction = new QAction(FluentIcon("puzzle_piece"), "Plugin Outliner");
    mFileManagerViewAction = new QAction(FluentIcon("folder", ":/images/silk/folder_page.png"), "File Manager");
    mPreviewDockViewAction = new QAction(FluentIcon("text_bullet_list_tree"), "Explorer && Properties");
    mOutputViewAction = new QAction(FluentIcon("document_text"), "Output");
    mShellViewAction = new QAction(FluentIcon("window_console"), "Shell");
    mProblemsViewAction = new QAction(FluentIcon("document_search"), "Problems");

    mViewMenu = menuBar()->addMenu(tr("&View"));
    mViewMenu->addAction(mItemBrowserViewAction);
    mViewMenu->addAction(mPluginOutlinerViewAction);
    mViewMenu->addAction(mFileManagerViewAction);
    mViewMenu->addAction(mOutputViewAction);
    mViewMenu->addAction(mShellViewAction);
    mViewMenu->addAction(mProblemsViewAction);
    // The Explorer/Properties docks add their own toggle actions here (InitWidgets).

    // mProjectMenu = menuBar()->addMenu(tr("&Project"));

    mInsertMenu = menuBar()->addMenu(tr("&Insert"));

    mToolsMenu = menuBar()->addMenu(tr("&Tools"));

    mExecuteSqlAction = new QAction(FluentIcon("database_lightning"), "Execute SQL");
    mExecuteSqlAction->setObjectName("RequireProjectButton");
    mToolsMenu->addAction(mExecuteSqlAction);

    mScrubDataAction = new QAction(FluentIcon("eraser"), "Scrub Sensitive Data...");
    mToolsMenu->addAction(mScrubDataAction);

    // Works without a project: it previews files straight from disk, no database involved.
    mPreviewFileAction = new QAction(FluentIcon("document_search"), "Preview Roblox File...");
    mToolsMenu->addAction(mPreviewFileAction);

    // mPluginsMenu = menuBar()->addMenu(tr("&Plugins"));

    mHelpMenu = menuBar()->addMenu(tr("&Help"));

    mAboutQtButton = new QAction(QIcon(":/images/qt_16x16.png"), "About Qt");
    mAboutQtButton->setMenuRole(QAction::AboutQtRole);
    connect(mAboutQtButton, &QAction::triggered, gApp, &QApplication::aboutQt);

    mAboutButton = new QAction(QIcon(":/images/icon16_aa.png"), "About noobWarrior");
    mAboutButton->setMenuRole(QAction::AboutRole);
    connect(mAboutButton, &QAction::triggered, []() {
        AboutDialog dialog;
        dialog.exec();
    });

    mHelpMenu->addAction(mAboutQtButton);
    mHelpMenu->addAction(mAboutButton);

    connect(mNewProjectAction, &QAction::triggered, [&]() {
        // TryToOpenFile();
        ProjectWizard wizard(this);
        wizard.exec();
    });

    connect(mOpenProjectAction, &QAction::triggered, [&]() {
        QString filePath = QFileDialog::getOpenFileName(
            this,
            "Open Project",
            QString::fromStdString((gApp->GetCore()->GetUserDataDir() / "databases").string()),
            "noobWarrior Projects (*.nwdb *.nwp *.sqlar manifest.luau manifest.lua);;Databases (*.nwdb);;"
            "Plugins (*.nwp *.sqlar manifest.luau manifest.lua);;All Files (*.*)"
        );
        if (!filePath.isEmpty()) AddProjectFromPath(std::filesystem::path(filePath.toStdString()));
    });

    connect(mOpenPluginFolderAction, &QAction::triggered, [this]() {
        QString dir = QFileDialog::getExistingDirectory(
            this,
            "Open Plugin Folder",
            QString::fromStdString((gApp->GetCore()->GetUserDataDir() / NW_PATH_PLUGINS).string())
        );
        if (!dir.isEmpty()) AddProjectFromPath(std::filesystem::path(dir.toStdString()));
    });

    connect(mCloseProjectAction, &QAction::triggered, [&]() {
        Project* focused = mFocusedProject; // save reference to pointer because removing it will set mFocusedProject to nullptr without freeing it
        if (TryToRemoveFocusedProject()) {
            NOOBWARRIOR_FREE_PTR(focused)
        }
    });

    connect(mSaveProjectAction, &QAction::triggered, [&]() {
        SaveFocusedProject();
        repaint(); // trigger a repaint, because we update the window title there.
    });

    connect(mSaveAsProjectAction, &QAction::triggered, [this]() {
        if (auto *pluginProj = dynamic_cast<PluginProject*>(mFocusedProject)) {
            QString dest = QFileDialog::getSaveFileName(this, "Save Plugin As",
                QString::fromStdString((gApp->GetCore()->GetUserDataDir() / NW_PATH_PLUGINS).string()),
                "noobWarrior Plugin Archive (*.nwp *.sqlar)");
            if (dest.isEmpty())
                return;
            if (!dest.endsWith(".nwp", Qt::CaseInsensitive) && !dest.endsWith(".sqlar", Qt::CaseInsensitive))
                dest += ".nwp";
            if (!pluginProj->SaveAs(std::filesystem::path(dest.toStdString())))
                QMessageBox::critical(this, "Failed To Save Plugin", pluginProj->GetSaveFailMsg());
        } else if (auto *dbProj = dynamic_cast<EmuDbProject*>(mFocusedProject)) {
            QString dest = QFileDialog::getSaveFileName(this, "Save Database As",
                QString::fromStdString((gApp->GetCore()->GetUserDataDir() / "databases").string()),
                "noobWarrior Database (*.nwdb)");
            if (dest.isEmpty())
                return;
            if (!dest.endsWith(".nwdb", Qt::CaseInsensitive))
                dest += ".nwdb";
            const std::filesystem::path destPath(dest.toStdString());
            if (GetProjectFromPath(destPath) != nullptr ||
                gApp->GetCore()->GetEmuDbManager()->GetDbFromFilePath(destPath) != nullptr) {
                QMessageBox::warning(this, "Save Database As", "That file is in use. Choose a different file.");
                return;
            }
            if (dbProj->IsDirty()) {
                if (QMessageBox::question(this, "Save Database As",
                        QString("\"%1\" has unsaved changes. Save them before making a copy?").arg(dbProj->GetTitle()),
                        QMessageBox::Save | QMessageBox::Cancel, QMessageBox::Save) != QMessageBox::Save
                        || !SaveProject(dbProj))
                    return;
            }
            if (dbProj->GetDb()->SaveAs(dest.toStdString()) != SqlDb::Response::Success)
                QMessageBox::critical(this, "Failed To Save Database", "Could not save a copy of this database.");
        }
    });

    connect(mPublishAction, &QAction::triggered, [this]() {
        auto *project = dynamic_cast<EmuDbProject*>(mFocusedProject);
        if (project == nullptr || project->GetFilePath().empty()) {
            QMessageBox::information(this, "Publish to Workshop", "Save this project to a file before publishing it.");
            return;
        }
        if (project->IsDirty()) {
            if (QMessageBox::question(this, "Publish to Workshop",
                    QString("\"%1\" has unsaved changes. Save them and publish?").arg(project->GetTitle()),
                    QMessageBox::Save | QMessageBox::Cancel, QMessageBox::Save) != QMessageBox::Save
                    || !SaveProject(project))
                return;
        }
        QString title = QString::fromStdString(project->GetDb()->GetTitle());
        if (title.isEmpty())
            title = project->GetTitle();
        PublishWorkshopDialog dialog(this, project->GetFilePath(), title);
        dialog.exec();
    });

    connect(mBackupAction, &QAction::triggered, [this]() {
        if (auto *live = dynamic_cast<EmuDbProject*>(mFocusedProject); live != nullptr && live->IsShared()) {
            QMessageBox::information(this, "Backup from Roblox",
                "Backups can't run on a database you're editing live. Close it and open it separately, or unmount it first.");
            return;
        }
        if (!gApp->GetCore()->GetRbxKeychain()->IsLoggedIn()) {
            QMessageBox::StandardButton res = QMessageBox::question(this,
                "Not Logged In",
                "You currently don't have a Roblox account authenticated with noobWarrior.\n\nStarting April 2nd 2025, Roblox requires an account in order to download any assets from their services. Would you like to authenticate your Roblox account with noobWarrior in order to use this feature?",
                QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes
            );
            if (res == QMessageBox::Yes) {
                AuthTokenDialog dialog(this);
                int code = dialog.exec();

                if (code == QDialog::Accepted)
                    goto launchdialog;
            }
        } else {
launchdialog:
            BackupDialog backupDialog(this);
            backupDialog.exec();
        }
    });

    connect(mScrubDataAction, &QAction::triggered, [this]() {
        std::filesystem::path initial;
        if (auto *emuDbProj = dynamic_cast<EmuDbProject*>(GetFocusedProject()); emuDbProj != nullptr && emuDbProj->GetDb() != nullptr)
            initial = emuDbProj->GetDb()->GetFilePath();
        ScrubDatabaseDialog dialog(initial, this);
        dialog.exec();
    });

    connect(mPreviewFileAction, &QAction::triggered, [this]() {
        QString path = QFileDialog::getOpenFileName(this, "Preview Roblox File", QString(),
            "Roblox files (*.rbxl *.rbxlx *.rbxm *.rbxmx);;All files (*.*)");
        if (!path.isEmpty())
            RobloxFilePreviewWindow::OpenFromFile(this, path);
    });

    connect(mExecuteSqlAction, &QAction::triggered, [this]() {
        Project* proj = GetFocusedProject();
        if (proj == nullptr) {
            QMessageBox::critical(this, "Cannot Open Dialog", "A project is not open!");
            return;
        }
        auto emuDbProj = dynamic_cast<EmuDbProject*>(proj);
        if (emuDbProj == nullptr) {
            QMessageBox::critical(this, "Cannot Open Dialog", "This project is not a database!");
            return;
        }
        ExecuteSqlDialog dialog(emuDbProj->GetDb(), this);
        dialog.exec();
        if (emuDbProj->GetDb()->IsDirty())
            emuDbProj->GetChangeHistory()->InvalidateSavedPoint();
        if (OverviewWidget *overview = emuDbProj->GetOverviewWidget(); overview != nullptr)
            overview->RefreshAll();
        Refresh();
    });
}

void Sdk::InitWidgets() {
    mTabWidget = new QTabWidget(this);
    mTabWidget->setMovable(true);
    setCentralWidget(mTabWidget);

    connect(mTabWidget, &QTabWidget::currentChanged, [this](int index) {
        Refresh();
    });

    mWelcomeWidget = new WelcomeWidget(this);
    mTabWidget->addTab(mWelcomeWidget, QIcon(":/images/icon16_aa.png"), "Welcome");

    mStandardToolBar = new QToolBar("Standard", this);
    // mFileToolBar->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);

    mStandardToolBar->addAction(mNewProjectAction);
    mStandardToolBar->addAction(mOpenProjectAction);
    mStandardToolBar->addAction(mOpenPluginFolderAction);
    mStandardToolBar->addAction(mSaveProjectAction);
    mStandardToolBar->addAction(mCloseProjectAction);
    mStandardToolBar->addSeparator();
    mStandardToolBar->addAction(mUndoAction);
    mStandardToolBar->addAction(mRedoAction);
    mStandardToolBar->addSeparator();
    mStandardToolBar->addAction(mBackupAction);

    mViewToolBar = new QToolBar("View", this);
    mViewToolBar->addAction(mItemBrowserViewAction);
    mViewToolBar->addAction(mPluginOutlinerViewAction);
    mViewToolBar->addAction(mFileManagerViewAction);
    mViewToolBar->addAction(mPreviewDockViewAction);
    mViewToolBar->addAction(mOutputViewAction);
    mViewToolBar->addAction(mShellViewAction);
    mViewToolBar->addAction(mProblemsViewAction);

    mInsertToolBar = new QToolBar("Insert", this);

    mInsertGameAction = new QAction(FluentIcon("games"), "Game (Universe + Place)...", mInsertMenu);
    mInsertGameAction->setToolTip("Create a playable Universe and Start Place together from a .rbxl file.");
    mInsertGameAction->setObjectName("RequireProjectButton");
    connect(mInsertGameAction, &QAction::triggered, [this]() {
        auto *dbProj = dynamic_cast<EmuDbProject*>(mFocusedProject);
        if (dbProj != nullptr) {
            AddGameDialog dialog(dbProj->GetDb(), this, QString(), this);
            if (dialog.exec() == QDialog::Accepted) {
                Refresh(true);
            }
        } else {
            QMessageBox::critical(this, "Cannot Add Game", "The current project is not a valid database.", QMessageBox::Ok);
        }
    });
    mInsertMenu->addAction(mInsertGameAction);
    mInsertMenu->addSeparator();
    mInsertToolBar->addAction(mInsertGameAction);
    mInsertToolBar->addSeparator();

    for (int i = 0; i < ItemTypeCount; i++) {
        ItemType itemType = static_cast<ItemType>(i);
        QString itemTypeName = QString::fromStdString(GetTableNameFromItemType(itemType));
        auto itemTypeInsertAction = new QAction(GetIconFromItemType(itemType), itemTypeName, mInsertMenu);
        itemTypeInsertAction->setObjectName("RequireProjectButton");
        mInsertMenu->addAction(itemTypeInsertAction);
        connect(itemTypeInsertAction, &QAction::triggered, [this, itemType]() {
            auto *dbProj = dynamic_cast<EmuDbProject*>(mFocusedProject);
            if (dbProj != nullptr) {
                ItemDialog dialog(dbProj->GetDb(), itemType, std::nullopt, this);
                dialog.exec();
            } else QMessageBox::critical(this, "Cannot Insert Item", "The current project is not a valid database.", QMessageBox::Ok);
        });
        mInsertToolBar->addAction(itemTypeInsertAction);
    }

    mPluginToolBar = new QToolBar("Plugin", this);
    mPluginNewScriptAction = new QAction(FluentIcon("play"), "New Autorun Script...", this);
    mPluginNewScriptAction->setToolTip("Create a new Luau autorun script and register it in manifest.luau.");
    connect(mPluginNewScriptAction, &QAction::triggered, this, [this]() {
        if (auto *pluginProj = dynamic_cast<PluginProject*>(mFocusedProject);
            pluginProj != nullptr && pluginProj->GetOverviewWidget() != nullptr) {
            pluginProj->GetOverviewWidget()->PromptAddAutorunScript();
        }
    });

    mPluginAddDataModelAction = new QAction(FluentIcon("cube_multiple"), "Add DataModel...", this);
    mPluginAddDataModelAction->setToolTip("Add a DataModel folder and register it in manifest.luau.");
    connect(mPluginAddDataModelAction, &QAction::triggered, this, [this]() {
        if (auto *pluginProj = dynamic_cast<PluginProject*>(mFocusedProject);
            pluginProj != nullptr && pluginProj->GetOverviewWidget() != nullptr) {
            pluginProj->GetOverviewWidget()->PromptAddDataModel();
        }
    });

    mPluginReloadAction = new QAction(FluentIcon("arrow_clockwise"), "Save && Reload Plugin", this);
    mPluginReloadAction->setShortcut(QKeySequence(Qt::Key_F5));
    mPluginReloadAction->setToolTip("Save pending changes and reload this plugin in the emulator (F5).");
    connect(mPluginReloadAction, &QAction::triggered, this, [this]() {
        if (auto *pluginProj = dynamic_cast<PluginProject*>(mFocusedProject);
            pluginProj != nullptr && pluginProj->GetOverviewWidget() != nullptr) {
            pluginProj->GetOverviewWidget()->ReloadInEmulator();
        }
    });

    mPluginExportAction = new QAction(FluentIcon("save_edit"), "Export as .nwp...", this);
    mPluginExportAction->setToolTip("Export this plugin as a compressed .nwp archive.");
    connect(mPluginExportAction, &QAction::triggered, this, [this]() {
        if (auto *pluginProj = dynamic_cast<PluginProject*>(mFocusedProject);
            pluginProj != nullptr && pluginProj->GetOverviewWidget() != nullptr) {
            pluginProj->GetOverviewWidget()->ExportAsArchive();
        }
    });

    mPluginToolBar->addAction(mPluginNewScriptAction);
    mPluginToolBar->addAction(mPluginAddDataModelAction);
    mPluginToolBar->addSeparator();
    mPluginToolBar->addAction(mPluginReloadAction);
    mPluginToolBar->addAction(mPluginExportAction);

    DisableRequiredProjectButtons(true);

    addToolBar(Qt::ToolBarArea::TopToolBarArea, mStandardToolBar);
    // addToolBarBreak();
    addToolBar(Qt::ToolBarArea::TopToolBarArea, mViewToolBar);
    addToolBar(Qt::ToolBarArea::TopToolBarArea, mInsertToolBar);
    addToolBar(Qt::ToolBarArea::TopToolBarArea, mPluginToolBar);
    mPluginToolBar->setVisible(false);

    mItemBrowser = new ItemBrowserWidget(this);
    mItemBrowser->setAllowedAreas(Qt::AllDockWidgetAreas);
    addDockWidget(Qt::LeftDockWidgetArea, mItemBrowser);

    mPluginOutliner = new PluginOutlinerWidget(this);
    mPluginOutliner->setAllowedAreas(Qt::AllDockWidgetAreas);
    addDockWidget(Qt::LeftDockWidgetArea, mPluginOutliner);
    tabifyDockWidget(mItemBrowser, mPluginOutliner);
    mItemBrowser->raise();

    mFileManager = new FileManagerWidget(this);
    mFileManager->setAllowedAreas(Qt::AllDockWidgetAreas);
    addDockWidget(Qt::LeftDockWidgetArea, mFileManager);

    mOutputDock = new OutputDockWidget(this);
    addDockWidget(Qt::BottomDockWidgetArea, mOutputDock);

    mShellDock = new ShellDockWidget(this);
    addDockWidget(Qt::BottomDockWidgetArea, mShellDock);
    tabifyDockWidget(mOutputDock, mShellDock);

    mProblemsDock = new ProblemsDockWidget(this);
    addDockWidget(Qt::BottomDockWidgetArea, mProblemsDock);
    tabifyDockWidget(mShellDock, mProblemsDock);
    connect(mProblemsDock, &ProblemsDockWidget::problemActivated, this, [this](const QString &file, int line) {
        if (auto *plugin = dynamic_cast<PluginProject*>(mFocusedProject))
            plugin->OpenFileAt(file.toStdString(), line);
    });
    mOutputDock->raise();

    // The docked Studio panels; files are driven by the File-menu preview actions.
    mStudioPreview = new RobloxFilePreviewController(this);
    mViewMenu->addAction(mStudioPreview->GetExplorerDock()->toggleViewAction());
    mViewMenu->addAction(mStudioPreview->GetPropertiesDock()->toggleViewAction());
    auto updatePreviewActions = [this]() {
        mSavePreviewAction->setEnabled(mStudioPreview->CanSaveAny());
        mClosePreviewAction->setEnabled(mStudioPreview->HasFiles());
        UpdateUndoActions();
    };
    connect(mStudioPreview, &RobloxFilePreviewController::FileStateChanged, this, updatePreviewActions);
    updatePreviewActions();
    connect(mSavePreviewAction, &QAction::triggered, this,
            [this]() { mStudioPreview->SaveActiveFile(); });
    connect(mClosePreviewAction, &QAction::triggered, this,
            [this]() { mStudioPreview->CloseActiveFile(); });
    connect(mOpenPreviewAction, &QAction::triggered, this,
            [this]() { mStudioPreview->OpenFromDatabasePrompt(); });

    // The View toolbar/menu entries toggle each dock widget's visibility (and raise it when shown).
    connect(mItemBrowserViewAction, &QAction::triggered, this, [this]() {
        bool show = !mItemBrowser->isVisible();
        mItemBrowser->setVisible(show);
        if (show) mItemBrowser->raise();
    });
    connect(mPluginOutlinerViewAction, &QAction::triggered, this, [this]() {
        if (mPluginOutliner == nullptr)
            return;
        bool show = !mPluginOutliner->isVisible() || mPluginOutliner->visibleRegion().isEmpty();
        mPluginOutliner->setVisible(show);
        if (show) mPluginOutliner->raise();
    });
    connect(mFileManagerViewAction, &QAction::triggered, this, [this]() {
        bool show = !mFileManager->isVisible();
        mFileManager->setVisible(show);
        if (show) mFileManager->raise();
    });
    connect(mPreviewDockViewAction, &QAction::triggered, this, [this]() {
        if (mStudioPreview != nullptr)
            mStudioPreview->EnsureVisible();
    });
    connect(mOutputViewAction, &QAction::triggered, this, [this]() {
        if (mOutputDock == nullptr)
            return;
        bool show = !mOutputDock->isVisible() || mOutputDock->visibleRegion().isEmpty();
        mOutputDock->setVisible(show);
        if (show) mOutputDock->raise();
    });
    connect(mProblemsViewAction, &QAction::triggered, this, [this]() {
        if (mProblemsDock->isVisible() && !mProblemsDock->visibleRegion().isEmpty())
            mProblemsDock->hide();
        else
            ShowProblems();
    });
    connect(mShellViewAction, &QAction::triggered, this, [this]() {
        if (mShellDock == nullptr)
            return;
        bool show = !mShellDock->isVisible() || mShellDock->visibleRegion().isEmpty();
        mShellDock->setVisible(show);
        if (show) {
            mShellDock->raise();
            if (QWidget *w = mShellDock->widget())
                w->setFocus();
        }
    });
}

void Sdk::DisableRequiredProjectButtons(bool val) {
    UpdateProjectActionStates(!val, !val);
}

void Sdk::UpdateProjectActionStates(bool hasAnyProject, bool hasDbProject) {
    for (auto button : findChildren<QAction*>("RequireProjectButton"))
        button->setEnabled(hasDbProject);
    for (auto button : menuBar()->findChildren<QAction*>("RequireProjectButton"))
        button->setEnabled(hasDbProject);

    for (auto button : findChildren<QAction*>("RequireAnyProjectButton"))
        button->setEnabled(hasAnyProject);
    for (auto button : menuBar()->findChildren<QAction*>("RequireAnyProjectButton"))
        button->setEnabled(hasAnyProject);

    for (auto button : mFileMenu->actions()) {
        if (button->objectName() == "RequireProjectButton")
            button->setEnabled(hasDbProject);
        else if (button->objectName() == "RequireAnyProjectButton")
            button->setEnabled(hasAnyProject);
    }

    auto *pluginProj = dynamic_cast<PluginProject*>(mFocusedProject);
    const bool hasPluginProject = pluginProj != nullptr;
    if (mInsertToolBar != nullptr)
        mInsertToolBar->setVisible(!hasPluginProject);
    if (mPluginToolBar != nullptr) {
        mPluginToolBar->setVisible(hasPluginProject);
        const bool writable = hasPluginProject && pluginProj->IsWritable();
        const bool hasPath = hasPluginProject && !pluginProj->GetFilePath().empty();
        if (mPluginNewScriptAction != nullptr) mPluginNewScriptAction->setEnabled(writable);
        if (mPluginAddDataModelAction != nullptr) mPluginAddDataModelAction->setEnabled(writable);
        if (mPluginReloadAction != nullptr) mPluginReloadAction->setEnabled(hasPluginProject && hasPath);
        if (mPluginExportAction != nullptr) mPluginExportAction->setEnabled(hasPluginProject);
    }
}