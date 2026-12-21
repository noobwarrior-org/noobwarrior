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
// File: EmuDbNewGame.cpp
// Description: Wizard page for creating a playable game database (Universe + Start Place) in one step.
#include "EmuDbNewGame.h"
#include "Application.h"
#include "Sdk/Sdk.h"
#include "Sdk/GameCreator.h"
#include "Sdk/Backup/BackupTask.h"
#include "Sdk/Project/EmuDb/EmuDbProject.h"
#include "Style/FluentIcon.h"

#include <NoobWarrior/Backup.h>
#include <NoobWarrior/Log.h>

#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QRegularExpression>

#include <filesystem>
#include <fstream>

using namespace NoobWarrior;

EmuDbNewGameIntroPage::EmuDbNewGameIntroPage(QWidget *parent) : TemplatePage(parent) {
    setTitle("New Game");
    setSubTitle("Package a place file into a playable database with a Universe, Start Place, and thumbnail.");

    mMainLayout = new QVBoxLayout(this);
    mFormLayout = new QFormLayout();
    mMainLayout->addLayout(mFormLayout);

    mTitleEdit = new QLineEdit(this);
    mTitleEdit->setPlaceholderText("My Cool Game");
    mTitleEdit->setClearButtonEnabled(true);
    mFormLayout->addRow("Game Title", mTitleEdit);

    auto *pathRow = new QHBoxLayout();
    mPathEdit = new QLineEdit(this);
    mPathEdit->setText(QString::fromStdString((gApp->GetCore()->GetUserDataDir() / "databases").string()));
    auto *pathBrowse = new QPushButton("Browse...", this);
    pathRow->addWidget(mPathEdit, 1);
    pathRow->addWidget(pathBrowse);
    mFormLayout->addRow("Database File", pathRow);

    auto *placeRow = new QHBoxLayout();
    mPlaceFileEdit = new QLineEdit(this);
    mPlaceFileEdit->setPlaceholderText("Path to a .rbxl or .rbxlx file (optional — can be added later)");
    mPlaceFileEdit->setClearButtonEnabled(true);
    auto *placeBrowse = new QPushButton("Browse...", this);
    placeRow->addWidget(mPlaceFileEdit, 1);
    placeRow->addWidget(placeBrowse);
    mFormLayout->addRow("Place File", placeRow);

    mDescriptionEdit = new QPlainTextEdit(this);
    mDescriptionEdit->setPlaceholderText("A brief description of your game.");
    mDescriptionEdit->setMaximumHeight(80);
    mFormLayout->addRow("Description", mDescriptionEdit);

    auto *imageRow = new QHBoxLayout();
    mImageEdit = new QLineEdit(this);
    mImageEdit->setPlaceholderText("Optional custom icon / thumbnail image");
    mImageEdit->setClearButtonEnabled(true);
    auto *imageBrowse = new QPushButton("Browse...", this);
    imageRow->addWidget(mImageEdit, 1);
    imageRow->addWidget(imageBrowse);
    mFormLayout->addRow("Icon / Thumbnail", imageRow);

    mAutoRenderCheck = new QCheckBox("Render thumbnail automatically from the place file", this);
    mAutoRenderCheck->setChecked(true);
    mAutoRenderCheck->setEnabled(false);
    mMainLayout->addWidget(mAutoRenderCheck);

    mBackupAssetsCheck = new QCheckBox("Scan place file and back up referenced Roblox assets", this);
    mBackupAssetsCheck->setChecked(false);
    mBackupAssetsCheck->setEnabled(false);
    mBackupAssetsCheck->setToolTip(
        "Scans the .rbxl file and downloads referenced Roblox meshes, decals, and sounds in the background.");
    mMainLayout->addWidget(mBackupAssetsCheck);

    mMountCheck = new QCheckBox("Mount database in emulator when created", this);
    mMountCheck->setChecked(true);
    mMountCheck->setToolTip("Makes the game immediately appear in Start Game Server.");
    mMainLayout->addWidget(mMountCheck);

    connect(mTitleEdit, &QLineEdit::textChanged, this, [this]() {
        if (!mPathEditedManually)
            UpdatePathFromTitle();
        emit completeChanged();
    });

    connect(mPathEdit, &QLineEdit::textEdited, this, [this]() {
        mPathEditedManually = true;
        emit completeChanged();
    });
    connect(mPathEdit, &QLineEdit::textChanged, this, &EmuDbNewGameIntroPage::completeChanged);

    connect(pathBrowse, &QPushButton::clicked, this, [this]() {
        QString startDir = mPathEdit->text().trimmed();
        if (startDir.isEmpty())
            startDir = QString::fromStdString((gApp->GetCore()->GetUserDataDir() / "databases").string());
        QString selected = QFileDialog::getSaveFileName(this, "Save Database As", startDir,
            "noobWarrior Database (*.nwdb)");
        if (!selected.isEmpty()) {
            if (!selected.endsWith(".nwdb", Qt::CaseInsensitive))
                selected += ".nwdb";
            mPathEditedManually = true;
            mPathEdit->setText(selected);
        }
    });

    connect(placeBrowse, &QPushButton::clicked, this, [this]() {
        QString path = QFileDialog::getOpenFileName(this, "Choose Place File", QString(),
            "Roblox Places (*.rbxl *.rbxlx);;All Files (*.*)");
        if (!path.isEmpty())
            SetInitialPlaceFile(path);
    });

    connect(imageBrowse, &QPushButton::clicked, this, [this]() {
        QString path = QFileDialog::getOpenFileName(this, "Choose Icon / Thumbnail", QString(),
            "Image Files (*.png *.jpg *.jpeg *.bmp *.gif)");
        if (!path.isEmpty()) {
            mImageEdit->setText(path);
            mAutoRenderCheck->setChecked(false);
        }
    });

    connect(mPlaceFileEdit, &QLineEdit::textChanged, this, [this](const QString &text) {
        const bool hasFile = !text.trimmed().isEmpty();
        mAutoRenderCheck->setEnabled(hasFile && mImageEdit->text().trimmed().isEmpty());
        mBackupAssetsCheck->setEnabled(hasFile);
        if (!hasFile)
            mBackupAssetsCheck->setChecked(false);
        emit completeChanged();
    });

    connect(mImageEdit, &QLineEdit::textChanged, this, [this](const QString &text) {
        const bool hasImg = !text.trimmed().isEmpty();
        const bool hasFile = !mPlaceFileEdit->text().trimmed().isEmpty();
        mAutoRenderCheck->setEnabled(hasFile && !hasImg);
        emit completeChanged();
    });
}

void EmuDbNewGameIntroPage::SetInitialPlaceFile(const QString &filePath) {
    mPlaceFileEdit->setText(filePath);
    if (mTitleEdit->text().trimmed().isEmpty() && !filePath.isEmpty()) {
        mTitleEdit->setText(QFileInfo(filePath).completeBaseName());
    }
}

void EmuDbNewGameIntroPage::UpdatePathFromTitle() {
    std::filesystem::path dir(gApp->GetCore()->GetUserDataDir() / "databases");
    QString fileName = mTitleEdit->text().trimmed().toLower().replace(" ", "_");
    fileName.remove(QRegularExpression("[\\\\/:*?\"<>|]"));
    if (fileName.isEmpty())
        fileName = "game";
    std::filesystem::path candidate = dir / (fileName.toStdString() + ".nwdb");
    // Avoid clobbering an existing file by appending a suffix if needed.
    int suffix = 2;
    std::error_code ec;
    while (std::filesystem::exists(candidate, ec) && suffix < 1000) {
        candidate = dir / (fileName.toStdString() + "_" + std::to_string(suffix++) + ".nwdb");
    }
    mPathEdit->setText(QString::fromStdString(candidate.string()));
}

bool EmuDbNewGameIntroPage::validatePage() {
    if (!isComplete())
        return false;
    if (!TemplatePage::validatePage())
        return false;

    auto *sdk = dynamic_cast<Sdk*>(wizard()->parent());
    if (sdk == nullptr) {
        gApp->GetCore()->Out("EmuDbNewGameIntroPage", "Failed to create project: Sdk is not a parent of wizard");
        return false;
    }

    const QString dbPath = mPathEdit->text().trimmed();
    auto *project = new EmuDbProject(dbPath.toStdString());
    if (project->Fail()) {
        QMessageBox::critical(this, "Cannot Create Project",
            QString("Failed to create the database.\nMessage received: \"%1\"").arg(project->GetFailMsg()));
        delete project;
        return false;
    }

    EmuDb *db = project->GetDb();
    const QString title = mTitleEdit->text().trimmed();
    const QString description = mDescriptionEdit->toPlainText();
    const QString placeFile = mPlaceFileEdit->text().trimmed();
    const QString imageFile = mImageEdit->text().trimmed();

    QString defaultAuthor = qgetenv("USER");
    if (defaultAuthor.isEmpty())
        defaultAuthor = qgetenv("USERNAME");

    db->SetTitle(title.toStdString());
    db->SetDescription(description.toStdString());
    db->SetAuthor(defaultAuthor.toStdString());
    db->SetVersion("1.0.0");

    if (!imageFile.isEmpty()) {
        std::ifstream file(imageFile.toStdString(), std::ios::binary);
        if (file.is_open()) {
            std::vector<unsigned char> buffer(
                (std::istreambuf_iterator<char>(file)),
                std::istreambuf_iterator<char>()
            );
            db->SetIcon(buffer);
        }
    }

    PlaceCreateSpec spec;
    spec.Name = title;
    spec.Description = description;
    spec.RbxlFilePath = placeFile;
    spec.CustomImagePath = imageFile;
    spec.AutoRenderThumbnail = mAutoRenderCheck->isEnabled() && mAutoRenderCheck->isChecked();

    std::string err;
    std::optional<GameCreateResult> created = GameBuilder::CreateGameInDb(db, spec, &err);
    if (!created.has_value()) {
        QMessageBox::critical(this, "Failed to Create Game",
            QString("The database was created, but setting up the game failed.\n%1").arg(QString::fromStdString(err)));
        delete project;
        return false;
    }

    // If we rendered a thumbnail and the user didn't pick a custom DB icon, reuse it as the DB icon too.
    if (imageFile.isEmpty() && spec.AutoRenderThumbnail) {
        std::vector<unsigned char> rendered = db->RetrieveImageData(ItemType::Asset, created->PlaceId);
        if (!rendered.empty())
            db->SetIcon(rendered);
    }

    project->Save();
    sdk->AddProject(project);

    if (mMountCheck->isChecked()) {
        sdk->MountProjectInEmulator(project);
    }

    if (mBackupAssetsCheck->isChecked() && !placeFile.isEmpty()) {
        Backup::ProcessOptions opts;
        opts.TargetSource = Backup::ItemSource::LocalFile;
        opts.TargetFilePath = placeFile.toStdString();
        opts.TargetItemType = ItemType::Asset;
        opts.DestinationType = Backup::DestinationType::Database;
        opts.Destination = db;
        opts.DownloadMetadata = true;
        opts.DownloadAutoGeneratedThumbnails = true;
        opts.ParseFilesAndBackupFoundAssets = true;
        opts.SetDestinationMetaFromTarget = false;

        auto *task = new BackupTask(gApp->GetCore(), std::move(opts), sdk);
        task->SetProject(project);
        task->Start();
    }

    return true;
}

bool EmuDbNewGameIntroPage::isComplete() const {
    const QString title = mTitleEdit->text().trimmed();
    const QString dbPath = mPathEdit->text().trimmed();
    if (title.isEmpty() || dbPath.isEmpty())
        return false;

    std::error_code ec;
    std::filesystem::path fsPath(dbPath.toStdString());
    if (std::filesystem::exists(fsPath, ec) || std::filesystem::is_directory(fsPath, ec))
        return false;

    const QString placePath = mPlaceFileEdit->text().trimmed();
    if (!placePath.isEmpty() && !std::filesystem::is_regular_file(std::filesystem::path(placePath.toStdString()), ec))
        return false;

    const QString imgPath = mImageEdit->text().trimmed();
    if (!imgPath.isEmpty() && !std::filesystem::is_regular_file(std::filesystem::path(imgPath.toStdString()), ec))
        return false;

    return true;
}

int EmuDbNewGameIntroPage::nextId() const {
    return -1;
}

QString EmuDbNewGameIntroPage::GetName() {
    return "New Game";
}

QString EmuDbNewGameIntroPage::GetDescription() {
    return "Creates a ready-to-play game database from a Roblox place file (.rbxl / .rbxlx) in one step.\n\n"
           "Automatically sets up the Universe, Start Place, thumbnail, and optionally mounts the database so you can host it right away.";
}

QIcon EmuDbNewGameIntroPage::GetIcon() {
    // return QIcon(":/images/db_backupgame_96x96.png");
    return FluentIcon("games");
}
