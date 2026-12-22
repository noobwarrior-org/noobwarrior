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
// File: PluginProject.h
// Started by: Hattozo
// Started on: 2/2/2026
// Description: SDK project representing a noobWarrior plugin (.nwp/.sqlar archive, folder, or zip).
#pragma once
#include "../Project.h"
#include "PluginManifest.h"
#include <NoobWarrior/FileSystem/ArchiveDbFileSystem.h>
#include <NoobWarrior/FileSystem/VirtualFileSystem.h>
#include <NoobWarrior/PluginManifestCheck.h>

#include <QMap>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace NoobWarrior {
class PluginOverviewWidget;
class SourceEditorContainer;

class PluginProject : public Project {
public:
    PluginProject(const std::string &path = ":memory:", bool createNewArchive = false);
    ~PluginProject();

    bool Fail() override;
    QString GetFailMsg() override;
    QString GetOpenFailMsg() override;
    QString GetSaveFailMsg() override;

    QString GetTitle() override;
    QIcon GetIcon() override;
    bool IsDirty() override;

    std::filesystem::path GetFilePath() override;

    bool Save() override;
    bool SaveAs(const std::filesystem::path &destPath);
    void OnHistoryApplied() override;

    VirtualFileSystem* GetVfs() const { return mVfs; }
    ArchiveDbFileSystem* GetArchiveFs() const { return mArchiveFs; }
    bool IsArchiveBacked() const { return mArchiveFs != nullptr; }
    bool IsDirectoryBacked() const;
    bool IsWritable() const { return mVfs != nullptr && mVfs->IsWritable(); }

    PluginOverviewWidget* GetOverviewWidget() const { return mOverviewWidget; }
    Sdk* GetSdk() const { return mSdk; }

    // Opens a file from the plugin's VFS into a tab (code editor, image preview, or Roblox Explorer).
    void OpenFile(const std::string &vfsPath);
    void OpenFileAt(const std::string &vfsPath, int line);
    const std::vector<PluginProblem> &GetProblems();
    // Treats the files as they are now as already loaded, so the watcher doesn't reload them again.
    void MarkFilesSeen();
    // Reloads any open editor tab for `vfsPath` from the VFS (e.g. after Overview edits manifest.luau or Undo).
    void ReloadOpenFile(const std::string &vfsPath);
    void NotifyEntryRenamed(const std::string &oldPath, const std::string &newPath);
    void NotifyEntryDeleted(const std::string &path);

    // Flushes all modified open text editor tabs into mVfs (without committing the .nwp transaction).
    bool FlushOpenEditors();

    // Returns the normalized VFS path ("/foo/bar.luau") of the currently active file tab, or empty if on Overview.
    QString GetActiveFilePath() const;

    // Writes a new PluginManifest to manifest.luau (or manifest.lua) with undo recording and UI sync.
    bool WriteManifest(const PluginManifest &manifest, const QString &undoLabel = "Edit Manifest");

    std::optional<PluginManifest> LoadManifestForEdit();

    bool WriteFileRecorded(const std::string &path, const std::vector<unsigned char> &data, const QString &undoLabel);
    bool CreateDirectoriesRecorded(const std::string &path, const QString &undoLabel);
    bool DeleteFileRecorded(const std::string &path, const QString &undoLabel);
    bool RenameEntryRecorded(const std::string &oldPath, const std::string &newPath, const QString &undoLabel);
    void ImportLocalFiles(const QStringList &files, const std::string &targetDir, QWidget *dialogParent);

    // Refreshes the Overview widget and tells the SDK to refresh the Outliner and title bar.
    void NotifyStructureChanged();

    void OnShown() override;
    void OnHidden() override;
protected:
    static std::string NormalizeVfsPath(const std::string &path);
    bool WriteArchiveCopy(const std::filesystem::path &destPath);

    bool OpenTextTab(const std::string &normPath);
    bool OpenImageTab(const std::string &normPath);
    bool OpenRobloxFile(const std::string &normPath);
    bool OpenDatabase(const std::string &normPath);
    void SetEditorContents(SourceEditorContainer *container, const std::vector<unsigned char> &data);
    bool SaveModel(const std::string &path, const std::vector<unsigned char> &bytes);
    std::size_t HashFiles() const;
    void CheckForChangedFiles();

    std::filesystem::path mFilePath;
    VirtualFileSystem* mVfs { nullptr };
    ArchiveDbFileSystem* mArchiveFs { nullptr };
    PluginOverviewWidget* mOverviewWidget { nullptr };

    QMap<QString, QPointer<QWidget>> mOpenTabs;
    std::vector<std::weak_ptr<std::string>> mOpenModelPaths;
    QString mFailMsg;
    QString mSaveFailMsg;

    std::vector<PluginProblem> mProblems;
    bool mProblemsStale { true };
    QTimer mWatchTimer;
    std::size_t mSeenFiles { 0 };
    std::size_t mLatestFiles { 0 };
};
}
