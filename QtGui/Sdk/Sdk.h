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
// File: Sdk.h
// Started by: Hattozo
// Started on: 12/15/2024
// Description: Qt window that lets users view and edit a noobWarrior database
#pragma once
#include <NoobWarrior/EmuDb/EmuDb.h>

#include "Project/Project.h"
#include "Notification/Notification.h"
#include "WelcomeWidget.h"
#include "FileManagerWidget.h"

#include <QMainWindow>
#include <QMenu>
#include <QObject>
#include <QToolBar>
#include <QToolButton>
#include <QStatusBar>
#include <QScrollArea>

#include <optional>
#include <set>

namespace NoobWarrior {
class EmuDbProject;
class ItemBrowserWidget;
class OutputDockWidget;
class PluginOutlinerWidget;
class ProblemsDockWidget;
class ShellDockWidget;
class RobloxFilePreviewController;
class Sdk : public QMainWindow {
    Q_OBJECT
public:
    Sdk(QWidget *parent = nullptr);
    ~Sdk();

    enum class OpenDbMode {
        Auto,
        Live,
        Unmount
    };

    bool AddProject(Project* project);
    bool AddProjectFromPath(const std::filesystem::path &path);
    bool OpenProjectFromPath(const std::filesystem::path &path, OpenDbMode mode = OpenDbMode::Auto,
                             std::string *errorOut = nullptr);
    bool RemoveProject(Project* project);
    bool TryToRemoveProject(Project* project);
    
    bool SaveProject(Project* project);
    bool IsProjectOpen(Project* project);

    bool MountProjectInEmulator(EmuDbProject* project);
    void OpenHostServerForDb(EmuDbProject* project, std::optional<int64_t> placeId = std::nullopt);

    bool TryToRemoveFocusedProject();
    bool SaveFocusedProject();

    /**
     * @brief Refreshes all widgets that may have dirty data in them
     */
    void Refresh(bool refreshOverviewStats = false);
    void RefreshProblems();
    void ShowProblems();

    Project* GetFocusedProject();
    Project* GetProjectFromPath(const std::filesystem::path &path);
    ChangeHistory* FindChangeHistoryForDb(EmuDb* db);

    bool FocusProject(Project* project);

    ItemBrowserWidget *GetItemBrowser();
    PluginOutlinerWidget *GetPluginOutliner();
    RobloxFilePreviewController *GetStudioPreview();
    NotificationManager *GetNotifications();

    QAction* GetNewProjectAction();
    QAction* GetOpenProjectAction();
    QAction* GetOpenPluginFolderAction();
    QAction* GetBackupAction();

    static QStringList GetRecentProjects();
    static void SetRecentProjects(const QStringList &paths);
    static void AddRecentProject(const std::filesystem::path &path);
protected:
    void closeEvent(QCloseEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

    void DisableRequiredProjectButtons(bool val);
    void UpdateProjectActionStates(bool hasAnyProject, bool hasDbProject);
private:
    void InitMenus();
    void InitWidgets();
    void RegisterMcpTools();
    void UnregisterMcpTools();
    void UpdateMcpStatusButton();
    void ShowMcpStatusDialog();

    bool IsBackingUp(Project* project);
    void UndoFocusedProject(bool redo);
    void UpdateUndoActions();

    //////////////////// Menu Bar ////////////////////
    QMenu *mFileMenu;
    QMenu *mEditMenu;
    QMenu *mViewMenu;
    QMenu *mProjectMenu;
    QMenu *mInsertMenu;
    QMenu *mToolsMenu;
    QMenu *mPluginsMenu;
    QMenu *mHelpMenu;

    QAction* mNewProjectAction;
    QAction* mOpenProjectAction;
    QAction* mOpenPluginFolderAction { nullptr };
    
    QAction* mSaveProjectAction;
    QAction* mSaveAsProjectAction;

    QAction* mCloseProjectAction;

    QAction* mBackupAction;
    QAction* mPublishAction;

    QAction* mExitAction;

    QAction* mUndoAction;
    QAction* mRedoAction;

    QAction* mItemBrowserViewAction;
    QAction* mPluginOutlinerViewAction { nullptr };
    QAction* mFileManagerViewAction;
    QAction* mPreviewDockViewAction;
    QAction* mOutputViewAction { nullptr };
    QAction* mShellViewAction { nullptr };
    QAction* mProblemsViewAction { nullptr };

    QAction* mOpenPreviewAction;
    QAction* mSavePreviewAction;
    QAction* mClosePreviewAction;

    QAction* mExecuteSqlAction;
    QAction* mScrubDataAction;
    QAction* mPreviewFileAction;

    QAction* mAboutQtButton;
    QAction* mAboutButton;
    QAction* mInsertGameAction { nullptr };

    QAction* mPluginNewScriptAction { nullptr };
    QAction* mPluginAddDataModelAction { nullptr };
    QAction* mPluginReloadAction { nullptr };
    QAction* mPluginExportAction { nullptr };

    //////////////////// Tool Bars ////////////////////
    QToolBar *mStandardToolBar;
    QToolBar *mViewToolBar;
    QToolBar *mInsertToolBar { nullptr };
    QToolBar *mPluginToolBar { nullptr };

    //////////////////// Tabs ////////////////////
    QTabWidget *mTabWidget;

    WelcomeWidget* mWelcomeWidget;

    //////////////////// Dockable Widgets ////////////////////
    ItemBrowserWidget *mItemBrowser;
    PluginOutlinerWidget *mPluginOutliner { nullptr };
    FileManagerWidget *mFileManager;
    OutputDockWidget *mOutputDock { nullptr };
    ShellDockWidget *mShellDock { nullptr };
    ProblemsDockWidget *mProblemsDock { nullptr };
    RobloxFilePreviewController *mStudioPreview { nullptr };

    QToolButton *mMcpStatusButton { nullptr };

    std::vector<Project*> mProjects;
    std::set<Project*> mMountPromptedProjects;
    Project* mFocusedProject;

    //////////////////// Notifications ////////////////////
    NotificationManager *mNotifications;
};
}
