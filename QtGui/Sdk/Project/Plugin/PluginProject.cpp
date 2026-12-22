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
// File: PluginProject.cpp
// Started by: Hattozo
// Started on: 2/2/2026
// Description: SDK project representing a noobWarrior plugin (.nwp/.sqlar archive, folder, or zip).
#include "PluginProject.h"
#include "Widget/PluginOverviewWidget.h"
#include "../../../Style/FluentIcon.h"
#include "Application.h"
#include "Sdk/Sdk.h"
#include "Sdk/Studio/SourceEditorContainer.h"
#include "Sdk/Studio/RobloxFilePreviewController.h"

#include <NoobWarrior/FileSystem/StdFileSystem.h>
#include <NoobWarrior/FileSystem/VirtualFileSystem.h>
#include <NoobWarrior/Lua/LuaState.h>
#include <NoobWarrior/NoobWarrior.h>

#include <QApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QStringDecoder>
#include <QTabBar>
#include <QTextBlock>
#include <QVBoxLayout>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>

using namespace NoobWarrior;

namespace {
std::string LowerExt(const std::string &path) {
    std::string ext = std::filesystem::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

bool IsImageExt(const std::string &ext) {
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".gif" || ext == ".webp" || ext == ".svg";
}

bool IsRobloxFileExt(const std::string &ext) {
    return ext == ".rbxm" || ext == ".rbxmx" || ext == ".rbxl" || ext == ".rbxlx";
}

bool IsLuaExt(const std::string &ext) {
    return ext == ".luau" || ext == ".lua";
}

bool LooksBinary(const std::vector<unsigned char> &data) {
    const size_t checkLen = std::min<size_t>(data.size(), 4096);
    for (size_t i = 0; i < checkLen; ++i) {
        if (data[i] == 0)
            return true;
    }
    return false;
}

std::vector<unsigned char> EncodeLikeOriginal(const QString &text, const std::vector<unsigned char> &original) {
    std::size_t crlf = 0;
    std::size_t lines = 0;
    for (std::size_t i = 0; i < original.size(); ++i) {
        if (original[i] != '\n')
            continue;
        ++lines;
        if (i > 0 && original[i - 1] == '\r')
            ++crlf;
    }

    QByteArray utf8 = text.toUtf8();
    if (crlf * 2 > lines)
        utf8.replace("\n", "\r\n");
    if (original.size() >= 3 && original[0] == 0xEF && original[1] == 0xBB && original[2] == 0xBF)
        utf8.prepend("\xEF\xBB\xBF");
    return { utf8.begin(), utf8.end() };
}
}

std::string PluginProject::NormalizeVfsPath(const std::string &path) {
    std::string norm = ArchiveDbFileSystem::NormalizePath(path);
    return norm.empty() ? "/" : "/" + norm;
}

PluginProject::PluginProject(const std::string &path, bool createNewArchive) : Project() {
    if (!path.empty() && path != ":memory:")
        mFilePath = std::filesystem::path(path);

    const std::string ext = LowerExt(path);
    const bool isArchivePath = path.empty() || path == ":memory:" || createNewArchive ||
        ext == ".nwp" || ext == ".sqlar" ||
        (!mFilePath.empty() && ArchiveDbFileSystem::IsArchiveDbFile(mFilePath));

    if (isArchivePath) {
        // Explicit Ctrl+S save workflow: open ArchiveDbFileSystem with autocommit=false, matching EmuDbProject.
        mArchiveFs = new ArchiveDbFileSystem(path, SqlDb::OpenMode::ReadWrite, /*autocommit=*/false);
        mVfs = mArchiveFs;
        if (mArchiveFs->Fail()) {
            mFailMsg = "The plugin archive (.nwp) could not be opened as an ArchiveDbFileSystem.";
        }
    } else if (!mFilePath.empty() && std::filesystem::is_directory(mFilePath)) {
        mVfs = new StdFileSystem(mFilePath);
        if (mVfs->Fail()) {
            mFailMsg = "The plugin directory could not be opened.";
        }
    } else {
        VirtualFileSystem::Response res = VirtualFileSystem::New(&mVfs, mFilePath);
        if (res != VirtualFileSystem::Response::Success || mVfs == nullptr) {
            mVfs = nullptr;
            mFailMsg = "The plugin's virtual file system failed to initialize.";
        } else if (auto *archive = dynamic_cast<ArchiveDbFileSystem*>(mVfs)) {
            mArchiveFs = archive;
        }
    }

    if (Fail())
        return;

    mTabWidget->setTabsClosable(true);
    mTabWidget->setMovable(true);

    auto *overviewScrollArea = new QScrollArea();
    overviewScrollArea->setFrameShape(QFrame::NoFrame);
    overviewScrollArea->setFocusPolicy(Qt::NoFocus);
    mOverviewWidget = new PluginOverviewWidget(this);
    overviewScrollArea->setWidget(mOverviewWidget);
    overviewScrollArea->setWidgetResizable(true);

    const int overviewIndex = mTabWidget->addTab(overviewScrollArea, "Overview");
    // Overview stays pinned as tab 0 (no close button).
    mTabWidget->tabBar()->setTabButton(overviewIndex, QTabBar::LeftSide, nullptr);
    mTabWidget->tabBar()->setTabButton(overviewIndex, QTabBar::RightSide, nullptr);
    mTabWidget->setCurrentIndex(overviewIndex);

    QObject::disconnect(mTabWidget, &QTabWidget::tabCloseRequested, nullptr, nullptr);
    QObject::connect(mTabWidget, &QTabWidget::tabCloseRequested, mTabWidget, [this, overviewScrollArea](int index) {
        QPointer<QWidget> page = mTabWidget->widget(index);
        if (page.isNull() || page == overviewScrollArea || !page->close())
            return;
        if (!page.isNull()) {
            const QString vfsPath = page->property("PluginVfsPath").toString();
            if (!vfsPath.isEmpty())
                mOpenTabs.remove(vfsPath);
            const int current = mTabWidget->indexOf(page);
            if (current >= 0)
                mTabWidget->removeTab(current);
            page->deleteLater();
        }
        if (mSdk != nullptr)
            mSdk->repaint();
    });

    if (IsDirectoryBacked()) {
        MarkFilesSeen();
        mWatchTimer.setSingleShot(true);
        QObject::connect(&mWatchTimer, &QTimer::timeout, mTabWidget, [this]() { CheckForChangedFiles(); });
        mWatchTimer.start(1000);
    }
}

PluginProject::~PluginProject() {
    mWatchTimer.stop();
    if (mVfs != nullptr) {
        VirtualFileSystem::Free(mVfs);
        mVfs = nullptr;
        mArchiveFs = nullptr;
    }
}

bool PluginProject::Fail() {
    return mVfs == nullptr || mVfs->Fail();
}

QString PluginProject::GetFailMsg() {
    return mFailMsg.isEmpty() ? "The plugin's virtual file system failed to initialize." : mFailMsg;
}

QString PluginProject::GetOpenFailMsg() {
    return GetFailMsg();
}

QString PluginProject::GetSaveFailMsg() {
    return mSaveFailMsg.isEmpty() ? "The plugin archive could not be saved to disk." : mSaveFailMsg;
}

QString PluginProject::GetTitle() {
    if (!mFilePath.empty()) {
        std::string name = mFilePath.filename().string();
        if (name.empty())
            name = mFilePath.parent_path().filename().string();
        if (!name.empty())
            return QString::fromStdString(name);
    }
    if (mVfs != nullptr) {
        if (auto manifest = PluginManifest::LoadFromVfs(mVfs); manifest && !manifest->Title.empty())
            return QString::fromStdString(manifest->Title);
    }
    return "Unsaved Plugin";
}

QIcon PluginProject::GetIcon() {
    return FluentIcon("puzzle_piece");
}

bool PluginProject::IsDirectoryBacked() const {
    return dynamic_cast<StdFileSystem*>(mVfs) != nullptr;
}

bool PluginProject::IsDirty() {
    if (mArchiveFs != nullptr && mArchiveFs->IsDirty())
        return true;
    for (auto it = mOpenTabs.begin(); it != mOpenTabs.end(); ++it) {
        if (auto *editor = qobject_cast<SourceEditorContainer*>(it.value())) {
            if (editor->IsDirty())
                return true;
        }
    }
    return false;
}

std::filesystem::path PluginProject::GetFilePath() {
    return mFilePath;
}

bool PluginProject::FlushOpenEditors() {
    if (mOverviewWidget != nullptr && !mOverviewWidget->CommitManifestEdits())
        return false;
    for (auto it = mOpenTabs.begin(); it != mOpenTabs.end(); ++it) {
        if (auto *editor = qobject_cast<SourceEditorContainer*>(it.value())) {
            if (editor->IsDirty() && editor->OnApply) {
                if (!editor->OnApply())
                    return false;
            }
        }
    }
    return true;
}

bool PluginProject::Save() {
    if (Fail()) {
        mSaveFailMsg = "The plugin is not open.";
        return false;
    }
    if (!IsWritable()) {
        mSaveFailMsg = "This plugin format is read-only. Use Export as .nwp... from Overview to save an editable copy.";
        return false;
    }

    if (!FlushOpenEditors()) {
        mSaveFailMsg = "One or more open files could not be written.";
        return false;
    }

    const bool archiveChanged = mArchiveFs != nullptr && mArchiveFs->IsDirty();
    if (mArchiveFs != nullptr) {
        SqlDb::Response res = mArchiveFs->WriteChangesToDisk();
        if (res != SqlDb::Response::Success && res != SqlDb::Response::DidNothing) {
            mSaveFailMsg = "Failed to commit changes to the .nwp SQLite archive.";
            return false;
        }
    }

    mChangeHistory.MarkSaved();
    if (mOverviewWidget != nullptr) {
        mOverviewWidget->Refresh();
        if (archiveChanged)
            mOverviewWidget->ReloadAfterChange();
    }
    if (mSdk != nullptr)
        mSdk->repaint();
    return true;
}

bool PluginProject::SaveAs(const std::filesystem::path &destPath) {
    if (Fail() || destPath.empty())
        return false;

    std::error_code ec;
    if (!mFilePath.empty() && std::filesystem::equivalent(mFilePath, destPath, ec)) {
        if (mArchiveFs != nullptr)
            return Save();
        mSaveFailMsg = "Choose a different file. A plugin cannot be exported over itself.";
        return false;
    }
    if (mSdk != nullptr && mSdk->GetProjectFromPath(destPath) != nullptr) {
        mSaveFailMsg = "The destination file is open in the SDK. Close it first or choose another file.";
        return false;
    }
    if (!FlushOpenEditors()) {
        mSaveFailMsg = "One or more open files could not be written.";
        return false;
    }

    std::filesystem::path partial = destPath;
    partial += ".partial";
    std::filesystem::remove(partial, ec);
    if (!WriteArchiveCopy(partial)) {
        std::filesystem::remove(partial, ec);
        return false;
    }
    std::filesystem::rename(partial, destPath, ec);
    if (ec) {
        mSaveFailMsg = "Could not replace the destination file.";
        std::filesystem::remove(partial, ec);
        return false;
    }
    return true;
}

bool PluginProject::WriteArchiveCopy(const std::filesystem::path &destPath) {
    if (mArchiveFs != nullptr) {
        if (mArchiveFs->SaveAs(destPath) != SqlDb::Response::Success) {
            mSaveFailMsg = "Failed to copy the archive to the destination path.";
            return false;
        }
        return true;
    }

    ArchiveDbFileSystem dst(destPath.string(), SqlDb::OpenMode::ReadWrite, /*autocommit=*/false);
    if (dst.Fail()) {
        mSaveFailMsg = "Could not create destination .nwp archive.";
        return false;
    }
    if (!PluginManifest::CopyVfsTree(mVfs, &dst, "/")) {
        mSaveFailMsg = "Failed to copy plugin files into destination .nwp archive.";
        return false;
    }
    SqlDb::Response res = dst.WriteChangesToDisk();
    if (res != SqlDb::Response::Success && res != SqlDb::Response::DidNothing) {
        mSaveFailMsg = "Failed to commit destination .nwp archive.";
        return false;
    }
    return true;
}

void PluginProject::OnHistoryApplied() {
    if (mArchiveFs != nullptr && !mArchiveFs->Fail()) {
        if (mChangeHistory.IsAtSavedPoint())
            mArchiveFs->UnmarkDirty();
        else
            mArchiveFs->MarkDirty();
    }
    // Reload any open editors whose underlying file may have changed.
    QList<QString> paths = mOpenTabs.keys();
    for (const QString &p : paths) {
        const std::string stdPath = p.toStdString();
        if (auto *editor = qobject_cast<SourceEditorContainer*>(mOpenTabs.value(p)); editor != nullptr && editor->IsDirty())
            continue;
        if (!mVfs->EntryExists(stdPath)) {
            NotifyEntryDeleted(stdPath);
        } else {
            ReloadOpenFile(stdPath);
        }
    }
    NotifyStructureChanged();
}

void PluginProject::OpenFile(const std::string &vfsPath) {
    if (Fail())
        return;

    const std::string normPath = NormalizeVfsPath(vfsPath);
    if (!mVfs->EntryExists(normPath))
        return;

    FSEntryInfo info = mVfs->GetEntryFromPath(normPath);
    if (!info.Exists || info.Type != FSEntryInfo::Type::File)
        return;

    const QString key = QString::fromStdString(normPath);
    if (auto it = mOpenTabs.find(key); it != mOpenTabs.end() && !it.value().isNull()) {
        int idx = mTabWidget->indexOf(it.value());
        if (idx >= 0) {
            mTabWidget->setCurrentIndex(idx);
            return;
        }
        mOpenTabs.erase(it);
    }

    const std::string ext = LowerExt(normPath);
    if (IsRobloxFileExt(ext)) {
        OpenRobloxFile(normPath);
        return;
    }
    if (IsImageExt(ext)) {
        OpenImageTab(normPath);
        return;
    }
    if (ext == ".nwdb") {
        OpenDatabase(normPath);
        return;
    }
    OpenTextTab(normPath);
}

void PluginProject::OpenFileAt(const std::string &vfsPath, int line) {
    OpenFile(vfsPath);
    auto *editor = qobject_cast<SourceEditorContainer*>(mOpenTabs.value(QString::fromStdString(NormalizeVfsPath(vfsPath))));
    if (editor == nullptr || line <= 0)
        return;
    editor->Editor->setTextCursor(QTextCursor(editor->Editor->document()->findBlockByNumber(line - 1)));
    editor->Editor->centerCursor();
    editor->Editor->setFocus();
}

const std::vector<PluginProblem> &PluginProject::GetProblems() {
    if (!mProblemsStale || Fail())
        return mProblems;
    mProblemsStale = false;
    mProblems.clear();

    LuaState &lua = *gApp->GetCore()->GetLuaState();
    const std::string manifestPath = PluginManifest::FindManifestPath(mVfs);
    std::vector<unsigned char> manifest;
    if (mVfs->EntryExists(manifestPath) && PluginManifest::ReadVfsFile(mVfs, manifestPath, &manifest))
        mProblems = CheckPluginManifest(lua, { manifest.begin(), manifest.end() }, manifestPath.substr(1), mVfs);
    else
        mProblems.push_back({ PluginProblem::Severity::Error, "manifest.luau", 0, "The plugin has no manifest." });
    std::vector<PluginProblem> scripts = CheckPluginScripts(lua, mVfs);
    mProblems.insert(mProblems.end(), std::make_move_iterator(scripts.begin()), std::make_move_iterator(scripts.end()));
    return mProblems;
}

// Databases are left out, because a running plugin changes them.
std::size_t PluginProject::HashFiles() const {
    std::size_t hash = 0;
    std::error_code ec;
    std::filesystem::recursive_directory_iterator it(mFilePath, std::filesystem::directory_options::skip_permission_denied, ec);
    for (; !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        const std::filesystem::path &path = it->path();
        std::error_code entryError;
        if (it->is_directory(entryError)) {
            if (path.filename() == ".git" || path.filename() == "node_modules")
                it.disable_recursion_pending();
            continue;
        }
        if (path.filename().string().find(".nwdb") != std::string::npos)
            continue;
        const std::size_t file = std::filesystem::hash_value(path) ^
            std::hash<long long>()(static_cast<long long>(it->last_write_time(entryError).time_since_epoch().count())) * 31 ^
            std::hash<std::uintmax_t>()(it->file_size(entryError)) * 131;
        hash = hash * 1000003 + file;
    }
    return hash;
}

void PluginProject::MarkFilesSeen() {
    if (IsDirectoryBacked())
        mSeenFiles = mLatestFiles = HashFiles();
}

void PluginProject::CheckForChangedFiles() {
    QElapsedTimer elapsed;
    elapsed.start();
    const std::size_t files = HashFiles();
    // Big folders are checked less often.
    mWatchTimer.start(static_cast<int>(std::max<qint64>(1000, elapsed.elapsed() * 20)));

    const bool settled = files == mLatestFiles;
    mLatestFiles = files;
    if (files == mSeenFiles || !settled || QApplication::activeModalWidget() != nullptr)
        return;
    mSeenFiles = files;

    for (const QString &path : mOpenTabs.keys()) {
        auto *editor = qobject_cast<SourceEditorContainer*>(mOpenTabs.value(path));
        if (editor == nullptr || editor->IsDirty())
            continue;
        std::vector<unsigned char> data;
        if (!mVfs->EntryExists(path.toStdString()))
            NotifyEntryDeleted(path.toStdString());
        else if (PluginManifest::ReadVfsFile(mVfs, path.toStdString(), &data) &&
                 EncodeLikeOriginal(editor->Editor->toPlainText(), data) != data)
            SetEditorContents(editor, data);
    }
    NotifyStructureChanged();
    if (mOverviewWidget != nullptr)
        mOverviewWidget->ReloadAfterChange();
}

bool PluginProject::OpenTextTab(const std::string &normPath) {
    std::vector<unsigned char> data;
    if (!PluginManifest::ReadVfsFile(mVfs, normPath, &data)) {
        QMessageBox::warning(mTabWidget, "Cannot Open File",
            QString("Failed to read \"%1\".").arg(QString::fromStdString(normPath)));
        return false;
    }

    if (LooksBinary(data)) {
        QMessageBox::information(mTabWidget, "Binary File",
            QString("\"%1\" appears to be a binary file (%2) and cannot be edited as text.")
                .arg(QString::fromStdString(normPath))
                .arg(QLocale::system().formattedDataSize(static_cast<qint64>(data.size()))));
        return false;
    }

    auto *container = new SourceEditorContainer(mTabWidget);
    const std::string ext = LowerExt(normPath);
    container->Editor->SetLuaHighlighting(IsLuaExt(ext));
    // Avoid competing with Sdk's Ctrl+S Save Project shortcut; Ctrl+S saves all open editors + commits the .nwp archive.
    container->ApplyButton->setShortcut(QKeySequence());
    container->ApplyButton->setText(IsArchiveBacked() ? "Apply to Archive" : "Write File");
    container->ApplyButton->setToolTip(IsArchiveBacked()
        ? "Writes this buffer into the uncommitted archive transaction. Press Ctrl+S to commit the .nwp file to disk."
        : "Writes this buffer to disk.");
    SetEditorContents(container, data);

    const QString key = QString::fromStdString(normPath);
    const QString fileName = QFileInfo(key).fileName();
    container->setProperty("PluginVfsPath", key);

    container->OnApply = [this, container]() -> bool {
        if (!IsWritable() || container->Editor->isReadOnly())
            return false;
        const std::string currentPath = container->property("PluginVfsPath").toString().toStdString();
        std::vector<unsigned char> oldBytes;
        const bool hadOld = mVfs->EntryExists(currentPath);
        if (hadOld && !PluginManifest::ReadVfsFile(mVfs, currentPath, &oldBytes))
            return false;
        const std::vector<unsigned char> newBytes = EncodeLikeOriginal(container->Editor->toPlainText(), oldBytes);

        if (mVfs->WriteFile(currentPath, newBytes) != VirtualFileSystem::Response::Success) {
            QMessageBox::critical(mTabWidget, "Write Failed",
                QString("Could not write \"%1\".").arg(QString::fromStdString(currentPath)));
            return false;
        }
        container->Editor->document()->setModified(false);

        if (!hadOld || oldBytes != newBytes) {
            VirtualFileSystem *vfs = mVfs;
            mChangeHistory.Record(QString("Edit %1").arg(QFileInfo(QString::fromStdString(currentPath)).fileName()),
                [vfs, currentPath, hadOld, oldBytes]() {
                    if (!hadOld)
                        return vfs->DeleteEntry(currentPath) == VirtualFileSystem::Response::Success;
                    return vfs->WriteFile(currentPath, oldBytes) == VirtualFileSystem::Response::Success;
                },
                [vfs, currentPath, newBytes]() {
                    return vfs->WriteFile(currentPath, newBytes) == VirtualFileSystem::Response::Success;
                });
        }

        mProblemsStale = true;
        if (currentPath == "/manifest.luau" || currentPath == "/manifest.lua") {
            NotifyStructureChanged();
        } else if (mSdk != nullptr) {
            mSdk->RefreshProblems();
            mSdk->repaint();
        }
        return true;
    };

    QObject::connect(container->Editor->document(), &QTextDocument::modificationChanged, container, [this](bool) {
        if (mSdk != nullptr)
            mSdk->repaint();
    });

    const int tabIdx = mTabWidget->addTab(container, FluentIcon(IsLuaExt(ext) ? "document_text" : "document"), fileName);
    mTabWidget->setTabToolTip(tabIdx, key);
    container->SetBaseTitle(fileName);
    mTabWidget->setCurrentIndex(tabIdx);
    mOpenTabs[key] = container;
    return true;
}

bool PluginProject::OpenImageTab(const std::string &normPath) {
    std::vector<unsigned char> data;
    if (!PluginManifest::ReadVfsFile(mVfs, normPath, &data))
        return false;

    QImage img;
    if (!img.loadFromData(data.data(), static_cast<int>(data.size()))) {
        QMessageBox::warning(mTabWidget, "Cannot Preview Image",
            QString("\"%1\" could not be decoded as an image.").arg(QString::fromStdString(normPath)));
        return false;
    }

    auto *page = new QWidget(mTabWidget);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(16, 16, 16, 16);

    auto *infoRow = new QHBoxLayout();
    auto *infoLabel = new QLabel(
        QString("%1  ·  %2×%3  ·  %4")
            .arg(QString::fromStdString(normPath))
            .arg(img.width())
            .arg(img.height())
            .arg(QLocale::system().formattedDataSize(static_cast<qint64>(data.size()))),
        page);
    infoLabel->setForegroundRole(QPalette::PlaceholderText);
    infoRow->addWidget(infoLabel, 1);

    if (IsWritable()) {
        auto *setIconBtn = new QPushButton("Set as Plugin Icon", page);
        QObject::connect(setIconBtn, &QPushButton::clicked, page, [this, normPath]() {
            std::optional<PluginManifest> manifest = LoadManifestForEdit();
            if (!manifest)
                return;
            manifest->Icon = normPath.starts_with("/") ? normPath.substr(1) : normPath;
            WriteManifest(*manifest, "Set Plugin Icon");
        });
        infoRow->addWidget(setIconBtn);
    }
    layout->addLayout(infoRow);

    auto *scroll = new QScrollArea(page);
    scroll->setWidgetResizable(true);
    scroll->setAlignment(Qt::AlignCenter);
    auto *imgLabel = new QLabel(scroll);
    imgLabel->setAlignment(Qt::AlignCenter);
    imgLabel->setPixmap(QPixmap::fromImage(img));
    scroll->setWidget(imgLabel);
    layout->addWidget(scroll, 1);

    const QString key = QString::fromStdString(normPath);
    const QString fileName = QFileInfo(key).fileName();
    page->setProperty("PluginVfsPath", key);
    const int tabIdx = mTabWidget->addTab(page, FluentIcon("eye"), fileName);
    mTabWidget->setTabToolTip(tabIdx, key);
    mTabWidget->setCurrentIndex(tabIdx);
    mOpenTabs[key] = page;
    return true;
}

bool PluginProject::OpenRobloxFile(const std::string &normPath) {
    if (mSdk == nullptr || mSdk->GetStudioPreview() == nullptr)
        return false;

    std::vector<unsigned char> data;
    if (!PluginManifest::ReadVfsFile(mVfs, normPath, &data))
        return false;

    const QString key = QString("plugin:%1:%2")
        .arg(QString::fromStdString(mFilePath.string()))
        .arg(QString::fromStdString(normPath));
    const QString title = QString("%1 (%2)").arg(QFileInfo(QString::fromStdString(normPath)).fileName(), GetTitle());

    std::function<bool(const std::vector<unsigned char>&)> saveCb;
    if (IsWritable()) {
        auto modelPath = std::make_shared<std::string>(normPath);
        std::erase_if(mOpenModelPaths, [](const std::weak_ptr<std::string> &path) { return path.expired(); });
        mOpenModelPaths.push_back(modelPath);
        saveCb = [sdk = QPointer<Sdk>(mSdk), projectPath = mFilePath, modelPath](const std::vector<unsigned char> &bytes) -> bool {
            if (sdk.isNull())
                return false;
            auto *project = dynamic_cast<PluginProject*>(sdk->GetProjectFromPath(projectPath));
            return project != nullptr && project->SaveModel(*modelPath, bytes);
        };
    }

    mSdk->GetStudioPreview()->EnsureVisible();
    return mSdk->GetStudioPreview()->LoadFile(key, title, data, saveCb, {});
}

bool PluginProject::OpenDatabase(const std::string &normPath) {
    if (!IsDirectoryBacked()) {
        QMessageBox::information(mTabWidget, "Cannot Edit Database",
            QString("\"%1\" is packed inside an archive, so it can't be edited here. Use Unpack to Folder on the "
                    "Overview tab, then open the database from the unpacked plugin.")
                .arg(QString::fromStdString(normPath)));
        return false;
    }
    return mSdk != nullptr && mSdk->AddProjectFromPath(mFilePath / std::filesystem::path(normPath).relative_path());
}

void PluginProject::ReloadOpenFile(const std::string &vfsPath) {
    const QString key = QString::fromStdString(NormalizeVfsPath(vfsPath));
    auto it = mOpenTabs.find(key);
    if (it == mOpenTabs.end() || it.value().isNull())
        return;

    if (auto *editor = qobject_cast<SourceEditorContainer*>(it.value())) {
        std::vector<unsigned char> data;
        if (PluginManifest::ReadVfsFile(mVfs, key.toStdString(), &data))
            SetEditorContents(editor, data);
    }
}

void PluginProject::SetEditorContents(SourceEditorContainer *container, const std::vector<unsigned char> &data) {
    QStringDecoder decoder(QStringDecoder::Utf8);
    const QString text = decoder(QByteArrayView(data.data(), static_cast<qsizetype>(data.size())));
    const bool editable = IsWritable() && !decoder.hasError();
    container->Editor->setPlainText(text);
    container->Editor->document()->setModified(false);
    container->Editor->setReadOnly(!editable);
    container->Editor->setToolTip(decoder.hasError() ? "This file is not valid UTF-8, so it is shown read-only." : QString());
    container->ApplyButton->setVisible(editable);
}

bool PluginProject::SaveModel(const std::string &path, const std::vector<unsigned char> &bytes) {
    if (!IsWritable() || !mVfs->EntryExists(path) ||
        mVfs->WriteFile(path, bytes) != VirtualFileSystem::Response::Success)
        return false;
    if (IsArchiveBacked())
        mChangeHistory.InvalidateSavedPoint();
    if (mSdk != nullptr)
        mSdk->repaint();
    return true;
}

void PluginProject::NotifyEntryRenamed(const std::string &oldPath, const std::string &newPath) {
    const QString oldKey = QString::fromStdString(NormalizeVfsPath(oldPath));
    const QString newKey = QString::fromStdString(NormalizeVfsPath(newPath));
    const QString oldPrefix = oldKey + "/";

    QMap<QString, QPointer<QWidget>> updated;
    for (auto it = mOpenTabs.begin(); it != mOpenTabs.end(); ++it) {
        QString k = it.key();
        QPointer<QWidget> w = it.value();
        if (w.isNull())
            continue;

        if (k == oldKey || k.startsWith(oldPrefix)) {
            QString renamed = newKey + k.mid(oldKey.length());
            w->setProperty("PluginVfsPath", renamed);
            const QString fileName = QFileInfo(renamed).fileName();
            if (auto *editor = qobject_cast<SourceEditorContainer*>(w))
                editor->SetBaseTitle(fileName);
            int idx = mTabWidget->indexOf(w);
            if (idx >= 0) {
                mTabWidget->setTabText(idx, fileName + (qobject_cast<SourceEditorContainer*>(w) && qobject_cast<SourceEditorContainer*>(w)->IsDirty() ? "*" : ""));
                mTabWidget->setTabToolTip(idx, renamed);
            }
            updated[renamed] = w;
        } else {
            updated[k] = w;
        }
    }
    mOpenTabs = std::move(updated);

    const std::string oldNorm = oldKey.toStdString();
    const std::string newNorm = newKey.toStdString();
    for (const std::weak_ptr<std::string> &weak : mOpenModelPaths) {
        std::shared_ptr<std::string> path = weak.lock();
        if (path != nullptr && (*path == oldNorm || path->starts_with(oldNorm + "/")))
            *path = newNorm + path->substr(oldNorm.size());
    }
}

void PluginProject::NotifyEntryDeleted(const std::string &path) {
    const QString delKey = QString::fromStdString(NormalizeVfsPath(path));
    const QString delPrefix = delKey + "/";

    QList<QString> toRemove;
    for (auto it = mOpenTabs.begin(); it != mOpenTabs.end(); ++it) {
        if (it.key() == delKey || it.key().startsWith(delPrefix))
            toRemove.push_back(it.key());
    }
    for (const QString &k : toRemove) {
        QPointer<QWidget> w = mOpenTabs.take(k);
        if (w.isNull())
            continue;
        if (auto *editor = qobject_cast<SourceEditorContainer*>(w))
            editor->ForceClose();
        int idx = mTabWidget->indexOf(w);
        if (idx >= 0)
            mTabWidget->removeTab(idx);
        w->deleteLater();
    }
}

QString PluginProject::GetActiveFilePath() const {
    if (mTabWidget == nullptr)
        return QString();
    QWidget *cur = mTabWidget->currentWidget();
    if (cur == nullptr)
        return QString();
    return cur->property("PluginVfsPath").toString();
}

std::optional<PluginManifest> PluginProject::LoadManifestForEdit() {
    if (Fail() || !IsWritable())
        return std::nullopt;

    const std::string manifestPath = PluginManifest::FindManifestPath(mVfs);
    std::string error;
    if (auto *editor = qobject_cast<SourceEditorContainer*>(mOpenTabs.value(QString::fromStdString(manifestPath)));
        editor != nullptr && editor->IsDirty()) {
        if (!PluginManifest::ParseFromLua(editor->Editor->toPlainText().toStdString(), &error)) {
            QMessageBox::warning(mTabWidget, "Manifest Not Changed",
                QString("The manifest has unapplied changes that contain an error. Fix it in the editor first.\n\n%1")
                    .arg(QString::fromStdString(error)));
            return std::nullopt;
        }
        if (!editor->OnApply || !editor->OnApply())
            return std::nullopt;
    }

    if (!mVfs->EntryExists(manifestPath))
        return PluginManifest {};
    std::optional<PluginManifest> manifest = PluginManifest::LoadFromVfs(mVfs, &error);
    if (!manifest) {
        QMessageBox::warning(mTabWidget, "Manifest Not Changed",
            QString("The manifest contains an error, so it was left as it is. Fix it in the editor first.\n\n%1")
                .arg(QString::fromStdString(error)));
    }
    return manifest;
}

bool PluginProject::WriteManifest(const PluginManifest &manifest, const QString &undoLabel) {
    if (Fail() || !IsWritable())
        return false;

    const std::string manifestPath = PluginManifest::FindManifestPath(mVfs);
    std::string source;
    if (mVfs->EntryExists(manifestPath)) {
        std::vector<unsigned char> oldBytes;
        std::optional<std::string> patched;
        if (PluginManifest::ReadVfsFile(mVfs, manifestPath, &oldBytes)) {
            const std::string oldSource(oldBytes.begin(), oldBytes.end());
            if (std::optional<PluginManifest> before = PluginManifest::ParseFromLua(oldSource))
                patched = PluginManifest::PatchSource(oldSource, *before, manifest);
        }
        if (!patched) {
            QMessageBox::warning(mTabWidget, "Manifest Not Changed",
                QString("%1 could not be updated automatically. Edit it in the script editor instead.")
                    .arg(QString::fromStdString(manifestPath.substr(1))));
            return false;
        }
        source = std::move(*patched);
    } else {
        source = PluginManifest::SerializeToLua(manifest);
    }

    if (!WriteFileRecorded(manifestPath, { source.begin(), source.end() }, undoLabel)) {
        QMessageBox::critical(mTabWidget, "Write Failed", "Could not write the plugin manifest.");
        return false;
    }
    ReloadOpenFile(manifestPath);
    NotifyStructureChanged();
    return true;
}

bool PluginProject::WriteFileRecorded(const std::string &path, const std::vector<unsigned char> &data, const QString &undoLabel) {
    if (Fail() || !IsWritable())
        return false;

    std::vector<unsigned char> oldData;
    const bool existed = mVfs->EntryExists(path);
    if (existed && !PluginManifest::ReadVfsFile(mVfs, path, &oldData))
        return false;
    if (existed && oldData == data)
        return true;
    if (mVfs->WriteFile(path, data) != VirtualFileSystem::Response::Success)
        return false;

    VirtualFileSystem *vfs = mVfs;
    mChangeHistory.Record(undoLabel,
        [vfs, path, existed, oldData]() {
            if (!existed)
                return vfs->DeleteEntry(path) == VirtualFileSystem::Response::Success;
            return vfs->WriteFile(path, oldData) == VirtualFileSystem::Response::Success;
        },
        [vfs, path, data]() { return vfs->WriteFile(path, data) == VirtualFileSystem::Response::Success; });
    return true;
}

bool PluginProject::CreateDirectoriesRecorded(const std::string &path, const QString &undoLabel) {
    if (Fail() || !IsWritable())
        return false;

    const std::string norm = NormalizeVfsPath(path);
    if (mVfs->EntryExists(norm))
        return mVfs->CreateDirectories(norm) == VirtualFileSystem::Response::Success;
    std::string topmost = norm;
    for (std::size_t slash = topmost.find_last_of('/'); slash != std::string::npos && slash > 0; slash = topmost.find_last_of('/')) {
        if (mVfs->EntryExists(topmost.substr(0, slash)))
            break;
        topmost.resize(slash);
    }
    if (mVfs->CreateDirectories(norm) != VirtualFileSystem::Response::Success)
        return false;

    VirtualFileSystem *vfs = mVfs;
    mChangeHistory.Record(undoLabel,
        [vfs, topmost]() { return vfs->DeleteEntry(topmost) == VirtualFileSystem::Response::Success; },
        [vfs, norm]() { return vfs->CreateDirectories(norm) == VirtualFileSystem::Response::Success; });
    return true;
}

bool PluginProject::DeleteFileRecorded(const std::string &path, const QString &undoLabel) {
    if (Fail() || !IsWritable())
        return false;

    std::vector<unsigned char> oldData;
    if (!PluginManifest::ReadVfsFile(mVfs, path, &oldData) ||
        mVfs->DeleteEntry(path) != VirtualFileSystem::Response::Success)
        return false;

    VirtualFileSystem *vfs = mVfs;
    mChangeHistory.Record(undoLabel,
        [vfs, path, oldData]() { return vfs->WriteFile(path, oldData) == VirtualFileSystem::Response::Success; },
        [vfs, path]() { return vfs->DeleteEntry(path) == VirtualFileSystem::Response::Success; });
    NotifyEntryDeleted(path);
    return true;
}

bool PluginProject::RenameEntryRecorded(const std::string &oldPath, const std::string &newPath, const QString &undoLabel) {
    if (Fail() || !IsWritable())
        return false;

    const auto rename = [this](const std::string &from, const std::string &to) {
        if (mVfs->RenameEntry(from, to) != VirtualFileSystem::Response::Success)
            return false;
        NotifyEntryRenamed(from, to);
        return true;
    };
    if (!rename(oldPath, newPath))
        return false;
    mChangeHistory.Record(undoLabel,
        [rename, oldPath, newPath]() { return rename(newPath, oldPath); },
        [rename, oldPath, newPath]() { return rename(oldPath, newPath); });
    return true;
}

void PluginProject::ImportLocalFiles(const QStringList &files, const std::string &targetDir, QWidget *dialogParent) {
    if (Fail() || !IsWritable())
        return;

    QStringList failed;
    bool replaceAll = false;
    ChangeHistory::ScopedRecording recording(&mChangeHistory, files.size() == 1 ? QString("Import File") : QString("Import Files"));
    for (const QString &file : files) {
        const std::filesystem::path source(file.toStdString());
        const QString name = QFileInfo(file).fileName();
        std::error_code ec;
        std::ifstream in(source, std::ios::binary);
        if (!std::filesystem::is_regular_file(source, ec) || !in.is_open()) {
            failed << name;
            continue;
        }

        const std::string destination = NormalizeVfsPath(targetDir + "/" + name.toStdString());
        if (!replaceAll && mVfs->EntryExists(destination)) {
            const auto choice = QMessageBox::question(dialogParent, "Replace File",
                QString("\"%1\" already exists in this plugin. Replace it?").arg(QString::fromStdString(destination)),
                QMessageBox::Yes | QMessageBox::YesToAll | QMessageBox::No | QMessageBox::Cancel, QMessageBox::No);
            if (choice == QMessageBox::No)
                continue;
            if (choice != QMessageBox::Yes && choice != QMessageBox::YesToAll)
                break;
            replaceAll = choice == QMessageBox::YesToAll;
        }

        const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (in.bad() || !WriteFileRecorded(destination, bytes, "Import File"))
            failed << name;
        else
            ReloadOpenFile(destination);
    }
    recording.Commit();
    NotifyStructureChanged();
    if (!failed.isEmpty())
        QMessageBox::warning(dialogParent, "Import Failed", QString("These files could not be imported:\n%1").arg(failed.join("\n")));
}

void PluginProject::NotifyStructureChanged() {
    mProblemsStale = true;
    if (mOverviewWidget != nullptr)
        mOverviewWidget->Refresh();
    if (mSdk != nullptr)
        mSdk->Refresh();
}

void PluginProject::OnShown() {
    if (mOverviewWidget != nullptr)
        mOverviewWidget->Refresh();
}

void PluginProject::OnHidden() {}
