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
// File: ItemDialog.cpp
// Started by: Hattozo
// Started on: 2/8/2026
// Description: Dialog window that allows you to edit or create an item.
#include "ItemDialog.h"
#include <QTimeZone>
#include "ItemOpenSaveDialog.h"
#include "NoobWarrior/EmuDb/ItemType.h"
#include "Sdk/CreatorInfoWidget.h"
#include "Sdk/GameCreator.h"

#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>

#include <random>
#include <set>
#include <format>

#include <NoobWarrior/Engine.h>
#include "Application.h"

#include <QRegularExpressionValidator>

using namespace NoobWarrior;

static QPixmap RoundedThumbnail(const QPixmap &source) {
    const QPixmap scaled = source.scaled(128, 128, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QPixmap rounded(scaled.size());
    rounded.fill(Qt::transparent);
    QPainter painter(&rounded);
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath path;
    path.addRoundedRect(QRectF(rounded.rect()).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
    painter.setClipPath(path);
    painter.drawPixmap(0, 0, scaled);
    painter.setClipping(false);
    painter.setPen(QPen(QColor(255, 255, 255, 40), 1));
    painter.drawPath(path);
    return rounded;
}

ItemDialog::ItemDialog(EmuDb* db, ItemType type, std::optional<int64_t> id, QWidget *parent) :
    QDialog(parent),
    mDb(db),
    mType(type),
    mId(id),
    mAsset_AssetTypeInput(nullptr)
{
    setWindowTitle("Item Editor");
    RegenWidgets();
}

Sdk* ItemDialog::FindSdk() {
    for (QWidget *cur = this; cur != nullptr; cur = cur->parentWidget()) {
        if (auto *sdk = dynamic_cast<Sdk*>(cur))
            return sdk;
    }
    return nullptr;
}

void ItemDialog::SetInitialAssetType(Roblox::AssetType type) {
    if (mType != ItemType::Asset || mAsset_AssetCategoryInput == nullptr || mAsset_AssetTypeInput == nullptr)
        return;

    const int categoryIdx = MapAssetTypeToCategory(type) == AssetCategory::AvatarItem ? 1 : 0;
    if (mAsset_AssetCategoryInput->currentIndex() != categoryIdx)
        mAsset_AssetCategoryInput->setCurrentIndex(categoryIdx);

    int index = mAsset_AssetTypeInput->findData(QVariant::fromValue(type));
    if (index != -1)
        mAsset_AssetTypeInput->setCurrentIndex(index);
}

void ItemDialog::AddInitialDataFile(const QString &filePath) {
    if (mType != ItemType::Asset || filePath.isEmpty())
        return;
    Asset_AddDataFile(filePath);
}

void ItemDialog::SetSuppressUniverseLink(bool suppress) {
    mSuppressUniverseLink = suppress;
    if (mAsset_Place_UniverseCombo != nullptr) {
        if (suppress) {
            int noneIdx = mAsset_Place_UniverseCombo->findData(QVariant::fromValue<qlonglong>(0));
            if (noneIdx != -1)
                mAsset_Place_UniverseCombo->setCurrentIndex(noneIdx);
            mAsset_Place_UniverseCombo->setEnabled(false);
        } else {
            mAsset_Place_UniverseCombo->setEnabled(true);
        }
    }
}

void ItemDialog::RegenWidgets() {
    auto *db = GetDatabase();
    if (db == nullptr) {
        QMessageBox::critical(this, "Error", "Database is null");
        close();
        return;
    }

    auto *sdk = dynamic_cast<Sdk*>(this->parent());

    std::string tableName = GetTableNameFromItemType(mType);
    setWindowTitle(tr("Configure %1").arg(QString::fromStdString(tableName)));

    qDeleteAll(findChildren<QWidget*>("", Qt::FindDirectChildrenOnly));
    mSectionHeaders.clear();
    mAsset_PreviewHeader = nullptr;

    // Root layout: a body row (sidebar + scrollable content) above a fixed button box.
    mRootLayout = new QVBoxLayout(this);
    mLayout = new QHBoxLayout();
    mRootLayout->addLayout(mLayout, 1);

    mSidebarLayout = new QVBoxLayout();
    mLayout->addLayout(mSidebarLayout);

    mContentLayout = new QFormLayout();
    mContentLayout->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    mContentLayout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    mContentLayout->setHorizontalSpacing(14);
    mContentLayout->setVerticalSpacing(6);
    mContentLayout->setContentsMargins(14, 6, 14, 6);

    // Editors can get quite tall (a Place asset in particular), so keep the form scrollable
    // while the icon sidebar and the Save/Cancel buttons stay pinned in place.
    auto *contentWidget = new QWidget();
    contentWidget->setLayout(mContentLayout);
    auto *scrollArea = new QScrollArea();
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scrollArea->setWidget(contentWidget);
    mScrollArea = scrollArea;
    mLayout->addWidget(scrollArea, 1);

    ////////////////////////////////////////////////////////////////////////
    /// icon
    ////////////////////////////////////////////////////////////////////////
    mIcon = new QLabel();
    mIcon->setAlignment(Qt::AlignLeft);
    mSidebarLayout->addWidget(mIcon);
    // mSidebarLayout->addStretch();

    std::vector<unsigned char> data;

    QImage image;

    if (mId.has_value())
        data = std::move(db->RetrieveImageData(mType, mId.has_value() ? mId.value() : -1));
    else
        data.assign(g_icon_content_deleted, g_icon_content_deleted + g_icon_content_deleted_size);

    image.loadFromData(data);
    mIcon->setPixmap(RoundedThumbnail(QPixmap::fromImage(image)));

    mHeaderName = new QLabel();
    QFont nameFont = mHeaderName->font();
    nameFont.setPointSizeF(nameFont.pointSizeF() + 3);
    nameFont.setBold(true);
    mHeaderName->setFont(nameFont);
    mHeaderName->setWordWrap(true);
    mHeaderName->setMaximumWidth(150);
    mSidebarLayout->addWidget(mHeaderName);

    mHeaderSubtitle = new QLabel();
    mHeaderSubtitle->setForegroundRole(QPalette::PlaceholderText);
    mSidebarLayout->addWidget(mHeaderSubtitle);
    mSidebarLayout->addSpacing(6);

    mUploadImageButton = new QPushButton("Upload Image");
    mUseExistingImageButton = new QPushButton("Use Existing Image");
    mSidebarLayout->addWidget(mUploadImageButton);
    mSidebarLayout->addWidget(mUseExistingImageButton);

    connect(mUploadImageButton, &QPushButton::clicked, [this]() {
        QString filePath = QFileDialog::getOpenFileName(
            this,
            "Change Icon",
            QString(),
            "Image File (*.png *.jpg *.jpeg *.bmp *.gif)"
        );
        if (!filePath.isEmpty()) {
            std::optional<int64_t> id = CreateImageAssetFromFile(filePath);
            if (!id.has_value())
                return;

            mImageIdInput->setText(QString::number(id.value()));

            QImage newImage(filePath);
            QPixmap newPixmap = QPixmap::fromImage(newImage);
            mIcon->setPixmap(RoundedThumbnail(newPixmap));
        }
    });

    connect(mUseExistingImageButton, &QPushButton::clicked, [this]() {
        std::optional<int64_t> id = ItemOpenSaveDialog::GetOpenId(this, GetDatabase(), ItemType::Asset, Roblox::AssetType::Image, true);
        if (id.has_value()) {
            mImageIdInput->setText(QString::number(id.value()));

            std::vector<unsigned char> data = GetDatabase()->RetrieveImageData(ItemType::Asset, id.value());
            QImage image;
            if (image.loadFromData(data))
                mIcon->setPixmap(RoundedThumbnail(QPixmap::fromImage(image)));
        }
    });

    // These types either don't have an ImageId column (Bundle, Outfit, Universe, User) or
    // manage their icon through a dedicated widget (Asset's Place thumbnails), so the generic
    // sidebar image controls don't apply to them.
    bool hasSidebarImage = !(mType == ItemType::Asset || mType == ItemType::Bundle ||
        mType == ItemType::Outfit || mType == ItemType::Universe || mType == ItemType::User);
    mUploadImageButton->setVisible(hasSidebarImage);
    mUseExistingImageButton->setVisible(hasSidebarImage);

    mSidebarLayout->addSpacing(6);
    mSectionList = new QListWidget();
    mSectionList->setFrameShape(QFrame::NoFrame);
    mSectionList->setFixedWidth(150);
    mSidebarLayout->addWidget(mSectionList, 1);
    connect(mSectionList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        const auto index = static_cast<size_t>(item->data(Qt::UserRole).toInt());
        if (index < mSectionHeaders.size() && mSectionHeaders[index] != nullptr)
            mScrollArea->verticalScrollBar()->setValue(mSectionHeaders[index]->y());
    });

    AddSectionHeader("General");

    mIdInput = new QLineEdit(QString::number(GameBuilder::GenerateUniqueItemId(db, mType)));
    mIdInput->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9]*"), mIdInput));
    mContentLayout->addRow("Id", mIdInput);

    mImageIdInput = new QLineEdit("0");
    mImageIdInput->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9]*"), mImageIdInput));
    mContentLayout->addRow("Image Id", mImageIdInput);
    mContentLayout->setRowVisible(mImageIdInput, hasSidebarImage);

    mNameInput = new QLineEdit();
    mNameInput->setPlaceholderText("Cool Name");
    mContentLayout->addRow("Name", mNameInput);

    if (mId.has_value()) {
        // deserialization
        Statement stmt = db->PrepareStatement(std::format("SELECT Id, Name FROM \"{}\" WHERE Id = ?;", GetTableNameFromItemType(mType)));
        stmt.Bind(1, mId.value());
        int stepResult = stmt.Step();
        if (stepResult == SQLITE_ROW) {
            int64_t id = stmt.GetInt64FromColumnIndex(0);
            std::string name = stmt.GetStringFromColumnIndex(1);

            mIdInput->setText(QString::number(id));
            mNameInput->setText(QString::fromStdString(name));
        } else {
            QMessageBox::critical(this, "Cannot Retrieve Item", QString("Selecting columns from the table failed.\nLast error message: %1").arg(QString::fromStdString(db->GetLastErrorMsg())), QMessageBox::Ok);
        }
    }

    mAsset_CreatedUniverseId = std::nullopt;
    switch (mType) {
    default:
        QMessageBox::warning(
            this,
            "Warning",
            "The item type you are trying to configure does not have a custom implementation for this screen. Your changes will not be saved."
        );
        break;
    case ItemType::Asset:
        Asset_AddFields();
        break;
    case ItemType::Badge:
        Badge_AddFields();
        break;
    case ItemType::Bundle:
        Bundle_AddFields();
        break;
    case ItemType::DevProduct:
        DevProduct_AddFields();
        break;
    case ItemType::Group:
        Group_AddFields();
        break;
    case ItemType::Outfit:
        Outfit_AddFields();
        break;
    case ItemType::Pass:
        Pass_AddFields();
        break;
    case ItemType::Set:
        Set_AddFields();
        break;
    case ItemType::Universe:
        Universe_AddFields();
        break;
    case ItemType::User:
        User_AddFields();
        break;
    }

    const auto updateName = [this](const QString &name) { mHeaderName->setText(name.isEmpty() ? tr("Untitled") : name); };
    updateName(mNameInput->text());
    connect(mNameInput, &QLineEdit::textChanged, mHeaderName, updateName);
    const QString typeName = QString::fromStdString(tableName);
    const auto updateSubtitle = [this, typeName](const QString &id) {
        mHeaderSubtitle->setText(id.isEmpty() ? typeName : QString("%1 %2 %3").arg(typeName, QChar(0x00B7), id));
    };
    updateSubtitle(mIdInput->text());
    connect(mIdInput, &QLineEdit::textChanged, mHeaderSubtitle, updateSubtitle);
    RebuildSectionList();

    auto *divider = new QFrame(this);
    divider->setFrameShape(QFrame::HLine);
    mRootLayout->addWidget(divider);

    mButtonBox = new QDialogButtonBox(QDialogButtonBox::Cancel | QDialogButtonBox::Save, this);
    mButtonBox->setContentsMargins(14, 4, 14, 8);
    mRootLayout->addWidget(mButtonBox);

    connect(mButtonBox, &QDialogButtonBox::accepted, this, &ItemDialog::OnSave);

    connect(mButtonBox, &QDialogButtonBox::rejected, this, [&]() {
        close();
    });

    setMinimumWidth(680);
    resize(760, 760);
}

void ItemDialog::OnSave() {
    auto *db = GetDatabase();
    std::string tableName = GetTableNameFromItemType(mType);

    if (mNameInput->text().isEmpty()) {
        QMessageBox::critical(
            this,
            "Cannot Save Changes",
            "Please enter a name that is not empty."
        );
        return;
    }

    bool ok;
    int64_t newId = mIdInput->text().toLongLong(&ok);
    if (!ok) {
        QMessageBox::critical(this, "Cannot Save", "ID is not a valid number.");
        return;
    }
    int64_t oldId = mId.has_value() ? mId.value() : newId;
    bool idChanged = mId.has_value() && newId != oldId;

    EmuDb::ItemSnapshot beforeSnap;
    const bool hasBeforeSnap = mId.has_value()
        && db->ExportItem(mType, oldId, &beforeSnap) == SqlDb::Response::Success;

    if (idChanged) {
        Statement checkStmt = db->PrepareStatement(std::format("SELECT COUNT(*) FROM \"{}\" WHERE Id = ?;", tableName));
        checkStmt.Bind(1, newId);
        if (checkStmt.Step() == SQLITE_ROW && checkStmt.GetIntFromColumnIndex(0) > 0) {
            QMessageBox::critical(this, "Cannot Save",
                QString("An item with ID %1 already exists.").arg(newId));
            return;
        }

        Statement renameStmt = db->PrepareStatement(std::format("UPDATE \"{}\" SET Id = ? WHERE Id = ?;", tableName));
        renameStmt.Bind(1, newId);
        renameStmt.Bind(2, oldId);
        if (renameStmt.Step() != SQLITE_DONE) {
            QMessageBox::critical(this, "Cannot Save",
                QString("Failed to change ID.\nLast error: %1")
                    .arg(QString::fromStdString(db->GetLastErrorMsg())));
            return;
        }
    }

    mAsset_CreatedUniverseId = std::nullopt;
    switch (mType) {
    default:
        QMessageBox::warning(
            this,
            "Cannot Save Changes",
            "No save implementation has been made for this item type. Your changes have not been saved."
        );
        return;
    case ItemType::Asset:
        if (!Asset_OnSave()) return;
        break;
    case ItemType::Badge:
        if (!Badge_OnSave()) return;
        break;
    case ItemType::Bundle:
        if (!Bundle_OnSave()) return;
        break;
    case ItemType::DevProduct:
        if (!DevProduct_OnSave()) return;
        break;
    case ItemType::Group:
        if (!Group_OnSave()) return;
        break;
    case ItemType::Outfit:
        if (!Outfit_OnSave()) return;
        break;
    case ItemType::Pass:
        if (!Pass_OnSave()) return;
        break;
    case ItemType::Set:
        if (!Set_OnSave()) return;
        break;
    case ItemType::Universe:
        if (!Universe_OnSave()) return;
        break;
    case ItemType::User:
        if (!User_OnSave()) return;
        break;
    }
    
    db->MarkDirty();
    mSavedId = newId;

    Sdk* sdk = FindSdk();
    ChangeHistory *history = sdk != nullptr ? sdk->FindChangeHistoryForDb(db) : nullptr;
    if (history != nullptr) {
        EmuDb::ItemSnapshot afterSnap;
        if (db->ExportItem(mType, newId, &afterSnap) == SqlDb::Response::Success) {
            const ItemType itemType = mType;
            const std::optional<int64_t> createdUniverseId = mAsset_CreatedUniverseId;
            EmuDb::ItemSnapshot createdUniverseSnap;
            const bool hasCreatedUniverseSnap = createdUniverseId.has_value()
                && db->ExportItem(ItemType::Universe, *createdUniverseId, &createdUniverseSnap) == SqlDb::Response::Success;

            history->Record(mId.has_value() ? "Edit Item" : "Insert Item",
                [db, itemType, hasBeforeSnap, beforeSnap, idChanged, newId, createdUniverseId, hasCreatedUniverseSnap]() {
                    if (hasCreatedUniverseSnap && createdUniverseId.has_value())
                        db->DeleteItem(ItemType::Universe, *createdUniverseId);
                    if (!hasBeforeSnap)
                        return db->DeleteItem(itemType, newId) == SqlDb::Response::Success;
                    if (idChanged)
                        db->DeleteItem(itemType, newId);
                    return db->ImportItem(beforeSnap, true) == SqlDb::Response::Success;
                },
                [db, itemType, idChanged, oldId, afterSnap, hasCreatedUniverseSnap, createdUniverseSnap]() {
                    if (idChanged)
                        db->DeleteItem(itemType, oldId);
                    bool ok = db->ImportItem(afterSnap, true) == SqlDb::Response::Success;
                    if (ok && hasCreatedUniverseSnap)
                        ok = db->ImportItem(createdUniverseSnap, true) == SqlDb::Response::Success;
                    return ok;
                });
        }
    }

    accept();

    if (sdk != nullptr) {
        sdk->Refresh(true);
    }
}

QLabel *ItemDialog::AddSectionHeader(const QString &title) {
    auto *header = new QLabel(title);
    header->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    header->setStyleSheet(
        "font-size: 14px;"
        "font-weight: 600;"
        "padding: 12px 0 2px 0;"
    );
    mContentLayout->addRow(header);
    mSectionHeaders.emplace_back(header);
    return header;
}

void ItemDialog::RebuildSectionList() {
    if (mAsset_PreviewHeader != nullptr && mAsset_MediaFrame != nullptr)
        mContentLayout->setRowVisible(mAsset_PreviewHeader, !mAsset_MediaFrame->isHidden());
    if (mSectionList == nullptr)
        return;
    mSectionList->clear();
    for (size_t i = 0; i < mSectionHeaders.size(); i++) {
        QLabel *header = mSectionHeaders[i];
        if (header == nullptr || header->isHidden())
            continue;
        auto *item = new QListWidgetItem(header->text(), mSectionList);
        item->setData(Qt::UserRole, static_cast<int>(i));
    }
}

void ItemDialog::AddOwnedItemFields() {
    auto *db = GetDatabase();

    AddSectionHeader("Details");

    mOwned_DescriptionInput = new QPlainTextEdit();
    mOwned_DescriptionInput->setPlaceholderText("Describe your item here");
    mOwned_DescriptionInput->setMinimumHeight(96);
    mContentLayout->addRow("Description", mOwned_DescriptionInput);

    mOwned_CreatedInput = new QDateTimeEdit();
    mOwned_CreatedInput->setDateTime(QDateTime::currentDateTime());
    mContentLayout->addRow("Created", mOwned_CreatedInput);

    mOwned_UpdatedInput = new QDateTimeEdit();
    mOwned_UpdatedInput->setDateTime(QDateTime::currentDateTime());
    mContentLayout->addRow("Updated", mOwned_UpdatedInput);

    mOwned_CreatorInfoWidget = new CreatorInfoWidget();
    mContentLayout->addRow("Creator", mOwned_CreatorInfoWidget);

    if (mId.has_value()) {
        // deserialization
        Statement stmt = db->PrepareStatement(std::format("SELECT Description, Created, Updated FROM \"{}\" WHERE Id = ?;", GetTableNameFromItemType(mType)));
        stmt.Bind(1, mId.value());
        if (stmt.Step() == SQLITE_ROW) {
            std::string desc = stmt.GetStringFromColumnIndex(0);

            mOwned_DescriptionInput->setPlainText(QString::fromStdString(desc));
            mOwned_CreatedInput->setDateTime(QDateTime::fromSecsSinceEpoch(stmt.GetIntFromColumnIndex(1)));
            mOwned_UpdatedInput->setDateTime(QDateTime::fromSecsSinceEpoch(stmt.GetIntFromColumnIndex(2)));
        } else {
            QMessageBox::critical(this, "Cannot Retrieve Item", QString("Selecting columns from the table failed.\nLast error message: %1").arg(QString::fromStdString(db->GetLastErrorMsg())), QMessageBox::Ok);
        }
        
        Statement creatorStmt = db->PrepareStatement(std::format("SELECT UserId, GroupId FROM \"{}\" WHERE Id = ?;", GetTableNameFromItemType(mType)));
        if (!creatorStmt.Fail()) {
            creatorStmt.Bind(1, mId.value());
            if (creatorStmt.Step() == SQLITE_ROW) {
                int64_t userId  = creatorStmt.IsColumnIndexNull(0) ? 0 : creatorStmt.GetInt64FromColumnIndex(0);
                int64_t groupId = creatorStmt.IsColumnIndexNull(1) ? 0 : creatorStmt.GetInt64FromColumnIndex(1);
                if (userId != 0)
                    mOwned_CreatorInfoWidget->Update(db, userId, Roblox::CreatorType::User);
                else if (groupId != 0)
                    mOwned_CreatorInfoWidget->Update(db, groupId, Roblox::CreatorType::Group);
            }
        }
    }
}

std::optional<int64_t> ItemDialog::CreateImageAssetFromFile(const QString &filePath) {
    auto *db = GetDatabase();

    if (!std::filesystem::exists(filePath.toStdString())) {
        QMessageBox::critical(this, "Error", "Unable to open file");
        return std::nullopt;
    }

    std::filesystem::path stdFilePath = std::filesystem::path(filePath.toStdString());

    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<> distrib(0, 2147483647);

    int64_t id = distrib(gen);
    if (db->DoesItemExist(ItemType::Asset, id)) {
        QMessageBox::critical(this, "Weird Error", "Tried generating a random ID for image and it somehow conflicted with another ID. Try again.");
        return std::nullopt;
    }
    db->AddItem(ItemType::Asset, {
        {"Id", id},
        {"Name", "ImageAsset"},
        {"Type", static_cast<int>(Roblox::AssetType::Image)}
    });

    std::string hash;
    SqlDb::Response blobRes = db->AddBlob(stdFilePath, &hash);
    if (blobRes != SqlDb::Response::Success && blobRes != SqlDb::Response::DidNothing) {
        QMessageBox::critical(this, "Error", "Could not attach image because adding the blob failed.");
        return std::nullopt;
    }
    SqlDb::Response attachRes = db->AttachBlobHashToAsset(id, 1, hash);
    if (attachRes != SqlDb::Response::Success) {
        QMessageBox::critical(this, "Error", "Could not attach image because attaching the blob to the image asset failed.");
        return std::nullopt;
    }

    return id;
}

EmuDb* ItemDialog::GetDatabase() {
    return mDb;
}

QGroupBox *ItemDialog::MakeEngineGroup(const std::string &table) {
    std::optional<int64_t> date;
    if (mId.has_value()) {
        Statement stmt = GetDatabase()->PrepareStatement(std::format("SELECT EngineDate FROM {} WHERE Id = ?;", table));
        stmt.Bind(1, mId.value());
        if (!stmt.Fail() && stmt.Step() == SQLITE_ROW) {
            if (!stmt.IsColumnIndexNull(0) && stmt.GetInt64FromColumnIndex(0) > 0)
                date = stmt.GetInt64FromColumnIndex(0);
        }
    }

    mEngineGroup = new QGroupBox("Engine");
    auto *form = new QFormLayout(mEngineGroup);

    auto *dateRow = new QWidget();
    auto *dateLayout = new QHBoxLayout(dateRow);
    dateLayout->setContentsMargins(0, 0, 0, 0);
    mEngine_DateCheck = new QCheckBox("Set a date");
    mEngine_DateInput = new QDateEdit();
    mEngine_DateInput->setCalendarPopup(true);
    mEngine_DateInput->setDisplayFormat("yyyy-MM-dd");
    mEngine_DateInput->setDate(date.has_value() ? QDateTime::fromSecsSinceEpoch(*date).toUTC().date() : QDate::currentDate());
    mEngine_DateCheck->setChecked(date.has_value());
    mEngine_DateInput->setEnabled(date.has_value());
    connect(mEngine_DateCheck, &QCheckBox::toggled, mEngine_DateInput, &QWidget::setEnabled);
    dateLayout->addWidget(mEngine_DateCheck);
    dateLayout->addWidget(mEngine_DateInput, 1);
    form->addRow("Date", dateRow);

    auto *note = new QLabel("Use the earliest installed server built on or after this date, or the newest available. "
                            "By default, use the universe date, then the place’s last update.");
    note->setWordWrap(true);
    form->addRow(note);

    return mEngineGroup;
}

bool ItemDialog::SaveEngineFields(const std::string &table, int64_t id) {
    if (mEngine_DateCheck == nullptr)
        return true;
    EmuDb *db = GetDatabase();
    Statement stmt = db->PrepareStatement(std::format("UPDATE {} SET EngineDate = ? WHERE Id = ?;", table));
    if (stmt.Fail()) {
        QMessageBox::critical(this, "Failed to Save Changes", QString("The database doesn't have the engine columns yet.\nLast error message: %1")
            .arg(QString::fromStdString(db->GetLastErrorMsg())));
        return false;
    }
    if (mEngine_DateCheck->isChecked())
        stmt.Bind(1, static_cast<int64_t>(mEngine_DateInput->date().startOfDay(QTimeZone::UTC).toSecsSinceEpoch()));
    else
        stmt.Bind(1);
    stmt.Bind(2, id);
    if (stmt.Step() != SQLITE_DONE) {
        QMessageBox::critical(this, "Failed to Save Changes", QString("Saving the engine settings failed.\nLast error message: %1")
            .arg(QString::fromStdString(db->GetLastErrorMsg())));
        return false;
    }
    db->MarkDirty();
    return true;
}
