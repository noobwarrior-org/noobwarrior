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
// File: PluginOutlinerWidget.h
// Description: JetBrains-style dockable Project Outliner for PluginProject (semantic Outline + raw Files tree).
#pragma once

#include <QDockWidget>
#include <QLabel>
#include <QLineEdit>
#include <QStackedWidget>
#include <QToolButton>
#include <QTreeWidget>

#include <set>
#include <string>
#include <vector>

namespace NoobWarrior {
class PluginProject;
class VirtualFileSystem;

class PluginOutlinerWidget : public QDockWidget {
    Q_OBJECT
public:
    explicit PluginOutlinerWidget(QWidget *parent = nullptr);

    void Refresh();
    void LocateActiveFile();
    bool SelectPath(const QString &vfsPath);
protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
private:
    PluginProject* GetFocusedPlugin() const;
    void InitWidgets();
    void Populate();
    void PopulateOutline(PluginProject *project);
    void PopulateVfsDirectory(VirtualFileSystem *vfs, QTreeWidgetItem *parentItem,
                              const std::string &dirPath, bool dataModelMode,
                              std::set<std::string> *visitedPaths = nullptr);

    void ApplyFilter();
    bool FilterItemRecursive(QTreeWidgetItem *item, const QString &filter);

    void SaveExpandedState(std::set<QString> &out) const;
    void RestoreExpandedState(const std::set<QString> &expanded);

    void ShowContextMenu(const QPoint &pos);
    void ShowNewMenu(const QPoint &globalPos);

    void DoNewFile(const std::string &targetDir, const QString &defaultName,
                   const std::string &initialContent = "",
                   const QString &promptTitle = "New File");
    void DoNewFolder(const std::string &targetDir);
    void DoNewAutorunScript();
    void DoNewEngineScript(const std::string &side);
    void DoAddDataModelMount();
    void DoAddRobloxService(const std::string &mountDir, const QString &servicePath);
    void DoImportFiles(const std::string &targetDir);
    void DoNewDatabase();
    void DoImportDatabase();
    bool AddDatabase(PluginProject *project, const std::string &vfsPath,
                     const std::vector<unsigned char> &bytes, const QString &label);
    void DoExportEntry(const std::string &vfsPath);
    void DoRenameEntry(const std::string &vfsPath);
    void DoDeleteEntry(const std::string &vfsPath);
    void DoMoveEntry(const std::string &srcPath, const std::string &destDir);

    QIcon IconForFile(const std::string &vfsPath, bool dataModelMode) const;
    QIcon IconForDataModelDir(const std::string &dirName, const std::string &initScriptName) const;

    QWidget *mMainWidget { nullptr };
    QToolButton *mNewButton { nullptr };
    QToolButton *mLocateButton { nullptr };
    QToolButton *mCollapseButton { nullptr };
    QToolButton *mRefreshButton { nullptr };
    QLineEdit *mSearchEdit { nullptr };
    QStackedWidget *mStack { nullptr };
    QTreeWidget *mTree { nullptr };
    QLabel *mPlaceholderLabel { nullptr };
};
}
