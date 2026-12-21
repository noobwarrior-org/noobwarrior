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
// File: GameCreator.cpp
// Description: Shared helpers and dialog for creating a playable Game (Universe + Start Place) in an EmuDb.
#include "GameCreator.h"
#include "Application.h"
#include "Sdk/Sdk.h"
#include "Sdk/ChangeHistory.h"
#include "Sdk/Backup/BackupTask.h"
#include "Sdk/Project/EmuDb/EmuDbProject.h"

#include <NoobWarrior/Backup.h>
#include <NoobWarrior/Roblox/Api/Asset.h>
#include <NoobWarrior/Roblox/Api/Gear.h>
#include <NoobWarrior/Roblox/Api/Universe.h>

#include <QApplication>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QVBoxLayout>

#include <filesystem>
#include <random>

using namespace NoobWarrior;

int64_t GameBuilder::GenerateUniqueItemId(EmuDb *db, ItemType type) {
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<int64_t> distrib(1, 2147483647);

    for (int attempt = 0; attempt < 64; attempt++) {
        int64_t id = distrib(gen);
        if (db == nullptr || !db->DoesItemExist(type, id))
            return id;
    }
    return distrib(gen);
}

std::optional<int64_t> GameBuilder::CreateImageAssetFromFile(EmuDb *db, const QString &filePath, std::string *errorOut) {
    if (db == nullptr) {
        if (errorOut) *errorOut = "Database is null.";
        return std::nullopt;
    }
    std::filesystem::path stdFilePath(filePath.toStdString());
    std::error_code ec;
    if (!std::filesystem::is_regular_file(stdFilePath, ec)) {
        if (errorOut) *errorOut = "Image file could not be found.";
        return std::nullopt;
    }

    int64_t id = GenerateUniqueItemId(db, ItemType::Asset);
    const int64_t now = QDateTime::currentSecsSinceEpoch();
    QString assetName = QFileInfo(filePath).completeBaseName();
    if (assetName.isEmpty())
        assetName = "ImageAsset";

    SqlDb::Response addRes = db->AddItem(ItemType::Asset, {
        {"Id", id},
        {"Name", assetName.toStdString()},
        {"Created", now},
        {"Updated", now},
        {"Type", static_cast<int>(Roblox::AssetType::Image)}
    });
    if (addRes != SqlDb::Response::Success) {
        if (errorOut) *errorOut = db->GetLastErrorMsg();
        return std::nullopt;
    }

    std::string hash;
    SqlDb::Response blobRes = db->AddBlob(stdFilePath, &hash);
    if (blobRes != SqlDb::Response::Success && blobRes != SqlDb::Response::DidNothing) {
        if (errorOut) *errorOut = "Could not add image blob to the database.";
        return std::nullopt;
    }
    SqlDb::Response attachRes = db->AttachBlobHashToAsset(id, 1, hash);
    if (attachRes != SqlDb::Response::Success) {
        if (errorOut) *errorOut = "Could not attach image blob to the image asset.";
        return std::nullopt;
    }
    db->MarkDirty();
    return id;
}

std::optional<int64_t> GameBuilder::CreatePlaceAsset(EmuDb *db, const PlaceCreateSpec &spec, std::string *errorOut) {
    if (db == nullptr) {
        if (errorOut) *errorOut = "Database is null.";
        return std::nullopt;
    }
    QString trimmedName = spec.Name.trimmed();
    if (trimmedName.isEmpty()) {
        if (errorOut) *errorOut = "Place name cannot be empty.";
        return std::nullopt;
    }

    int64_t imageId = 0;
    if (!spec.CustomImagePath.trimmed().isEmpty()) {
        std::optional<int64_t> createdImg = CreateImageAssetFromFile(db, spec.CustomImagePath.trimmed(), errorOut);
        if (!createdImg.has_value())
            return std::nullopt;
        imageId = *createdImg;
    }

    const int64_t placeId = GenerateUniqueItemId(db, ItemType::Asset);
    const int64_t now = QDateTime::currentSecsSinceEpoch();

    Statement stmt = db->PrepareStatement(R"(
        INSERT INTO Asset (Id, Name, Description, Created, Updated, ImageId, Type, Public, MinimumMembershipLevel, ContentRatingTypeId)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?);
    )");
    stmt.Bind(1, placeId);
    stmt.Bind(2, trimmedName.toStdString());
    stmt.Bind(3, spec.Description.toStdString());
    stmt.Bind(4, now);
    stmt.Bind(5, now);
    stmt.Bind(6, imageId);
    stmt.Bind(7, static_cast<int>(Roblox::AssetType::Place));
    stmt.Bind(8, true);
    stmt.Bind(9, 0);
    stmt.Bind(10, 0);
    if (stmt.Step() != SQLITE_DONE) {
        if (errorOut) *errorOut = db->GetLastErrorMsg();
        return std::nullopt;
    }

    Statement attrStmt = db->PrepareStatement(R"(
        INSERT OR REPLACE INTO AssetPlaceAttributes (Id, MaxPlayers, AllowDirectAccess, GearGenrePermission)
        VALUES (?, ?, ?, ?);
    )");
    attrStmt.Bind(1, placeId);
    attrStmt.Bind(2, spec.MaxPlayers > 0 ? spec.MaxPlayers : static_cast<int64_t>(16));
    attrStmt.Bind(3, false);
    attrStmt.Bind(4, static_cast<int>(Roblox::GearGenreSetting::AllGenres));
    if (attrStmt.Step() != SQLITE_DONE) {
        if (errorOut) *errorOut = db->GetLastErrorMsg();
        return std::nullopt;
    }

    if (imageId != 0) {
        db->AddThumbnailToPlace(placeId, imageId);
    }

    if (!spec.RbxlFilePath.trimmed().isEmpty()) {
        std::filesystem::path fsPath(spec.RbxlFilePath.trimmed().toStdString());
        std::string hash;
        SqlDb::Response blobRes = db->AddBlob(fsPath, &hash);
        if (blobRes != SqlDb::Response::Success && blobRes != SqlDb::Response::DidNothing) {
            if (errorOut) *errorOut = "Could not add place file to the database.";
            return std::nullopt;
        }
        SqlDb::Response attachRes = db->AttachBlobHashToAsset(placeId, 1, hash);
        if (attachRes != SqlDb::Response::Success) {
            if (errorOut) *errorOut = "Could not attach place file to the Place asset.";
            return std::nullopt;
        }

        if (spec.AutoRenderThumbnail && imageId == 0) {
            QApplication::setOverrideCursor(Qt::WaitCursor);
            db->RenderThumbnailForAsset(placeId);
            QApplication::restoreOverrideCursor();
        }
    }

    db->MarkDirty();
    return placeId;
}

std::optional<GameCreateResult> GameBuilder::CreateGameInDb(EmuDb *db, const PlaceCreateSpec &spec, std::string *errorOut) {
    std::optional<int64_t> placeId = CreatePlaceAsset(db, spec, errorOut);
    if (!placeId.has_value())
        return std::nullopt;

    const int64_t universeId = GenerateUniqueItemId(db, ItemType::Universe);
    const int64_t now = QDateTime::currentSecsSinceEpoch();

    Statement univStmt = db->PrepareStatement(R"(
        INSERT INTO Universe (Id, Name, Created, Updated, StartPlaceId, UserId, GroupId, Active, Visits)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?);
    )");
    univStmt.Bind(1, universeId);
    univStmt.Bind(2, spec.Name.trimmed().toStdString());
    univStmt.Bind(3, now);
    univStmt.Bind(4, now);
    univStmt.Bind(5, *placeId);
    univStmt.Bind(6, static_cast<int64_t>(0));
    univStmt.Bind(7, static_cast<int64_t>(0));
    univStmt.Bind(8, true);
    univStmt.Bind(9, static_cast<int64_t>(0));
    if (univStmt.Step() != SQLITE_DONE) {
        if (errorOut) *errorOut = db->GetLastErrorMsg();
        return std::nullopt;
    }

    Statement miscStmt = db->PrepareStatement(R"(
        INSERT OR REPLACE INTO UniverseMisc
            (Id, Genre, Subgenre, AvatarType, AccessType, PaymentType, AllowPrivateServers, AllowDirectAccessToPlaces, AgeRating, SupportedDevices, VoiceChatEnabled)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);
    )");
    miscStmt.Bind(1, universeId);
    miscStmt.Bind(2, 0);
    miscStmt.Bind(3, 0);
    miscStmt.Bind(4, static_cast<int>(Roblox::UniverseAvatarType::PlayerChoice));
    miscStmt.Bind(5, 0);
    miscStmt.Bind(6, 0);
    miscStmt.Bind(7, false);
    miscStmt.Bind(8, false);
    miscStmt.Bind(9, 0);
    miscStmt.Bind(10, std::string("Computer,Phone,Tablet,Console"));
    miscStmt.Bind(11, true);
    if (miscStmt.Step() != SQLITE_DONE) {
        if (errorOut) *errorOut = db->GetLastErrorMsg();
        return std::nullopt;
    }

    SqlDb::Response linkRes = db->AddPlaceToUniverse(universeId, *placeId);
    if (linkRes != SqlDb::Response::Success && linkRes != SqlDb::Response::DidNothing) {
        if (errorOut) *errorOut = db->GetLastErrorMsg();
        return std::nullopt;
    }

    db->MarkDirty();
    return GameCreateResult { universeId, *placeId };
}

AddGameDialog::AddGameDialog(EmuDb *db, Sdk *sdk, const QString &initialRbxlPath, QWidget *parent)
    : QDialog(parent), mDb(db), mSdk(sdk)
{
    setWindowTitle("Add Game");
    setMinimumWidth(480);

    auto *mainLayout = new QVBoxLayout(this);

    auto *introLabel = new QLabel(
        "Creates a Universe and its Start Place together, attaches your place file, and sets up a thumbnail.", this);
    introLabel->setWordWrap(true);
    introLabel->setForegroundRole(QPalette::PlaceholderText);
    mainLayout->addWidget(introLabel);

    auto *form = new QFormLayout();
    mainLayout->addLayout(form);

    mNameEdit = new QLineEdit(this);
    mNameEdit->setPlaceholderText("My Cool Game");
    mNameEdit->setClearButtonEnabled(true);
    form->addRow("Game Name", mNameEdit);

    mDescriptionEdit = new QPlainTextEdit(this);
    mDescriptionEdit->setPlaceholderText("Optional description shown when hosting or browsing this game.");
    mDescriptionEdit->setMaximumHeight(84);
    form->addRow("Description", mDescriptionEdit);

    auto *rbxlRow = new QHBoxLayout();
    mRbxlPathEdit = new QLineEdit(this);
    mRbxlPathEdit->setPlaceholderText("Path to a .rbxl or .rbxlx file (optional)");
    mRbxlPathEdit->setClearButtonEnabled(true);
    auto *rbxlBrowse = new QPushButton("Browse...", this);
    rbxlRow->addWidget(mRbxlPathEdit, 1);
    rbxlRow->addWidget(rbxlBrowse);
    form->addRow("Place File", rbxlRow);

    auto *imgRow = new QHBoxLayout();
    mImagePathEdit = new QLineEdit(this);
    mImagePathEdit->setPlaceholderText("Optional custom icon / thumbnail image");
    mImagePathEdit->setClearButtonEnabled(true);
    auto *imgBrowse = new QPushButton("Browse...", this);
    imgRow->addWidget(mImagePathEdit, 1);
    imgRow->addWidget(imgBrowse);
    form->addRow("Thumbnail Image", imgRow);

    mAutoRenderCheck = new QCheckBox("Render thumbnail automatically from the place file", this);
    mAutoRenderCheck->setChecked(true);
    form->addRow("", mAutoRenderCheck);

    mBackupAssetsCheck = new QCheckBox("Scan place file and back up referenced Roblox assets", this);
    mBackupAssetsCheck->setChecked(false);
    mBackupAssetsCheck->setToolTip(
        "Downloads meshes, decals, sounds, and other Roblox assets referenced inside the .rbxl file into this database.");
    form->addRow("", mBackupAssetsCheck);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    mCreateButton = buttons->addButton("Create Game", QDialogButtonBox::AcceptRole);
    mainLayout->addWidget(buttons);

    connect(rbxlBrowse, &QPushButton::clicked, this, [this]() {
        QString path = QFileDialog::getOpenFileName(this, "Choose Place File", QString(),
            "Roblox Places (*.rbxl *.rbxlx);;All Files (*.*)");
        if (!path.isEmpty()) {
            mRbxlPathEdit->setText(path);
            if (mNameEdit->text().trimmed().isEmpty())
                mNameEdit->setText(QFileInfo(path).completeBaseName());
        }
    });

    connect(imgBrowse, &QPushButton::clicked, this, [this]() {
        QString path = QFileDialog::getOpenFileName(this, "Choose Thumbnail Image", QString(),
            "Image Files (*.png *.jpg *.jpeg *.bmp *.gif)");
        if (!path.isEmpty()) {
            mImagePathEdit->setText(path);
            mAutoRenderCheck->setChecked(false);
        }
    });

    connect(mNameEdit, &QLineEdit::textChanged, this, &AddGameDialog::UpdateCreateEnabled);
    connect(mRbxlPathEdit, &QLineEdit::textChanged, this, [this](const QString &text) {
        const bool hasFile = !text.trimmed().isEmpty();
        mAutoRenderCheck->setEnabled(hasFile && mImagePathEdit->text().trimmed().isEmpty());
        mBackupAssetsCheck->setEnabled(hasFile);
        if (!hasFile)
            mBackupAssetsCheck->setChecked(false);
    });
    connect(mImagePathEdit, &QLineEdit::textChanged, this, [this](const QString &text) {
        const bool hasImg = !text.trimmed().isEmpty();
        const bool hasFile = !mRbxlPathEdit->text().trimmed().isEmpty();
        mAutoRenderCheck->setEnabled(hasFile && !hasImg);
    });

    connect(mCreateButton, &QPushButton::clicked, this, &AddGameDialog::OnCreate);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    if (!initialRbxlPath.isEmpty()) {
        mRbxlPathEdit->setText(initialRbxlPath);
        mNameEdit->setText(QFileInfo(initialRbxlPath).completeBaseName());
    }
    const bool hasFile = !mRbxlPathEdit->text().trimmed().isEmpty();
    mAutoRenderCheck->setEnabled(hasFile);
    mBackupAssetsCheck->setEnabled(hasFile);
    UpdateCreateEnabled();
}

void AddGameDialog::UpdateCreateEnabled() {
    mCreateButton->setEnabled(!mNameEdit->text().trimmed().isEmpty());
}

void AddGameDialog::OnCreate() {
    QString rbxlPath = mRbxlPathEdit->text().trimmed();
    if (!rbxlPath.isEmpty()) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(std::filesystem::path(rbxlPath.toStdString()), ec)) {
            QMessageBox::warning(this, "Place File Not Found",
                QString("The place file \"%1\" could not be found.").arg(rbxlPath));
            return;
        }
    }

    QString imgPath = mImagePathEdit->text().trimmed();
    if (!imgPath.isEmpty()) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(std::filesystem::path(imgPath.toStdString()), ec)) {
            QMessageBox::warning(this, "Image File Not Found",
                QString("The thumbnail image \"%1\" could not be found.").arg(imgPath));
            return;
        }
    }

    PlaceCreateSpec spec;
    spec.Name = mNameEdit->text().trimmed();
    spec.Description = mDescriptionEdit->toPlainText();
    spec.RbxlFilePath = rbxlPath;
    spec.CustomImagePath = imgPath;
    spec.AutoRenderThumbnail = mAutoRenderCheck->isEnabled() && mAutoRenderCheck->isChecked();

    std::string err;
    std::optional<GameCreateResult> created = GameBuilder::CreateGameInDb(mDb, spec, &err);
    if (!created.has_value()) {
        QMessageBox::critical(this, "Failed to Create Game",
            QString("Could not create the game in this database.\n%1").arg(QString::fromStdString(err)));
        return;
    }

    if (mSdk != nullptr) {
        if (ChangeHistory *history = mSdk->FindChangeHistoryForDb(mDb)) {
            EmuDb::ItemSnapshot placeSnap, univSnap;
            const bool hasPlace = mDb->ExportItem(ItemType::Asset, created->PlaceId, &placeSnap) == SqlDb::Response::Success;
            const bool hasUniv = mDb->ExportItem(ItemType::Universe, created->UniverseId, &univSnap) == SqlDb::Response::Success;
            if (hasPlace && hasUniv) {
                EmuDb *db = mDb;
                const int64_t placeId = created->PlaceId;
                const int64_t universeId = created->UniverseId;
                history->Record("Add Game",
                    [db, universeId, placeId]() {
                        bool ok1 = db->DeleteItem(ItemType::Universe, universeId) == SqlDb::Response::Success;
                        bool ok2 = db->DeleteItem(ItemType::Asset, placeId) == SqlDb::Response::Success;
                        return ok1 && ok2;
                    },
                    [db, placeSnap, univSnap]() {
                        bool ok1 = db->ImportItem(placeSnap, true) == SqlDb::Response::Success;
                        bool ok2 = db->ImportItem(univSnap, true) == SqlDb::Response::Success;
                        return ok1 && ok2;
                    });
            }
        }

        if (mBackupAssetsCheck->isChecked() && !rbxlPath.isEmpty()) {
            auto *dbProj = dynamic_cast<EmuDbProject*>(mSdk->GetFocusedProject());
            if (dbProj != nullptr && dbProj->GetDb() == mDb && !dbProj->IsShared()) {
                Backup::ProcessOptions opts;
                opts.TargetSource = Backup::ItemSource::LocalFile;
                opts.TargetFilePath = rbxlPath.toStdString();
                opts.TargetItemType = ItemType::Asset;
                opts.DestinationType = Backup::DestinationType::Database;
                opts.Destination = mDb;
                opts.DownloadMetadata = true;
                opts.DownloadAutoGeneratedThumbnails = true;
                opts.ParseFilesAndBackupFoundAssets = true;
                opts.SetDestinationMetaFromTarget = false;

                auto *task = new BackupTask(gApp->GetCore(), std::move(opts), mSdk);
                task->SetProject(dbProj);
                task->Start();
            }
        }
    }

    mResult = created;
    accept();
}
