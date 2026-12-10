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
// File: InstallationPage.cpp
// Started by: Hattozo
// Started on: 8/8/2025
// Description:
#include "InstallationPage.h"
#include "../Application.h"

#include <NoobWarrior/Engine.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Paths.h>

#include <algorithm>

#include <QApplication>
#include <QColor>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QStyle>
#include <QUrl>

#include <thread>

using namespace NoobWarrior;

static std::map<EngineSide, QString> sIcons = {
    { EngineSide::Client, QString(":/images/client.png") },
    { EngineSide::Server, QString(":/images/server.png") },
    { EngineSide::Studio, QString(":/images/studio.png") }
};

static QString DescribeSide(const Engine &engine) {
    QString side = QString::fromStdString(EngineSideAsString(engine.Side));
    return engine.Os == EngineOs::Web ? "Web " + side : side;
}

static QString DescribeEngine(const Engine &engine) {
    return QString("%1 %2").arg(DescribeSide(engine),
                                engine.Version.empty() ? QString("(unknown version)") : QString::fromStdString(engine.Version));
}

static QString SupportedVersionList() {
    QStringList versions;
    for (size_t i = 0; i < kSupportedEngineCount; i++) {
        QString version = kSupportedEngines[i].Version;
        if (!versions.contains(version))
            versions.append(version);
    }
    return versions.join(", ");
}

InstallationPage::InstallationPage(QWidget *parent) : SettingsPage(parent),
    mTree(nullptr),
    mHintLabel(nullptr),
    mProgressLabel(nullptr),
    mProgressBar(nullptr),
    mAddButton(nullptr),
    mOpenButton(nullptr),
    mRemoveButton(nullptr),
    mImporting(false),
    mDragging(false)
{
    Init();
    InitWidgets();
}

void InstallationPage::InitWidgets() {
    setAcceptDrops(true);

    mTree = new QTreeWidget();
    mTree->setColumnCount(5);
    mTree->setHeaderLabels({"Type", "Version", "Architecture", "Folder", "Status"});
    mTree->setRootIsDecorated(false);
    mTree->setSelectionMode(QAbstractItemView::SingleSelection);
    mTree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    mTree->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    mTree->header()->setStretchLastSection(true);
    connect(mTree, &QTreeWidget::itemSelectionChanged, this, [this]() { UpdateButtons(); });
    connect(mTree, &QTreeWidget::itemDoubleClicked, this, [this]() { OpenSelectedFolder(); });
    Layout->addWidget(mTree);

    mHintLabel = new QLabel();
    mHintLabel->setWordWrap(true);
    mHintLabel->setAlignment(Qt::AlignCenter);
    mHintLabel->setMinimumHeight(48);
    Layout->addWidget(mHintLabel);

    mProgressLabel = new QLabel();
    mProgressLabel->setWordWrap(true);
    mProgressLabel->setVisible(false);
    Layout->addWidget(mProgressLabel);

    mProgressBar = new QProgressBar();
    mProgressBar->setRange(0, 1000);
    mProgressBar->setTextVisible(false);
    mProgressBar->setVisible(false);
    Layout->addWidget(mProgressBar);

    auto buttons = new QHBoxLayout();
    mAddButton = new QPushButton("Add Folder...");
    mOpenButton = new QPushButton("Open Folder");
    mRemoveButton = new QPushButton("Remove");
    buttons->addWidget(mAddButton);
    buttons->addWidget(mOpenButton);
    buttons->addStretch();
    buttons->addWidget(mRemoveButton);
    Layout->addLayout(buttons);

    connect(mAddButton, &QPushButton::clicked, this, [this]() {
        QString dir = QFileDialog::getExistingDirectory(this, "Select a Roblox folder");
        if (!dir.isEmpty())
            QueueImport(dir);
    });
    connect(mOpenButton, &QPushButton::clicked, this, [this]() { OpenSelectedFolder(); });
    connect(mRemoveButton, &QPushButton::clicked, this, [this]() { RemoveSelected(); });

    UpdateHint();
    UpdateButtons();
}

void InstallationPage::Refresh() {
    QString selectedHash;
    if (auto item = mTree->currentItem())
        selectedHash = item->data(0, Qt::UserRole).toString();

    mEngines = gApp->GetCore()->GetInstalledEngines();
    mTree->clear();

    const QIcon warningIcon = style()->standardIcon(QStyle::SP_MessageBoxWarning);
    const QString unsupportedTip = QString("noobWarrior has not been tested with this build, so it may crash or fail to connect. Supported versions are %1.").arg(SupportedVersionList());

    for (const auto &engine : mEngines) {
        auto item = new QTreeWidgetItem(mTree);
        item->setIcon(0, QIcon(sIcons[engine.Side]));
        item->setText(0, DescribeSide(engine));
        item->setText(1, engine.Version.empty() ? QString("Unknown") : QString::fromStdString(engine.Version));
        item->setText(2, engine.Architecture == EngineArchitecture::wasm32   ? "WebAssembly"
                         : engine.Architecture == EngineArchitecture::arm64  ? "ARM64"
                         : engine.Architecture == EngineArchitecture::x86_64 ? "64-bit"
                                                                             : "32-bit");
        item->setText(3, QString::fromStdString(engine.Hash));
        item->setToolTip(3, QString::fromStdString(engine.FilePath.parent_path().string()));
        item->setData(0, Qt::UserRole, QString::fromStdString(engine.Hash));

        if (FindSupportedEngine(engine)) {
            item->setText(4, "Supported");
        } else {
            item->setIcon(4, warningIcon);
            item->setText(4, "Unsupported");
            item->setForeground(4, QColor(255, 165, 0));
            for (int col = 0; col < mTree->columnCount(); col++) {
                if (col != 3)
                    item->setToolTip(col, unsupportedTip);
            }
        }

        if (item->data(0, Qt::UserRole).toString() == selectedHash)
            mTree->setCurrentItem(item);
    }

    for (int col = 0; col < mTree->columnCount() - 1; col++)
        mTree->resizeColumnToContents(col);

    UpdateHint();
    UpdateButtons();
}

void InstallationPage::UpdateHint() {
    if (mDragging)
        mHintLabel->setText("Release to add this build.");
    else if (mEngines.empty())
        mHintLabel->setText("No Roblox builds are installed yet. Drag a Roblox folder, the executable inside it, a Roblox WebClient folder, or a Roblox Android APK onto this page to add one.");
    else
        mHintLabel->setText("Drag a Roblox folder (or the executable inside it), a Roblox WebClient folder, or a Roblox Android APK onto this page to add another build.");

    QFont font = mHintLabel->font();
    font.setBold(mDragging);
    mHintLabel->setFont(font);
}

void InstallationPage::UpdateButtons() {
    bool hasSelection = mTree->currentItem() != nullptr && !mTree->selectedItems().isEmpty();
    mRemoveButton->setEnabled(hasSelection && !mImporting);
    mOpenButton->setText(hasSelection ? "Open Folder" : "Open Engines Folder");
}

static bool HasLocalFiles(const QMimeData *mime) {
    if (!mime->hasUrls())
        return false;
    for (const QUrl &url : mime->urls()) {
        if (url.isLocalFile())
            return true;
    }
    return false;
}

void InstallationPage::dragEnterEvent(QDragEnterEvent *event) {
    if (!HasLocalFiles(event->mimeData()))
        return;
    event->acceptProposedAction();
    mDragging = true;
    UpdateHint();
}

void InstallationPage::dragLeaveEvent(QDragLeaveEvent *event) {
    mDragging = false;
    UpdateHint();
    SettingsPage::dragLeaveEvent(event);
}

void InstallationPage::dropEvent(QDropEvent *event) {
    mDragging = false;
    UpdateHint();
    if (!HasLocalFiles(event->mimeData()))
        return;
    event->acceptProposedAction();
    for (const QUrl &url : event->mimeData()->urls()) {
        if (url.isLocalFile())
            QueueImport(url.toLocalFile());
    }
}

void InstallationPage::QueueImport(const QString &path) {
    if (QFileInfo(path).isFile() && path.endsWith(".apk", Qt::CaseInsensitive)) {
        mPendingImports.push_back(path);
        StartNextImport();
        return;
    }

    std::filesystem::path fsPath = path.toStdWString();
    std::filesystem::path dir = QFileInfo(path).isFile() ? fsPath.parent_path() : fsPath;

    auto detected = InspectEngineDirectory(dir);
    if (!detected) {
        QMessageBox::warning(this, "Not a Roblox folder",
            QString("No RobloxPlayerBeta.exe, RobloxStudioBeta.exe, RCCService.exe or WebClient.wasm was found in \"%1\".").arg(QString::fromStdWString(dir.wstring())));
        return;
    }

    if (!FindSupportedEngine(*detected)) {
        QMessageBox box(QMessageBox::Warning, "Unsupported build",
            QString("%1 isn't a build noobWarrior supports. Supported versions are %2.\n\nYou can still add it, but it may crash or fail to connect.")
                .arg(DescribeEngine(*detected), SupportedVersionList()),
            QMessageBox::NoButton, this);
        auto addButton = box.addButton("Add Anyway", QMessageBox::AcceptRole);
        box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(addButton);
        box.exec();
        if (box.clickedButton() != addButton)
            return;
    }

    mPendingImports.push_back(QString::fromStdWString(dir.wstring()));
    StartNextImport();
}

void InstallationPage::StartNextImport() {
    if (mImporting || mPendingImports.empty())
        return;

    QString path = mPendingImports.front();
    mPendingImports.pop_front();
    mImporting = true;

    std::filesystem::path source = path.toStdWString();
    if (path.endsWith(".apk", Qt::CaseInsensitive)) {
        mProgressLabel->setText(QString("Extracting the Android client from \"%1\"...").arg(path));
    } else {
        auto detected = InspectEngineDirectory(source);
        mProgressLabel->setText(QString("Copying %1 from \"%2\"...").arg(detected ? DescribeEngine(*detected) : QString("build"), path));
    }
    mProgressLabel->setVisible(true);
    mProgressBar->setValue(0);
    mProgressBar->setVisible(true);
    UpdateButtons();

    QPointer<InstallationPage> guard(this);
    Core *core = gApp->GetCore();
    std::thread([guard, core, source]() {
        std::string error;
        auto engine = core->ImportEngine(source, error, [guard](double progress) {
            QMetaObject::invokeMethod(qApp, [guard, progress]() {
                if (guard)
                    guard->mProgressBar->setValue(static_cast<int>(progress * 1000));
            }, Qt::QueuedConnection);
        });
        QMetaObject::invokeMethod(qApp, [guard, engine, error]() {
            if (guard)
                guard->FinishImport(engine, QString::fromStdString(error));
        }, Qt::QueuedConnection);
    }).detach();
}

void InstallationPage::FinishImport(const std::optional<Engine> &engine, const QString &error) {
    mImporting = false;
    mProgressLabel->setVisible(false);
    mProgressBar->setVisible(false);

    if (!engine)
        QMessageBox::warning(this, "Could not add build", error);

    Refresh();
    if (engine) {
        for (int i = 0; i < mTree->topLevelItemCount(); i++) {
            auto item = mTree->topLevelItem(i);
            if (item->data(0, Qt::UserRole).toString() == QString::fromStdString(engine->Hash))
                mTree->setCurrentItem(item);
        }
    }

    StartNextImport();
}

void InstallationPage::RemoveSelected() {
    auto item = mTree->currentItem();
    if (item == nullptr || mImporting)
        return;
    QString hash = item->data(0, Qt::UserRole).toString();
    auto it = std::find_if(mEngines.begin(), mEngines.end(), [&](const Engine &e) { return QString::fromStdString(e.Hash) == hash; });
    if (it == mEngines.end())
        return;

    auto answer = QMessageBox::question(this, "Remove build",
        QString("Delete %1 (%2)? Its folder will be removed from noobWarrior's engines directory. The copy you added it from is not affected.")
            .arg(DescribeEngine(*it), hash));
    if (answer != QMessageBox::Yes)
        return;

    std::string error;
    if (!gApp->GetCore()->UninstallEngine(*it, error))
        QMessageBox::warning(this, "Could not remove build", QString::fromStdString(error));
    Refresh();
}

void InstallationPage::OpenSelectedFolder() {
    std::filesystem::path dir = gApp->GetCore()->GetUserDataDir() / NW_PATH_ENGINES;
    if (auto item = mTree->currentItem(); item != nullptr && !mTree->selectedItems().isEmpty())
        dir /= item->data(0, Qt::UserRole).toString().toStdWString();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdWString(dir.wstring())));
}

const QString InstallationPage::GetTitle() {
    return "Roblox Installations";
}

const QString InstallationPage::GetDescription() {
    return "A list that shows your Roblox installations. To add one, find one yourself, extract it, and drag its folder onto this page. Versions have to be manually patched by us, so you won't have the luxury of playing an up-to-date version. Sorry!";
}

const QIcon InstallationPage::GetIcon() {
    return QIcon(":/images/roblox_folder.png");
}
