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
// File: ItemDialog_Impl_Universe.cpp
// Started by: Hattozo
// Started on: 4/19/2026
// Description:
#include "ItemDialog.h"
#include "../../Style/FluentIcon.h"
#include "ItemOpenSaveDialog.h"
#include "Sdk/GameCreator.h"

#include <NoobWarrior/Roblox/Api/User.h>
#include <NoobWarrior/Roblox/Api/Universe.h>

#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QRegularExpressionValidator>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QHeaderView>
#include <QMenu>

using namespace NoobWarrior;

void ItemDialog::Universe_AddFields() {
    auto *db = GetDatabase();

    AddSectionHeader("Details");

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
        Statement stmt = db->PrepareStatement(std::format("SELECT Created, Updated FROM {} WHERE Id = ?;", GetTableNameFromItemType(mType)));
        stmt.Bind(1, mId.value());
        if (stmt.Step() == SQLITE_ROW) {
            mOwned_CreatedInput->setDateTime(QDateTime::fromSecsSinceEpoch(stmt.GetIntFromColumnIndex(0)));
            mOwned_UpdatedInput->setDateTime(QDateTime::fromSecsSinceEpoch(stmt.GetIntFromColumnIndex(1)));
        } else {
            QMessageBox::critical(this, "Cannot Retrieve Item", QString("Selecting columns from the table failed.\nLast error message: %1").arg(QString::fromStdString(db->GetLastErrorMsg())), QMessageBox::Ok);
        }
    }

    std::optional<int64_t> startPlaceId = std::nullopt;
    int64_t userId = 0;
    int64_t groupId = 0;
    bool active = !mId.has_value();
    int64_t visits = 0;
    if (mId.has_value()) {
        Statement stmt = GetDatabase()->PrepareStatement("SELECT StartPlaceId, UserId, GroupId, Active, Visits FROM Universe WHERE Id = ?");
        stmt.Bind(1, mId.value());
        if (stmt.Step() == SQLITE_ROW) {
            !stmt.IsColumnIndexNull(0) ?
                startPlaceId = stmt.GetInt64FromColumnIndex(0) :
                startPlaceId = std::nullopt;
            userId = stmt.GetInt64FromColumnIndex(1);
            groupId = stmt.GetInt64FromColumnIndex(2);
            active = stmt.GetIntFromColumnIndex(3);
            visits = stmt.GetInt64FromColumnIndex(4);
        }

        if (userId != 0)
            mOwned_CreatorInfoWidget->Update(GetDatabase(), userId, Roblox::CreatorType::User);
        else if (groupId != 0)
            mOwned_CreatorInfoWidget->Update(GetDatabase(), groupId, Roblox::CreatorType::Group);
    }

    mUniverse_StartPlaceId = startPlaceId;
    mUniverse_UserId = userId;
    mUniverse_GroupId = groupId;

    mContentLayout->addRow(MakeEngineGroup("Universe"));

    AddSectionHeader("Statistics");

    mUniverse_VisitsInput = new QLineEdit();
    mUniverse_VisitsInput->setText(QString::number(visits));
    mUniverse_VisitsInput->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9]*"), mUniverse_VisitsInput));
    mContentLayout->addRow("Visits", mUniverse_VisitsInput);

    int64_t favorites = 0;
    int64_t likes = 0;
    int64_t dislikes = 0;
    if (mId.has_value()) {
        Statement histStmt = db->PrepareStatement("SELECT Favorites, Likes, Dislikes FROM UniverseHistorical WHERE Id = ?");
        histStmt.Bind(1, mId.value());
        if (histStmt.Step() == SQLITE_ROW) {
            favorites = histStmt.GetInt64FromColumnIndex(0);
            likes = histStmt.GetInt64FromColumnIndex(1);
            dislikes = histStmt.GetInt64FromColumnIndex(2);
        }
    }

    mUniverse_FavoritesInput = new QLineEdit(QString::number(favorites));
    mUniverse_FavoritesInput->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9]*"), mUniverse_FavoritesInput));
    mContentLayout->addRow("Favorites", mUniverse_FavoritesInput);

    mUniverse_LikesInput = new QLineEdit(QString::number(likes));
    mUniverse_LikesInput->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9]*"), mUniverse_LikesInput));
    mContentLayout->addRow("Likes", mUniverse_LikesInput);

    mUniverse_DislikesInput = new QLineEdit(QString::number(dislikes));
    mUniverse_DislikesInput->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9]*"), mUniverse_DislikesInput));
    mContentLayout->addRow("Dislikes", mUniverse_DislikesInput);

    // Settings live partly in the Universe table (Active) and partly in UniverseMisc.
    int64_t genre = 0;
    int64_t subgenre = 0;
    int64_t avatarType = 0;
    int64_t accessType = 0;
    int64_t paymentType = 0;
    int64_t ageRating = 0;
    bool allowPrivateServers = false;
    bool allowDirectAccess = false;
    bool voiceChatEnabled = true;
    std::string supportedDevices;
    if (mId.has_value()) {
        Statement miscStmt = db->PrepareStatement("SELECT Genre, Subgenre, AvatarType, AccessType, PaymentType, AllowPrivateServers, AllowDirectAccessToPlaces, AgeRating, SupportedDevices, VoiceChatEnabled FROM UniverseMisc WHERE Id = ?");
        miscStmt.Bind(1, mId.value());
        if (miscStmt.Step() == SQLITE_ROW) {
            genre = miscStmt.GetInt64FromColumnIndex(0);
            subgenre = miscStmt.GetInt64FromColumnIndex(1);
            avatarType = miscStmt.GetInt64FromColumnIndex(2);
            accessType = miscStmt.GetInt64FromColumnIndex(3);
            paymentType = miscStmt.GetInt64FromColumnIndex(4);
            allowPrivateServers = miscStmt.GetIntFromColumnIndex(5);
            allowDirectAccess = miscStmt.GetIntFromColumnIndex(6);
            ageRating = miscStmt.GetInt64FromColumnIndex(7);
            supportedDevices = miscStmt.GetStringFromColumnIndex(8);
            voiceChatEnabled = miscStmt.GetIntFromColumnIndex(9) != 0;
        }
    }

    AddSectionHeader("Settings");

    mUniverse_ActiveInput = new QCheckBox();
    mUniverse_ActiveInput->setChecked(active);
    mContentLayout->addRow("Active", mUniverse_ActiveInput);

    mUniverse_GenreInput = new QComboBox();
    for (int i = 0; i < Roblox::GenreCount; i++)
        mUniverse_GenreInput->addItem(Roblox::GenreAsTranslatableString(static_cast<Roblox::Genre>(i)), i);
    int genreIdx = mUniverse_GenreInput->findData(static_cast<int>(genre));
    if (genreIdx != -1)
        mUniverse_GenreInput->setCurrentIndex(genreIdx);
    mContentLayout->addRow("Genre", mUniverse_GenreInput);

    mUniverse_SubgenreInput = new QComboBox();
    for (int i = 0; i < Roblox::GenreCount; i++)
        mUniverse_SubgenreInput->addItem(Roblox::GenreAsTranslatableString(static_cast<Roblox::Genre>(i)), i);
    int subgenreIdx = mUniverse_SubgenreInput->findData(static_cast<int>(subgenre));
    if (subgenreIdx != -1)
        mUniverse_SubgenreInput->setCurrentIndex(subgenreIdx);
    mContentLayout->addRow("Subgenre", mUniverse_SubgenreInput);

    mUniverse_AvatarTypeInput = new QComboBox();
    mUniverse_AvatarTypeInput->addItem(Roblox::UniverseAvatarTypeAsTranslatableString(Roblox::UniverseAvatarType::MorphToR6), static_cast<int>(Roblox::UniverseAvatarType::MorphToR6));
    mUniverse_AvatarTypeInput->addItem(Roblox::UniverseAvatarTypeAsTranslatableString(Roblox::UniverseAvatarType::PlayerChoice), static_cast<int>(Roblox::UniverseAvatarType::PlayerChoice));
    mUniverse_AvatarTypeInput->addItem(Roblox::UniverseAvatarTypeAsTranslatableString(Roblox::UniverseAvatarType::MorphToR15), static_cast<int>(Roblox::UniverseAvatarType::MorphToR15));
    int avatarTypeIdx = mUniverse_AvatarTypeInput->findData(static_cast<int>(avatarType));
    if (avatarTypeIdx != -1)
        mUniverse_AvatarTypeInput->setCurrentIndex(avatarTypeIdx);
    mContentLayout->addRow("Avatar Type", mUniverse_AvatarTypeInput);

    mUniverse_AccessTypeInput = new QComboBox();
    for (int i = 0; i < Roblox::UniverseAccessTypeCount; i++)
        mUniverse_AccessTypeInput->addItem(Roblox::UniverseAccessTypeAsTranslatableString(static_cast<Roblox::UniverseAccessType>(i)), i);
    int accessTypeIdx = mUniverse_AccessTypeInput->findData(static_cast<int>(accessType));
    if (accessTypeIdx != -1)
        mUniverse_AccessTypeInput->setCurrentIndex(accessTypeIdx);
    mContentLayout->addRow("Access Type", mUniverse_AccessTypeInput);

    mUniverse_PaymentTypeInput = new QComboBox();
    for (int i = 0; i < Roblox::UniversePaymentTypeCount; i++)
        mUniverse_PaymentTypeInput->addItem(Roblox::UniversePaymentTypeAsTranslatableString(static_cast<Roblox::UniversePaymentType>(i)), i);
    int paymentTypeIdx = mUniverse_PaymentTypeInput->findData(static_cast<int>(paymentType));
    if (paymentTypeIdx != -1)
        mUniverse_PaymentTypeInput->setCurrentIndex(paymentTypeIdx);
    mContentLayout->addRow("Payment Type", mUniverse_PaymentTypeInput);

    mUniverse_AgeRatingInput = new QComboBox();
    for (int i = 0; i < Roblox::AgeRatingCount; i++)
        mUniverse_AgeRatingInput->addItem(Roblox::AgeRatingAsTranslatableString(static_cast<Roblox::AgeRating>(i)), i);
    int ageRatingIdx = mUniverse_AgeRatingInput->findData(static_cast<int>(ageRating));
    if (ageRatingIdx != -1)
        mUniverse_AgeRatingInput->setCurrentIndex(ageRatingIdx);
    mContentLayout->addRow("Age Rating", mUniverse_AgeRatingInput);

    mUniverse_AllowPrivateServersInput = new QCheckBox();
    mUniverse_AllowPrivateServersInput->setChecked(allowPrivateServers);
    mContentLayout->addRow("Allow Private Servers", mUniverse_AllowPrivateServersInput);

    mUniverse_AllowDirectAccessInput = new QCheckBox();
    mUniverse_AllowDirectAccessInput->setChecked(allowDirectAccess);
    mContentLayout->addRow("Allow Direct Access", mUniverse_AllowDirectAccessInput);

    mUniverse_SupportedDevicesInput = new QLineEdit(QString::fromStdString(supportedDevices));
    mUniverse_SupportedDevicesInput->setPlaceholderText("e.g. Computer,Phone,Tablet,Console");
    mContentLayout->addRow("Supported Devices", mUniverse_SupportedDevicesInput);

    AddSectionHeader("Communication");

    mUniverse_VoiceChatEnabledInput = new QCheckBox();
    mUniverse_VoiceChatEnabledInput->setChecked(voiceChatEnabled);
    mUniverse_VoiceChatEnabledInput->setToolTip(
        "Allows eligible places in this universe to use voice chat. "
        "A place can still disable its default voice setup with "
        "VoiceChatService.EnableDefaultVoice.");
    mContentLayout->addRow("Enable Voice Chat", mUniverse_VoiceChatEnabledInput);

    // A universe can have several social links (UniverseSocialLink), one per platform type.
    AddSectionHeader("Social Links");

    auto *socialFrame = new QFrame();
    auto *socialLayout = new QVBoxLayout(socialFrame);
    socialLayout->setContentsMargins(0, 0, 0, 0);

    mUniverse_SocialLinkTable = new QTableWidget(0, 3);
    mUniverse_SocialLinkTable->setHorizontalHeaderLabels({"Type", "Title", "Url"});
    mUniverse_SocialLinkTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    mUniverse_SocialLinkTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    mUniverse_SocialLinkTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    mUniverse_SocialLinkTable->verticalHeader()->setVisible(false);
    mUniverse_SocialLinkTable->setSelectionBehavior(QAbstractItemView::SelectRows);

    // Right-click a link to remove it.
    mUniverse_SocialLinkTable->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(mUniverse_SocialLinkTable, &QTableWidget::customContextMenuRequested, [this](const QPoint &point) {
        QModelIndex index = mUniverse_SocialLinkTable->indexAt(point);
        if (!index.isValid())
            return;

        QMenu menu;
        QAction* del = menu.addAction(FluentIcon("dismiss"), "Remove Social Link");
        connect(del, &QAction::triggered, [this, row = index.row()]() {
            mUniverse_SocialLinkTable->removeRow(row);
        });
        menu.exec(mUniverse_SocialLinkTable->viewport()->mapToGlobal(point));
    });

    if (mId.has_value()) {
        Statement linkStmt = db->PrepareStatement("SELECT LinkType, Url, Title FROM UniverseSocialLink WHERE Id = ?");
        linkStmt.Bind(1, mId.value());
        while (linkStmt.Step() == SQLITE_ROW) {
            int linkType = linkStmt.GetIntFromColumnIndex(0);
            QString url = QString::fromStdString(linkStmt.GetStringFromColumnIndex(1));
            QString title = QString::fromStdString(linkStmt.GetStringFromColumnIndex(2));
            Universe_AddSocialLinkRow(linkType, title, url);
        }
    }

    mUniverse_AddSocialLinkButton = new QPushButton("Add Social Link");
    connect(mUniverse_AddSocialLinkButton, &QPushButton::clicked, [this]() {
        Universe_AddSocialLinkRow(static_cast<int>(Roblox::SocialLinkType::Facebook), QString(), QString());
    });

    socialLayout->addWidget(mUniverse_SocialLinkTable);
    socialLayout->addWidget(mUniverse_AddSocialLinkButton);
    mContentLayout->addRow(socialFrame);

    AddSectionHeader("Places");

    mUniverse_StartPlaceCombo = new QComboBox();
    mUniverse_StartPlaceCombo->setToolTip("The place players join first when starting this universe. Automatically set when you add the first place.");
    connect(mUniverse_StartPlaceCombo, &QComboBox::currentIndexChanged, [this](int index) {
        if (index < 0)
            return;
        QVariant data = mUniverse_StartPlaceCombo->itemData(index);
        if (data.isValid() && data.toLongLong() != 0)
            Universe_SetStartPlace(data.toLongLong());
        else
            Universe_SetStartPlace(std::nullopt);
    });
    mContentLayout->addRow("Start Place", mUniverse_StartPlaceCombo);

    mUniverse_PlaceFrame = new QFrame();
    auto *placeFrameLayout = new QVBoxLayout(mUniverse_PlaceFrame);

    mUniverse_PlaceList = new ItemListWidget(nullptr, GetDatabase());
    mUniverse_PlaceList->setUniformItemSizes(false); // So "(Start Place)" text can show without being truncated
    mUniverse_PlaceList->SetOnDoubleClick([this](ItemWidget* item) {
        if (item == nullptr)
            return;
        ItemDialog dialog(GetDatabase(), ItemType::Asset, item->GetId(), this);
        if (dialog.exec() == QDialog::Accepted) {
            item->Reload();
            Universe_SyncStartPlaceUi();
        }
    });
    mUniverse_PlaceList->SetOnContextMenuShown([this](QMenu* menu, ItemWidget* item) {
        QAction* configureAction = menu->addAction(FluentIcon("settings"), "Configure Place...");
        QAction* startPlaceAction = menu->addAction(QIcon(":/images/spawn_16x16.png"), "Set as Start Place");
        QAction* removeAction = menu->addAction(FluentIcon("dismiss"), "Remove From List");

        connect(configureAction, &QAction::triggered, [this, item]() {
            ItemDialog dialog(GetDatabase(), ItemType::Asset, item->GetId(), this);
            if (dialog.exec() == QDialog::Accepted) {
                item->Reload();
                Universe_SyncStartPlaceUi();
            }
        });

        connect(startPlaceAction, &QAction::triggered, [this, item]() {
            Universe_SetStartPlace(item->GetId());
        });

        connect(removeAction, &QAction::triggered, [this, item]() {
            Universe_RemovePlaceFromList(item->GetId());
        });
    });

    if (mId.has_value()) {
        Statement placesStmt = db->PrepareStatement(
            "SELECT PlaceId FROM UniversePlace WHERE Id = ?");
        placesStmt.Bind(1, mId.value());
        while (placesStmt.Step() == SQLITE_ROW) {
            int64_t placeId = placesStmt.GetInt64FromColumnIndex(0);
            if (!mUniverse_PlaceList->Add(ItemType::Asset, placeId)) {
                QMessageBox::critical(this, "Error", "Failed to load place into list!");
            }
        }
    }

    auto *placeActionsRow1 = new QHBoxLayout();
    mUniverse_ImportPlaceButton = new QPushButton(FluentIcon("arrow_import"), "Import .rbxl...");
    mUniverse_ImportPlaceButton->setToolTip("Import a .rbxl / .rbxlx file as a new Place asset and add it to this universe.");
    mUniverse_NewPlaceButton = new QPushButton(FluentIcon("cube_add"), "New Place...");
    mUniverse_NewPlaceButton->setToolTip("Create a new Place asset in this database and add it to this universe.");
    mUniverse_AddPlaceButton = new QPushButton(FluentIcon("folder_open"), "Add Existing...");
    mUniverse_AddPlaceButton->setToolTip("Link an existing Place asset from this database.");
    placeActionsRow1->addWidget(mUniverse_ImportPlaceButton);
    placeActionsRow1->addWidget(mUniverse_NewPlaceButton);
    placeActionsRow1->addWidget(mUniverse_AddPlaceButton);

    auto *placeActionsRow2 = new QHBoxLayout();
    mUniverse_SetStartPlaceButton = new QPushButton(QIcon(":/images/spawn_16x16.png"), "Set as Start Place");
    mUniverse_RemovePlaceButton = new QPushButton(FluentIcon("dismiss"), "Remove");
    placeActionsRow2->addWidget(mUniverse_SetStartPlaceButton);
    placeActionsRow2->addWidget(mUniverse_RemovePlaceButton);
    placeActionsRow2->addStretch();

    placeFrameLayout->addWidget(mUniverse_PlaceList);
    placeFrameLayout->addLayout(placeActionsRow1);
    placeFrameLayout->addLayout(placeActionsRow2);

    connect(mUniverse_PlaceList, &QListWidget::itemSelectionChanged, [this]() {
        const bool hasSelection = !mUniverse_PlaceList->selectedItems().isEmpty();
        mUniverse_SetStartPlaceButton->setEnabled(hasSelection);
        mUniverse_RemovePlaceButton->setEnabled(hasSelection);
    });

    connect(mUniverse_ImportPlaceButton, &QPushButton::clicked, [this]() {
        QString filePath = QFileDialog::getOpenFileName(
            this,
            "Import Place File",
            QString(),
            "Roblox Places (*.rbxl *.rbxlx);;All Files (*.*)"
        );
        if (filePath.isEmpty())
            return;

        QString placeName = QFileInfo(filePath).completeBaseName();
        if (placeName.isEmpty())
            placeName = mNameInput->text().trimmed();
        if (placeName.isEmpty())
            placeName = "Place";

        PlaceCreateSpec spec;
        spec.Name = placeName;
        spec.RbxlFilePath = filePath;
        spec.AutoRenderThumbnail = true;

        std::string err;
        std::optional<int64_t> createdId = GameBuilder::CreatePlaceAsset(GetDatabase(), spec, &err);
        if (!createdId.has_value()) {
            QMessageBox::critical(this, "Import Failed",
                QString("Could not import place file.\n%1").arg(QString::fromStdString(err)));
            return;
        }

        if (mNameInput->text().trimmed().isEmpty())
            mNameInput->setText(placeName);

        Universe_AddPlaceToList(*createdId);
    });

    connect(mUniverse_NewPlaceButton, &QPushButton::clicked, [this]() {
        ItemDialog dialog(GetDatabase(), ItemType::Asset, std::nullopt, this);
        dialog.SetInitialAssetType(Roblox::AssetType::Place);
        dialog.SetSuppressUniverseLink(true);
        if (dialog.exec() == QDialog::Accepted && dialog.GetSavedId().has_value()) {
            Universe_AddPlaceToList(*dialog.GetSavedId());
        }
    });

    connect(mUniverse_AddPlaceButton, &QPushButton::clicked, [this]() {
        std::optional<int64_t> id = ItemOpenSaveDialog::GetOpenId(this, GetDatabase(), ItemType::Asset, Roblox::AssetType::Place, true);
        if (id.has_value()) {
            if (mUniverse_PlaceList->IsItemInList(ItemType::Asset, id.value())) {
                QMessageBox::information(this, "Place Already Exists", "You already added this place to the list.");
                return;
            }
            Universe_AddPlaceToList(id.value());
        }
    });

    connect(mUniverse_SetStartPlaceButton, &QPushButton::clicked, [this]() {
        auto *item = dynamic_cast<ItemWidget*>(mUniverse_PlaceList->currentItem());
        if (item != nullptr)
            Universe_SetStartPlace(item->GetId());
    });

    connect(mUniverse_RemovePlaceButton, &QPushButton::clicked, [this]() {
        auto *item = dynamic_cast<ItemWidget*>(mUniverse_PlaceList->currentItem());
        if (item != nullptr)
            Universe_RemovePlaceFromList(item->GetId());
    });

    Universe_SyncStartPlaceUi();

    placeFrameLayout->setContentsMargins(0, 0, 0, 0);
    mContentLayout->addRow(mUniverse_PlaceFrame);

    /*
    mUniverse_CreatorTypeInput = new QComboBox();
    for (int i = 0; i < 2; i++) {
        Roblox::CreatorType type = static_cast<Roblox::CreatorType>(i);
        mUniverse_CreatorTypeInput->addItem(QString::fromStdString(Roblox::CreatorTypeAsTranslatableString(type)), type);
    }
    mContentLayout->addRow("Creator Type", mUniverse_CreatorTypeInput);
    */
}

void ItemDialog::Universe_SetStartPlace(std::optional<int64_t> placeId) {
    mUniverse_StartPlaceId = placeId;
    Universe_SyncStartPlaceUi();
}

void ItemDialog::Universe_AddPlaceToList(int64_t placeId) {
    if (mUniverse_PlaceList->IsItemInList(ItemType::Asset, placeId))
        return;
    if (!mUniverse_PlaceList->Add(ItemType::Asset, placeId)) {
        QMessageBox::critical(this, "Error", "Failed to add place");
        return;
    }
    mUniverse_PendingDeletePlaces.removeAll(placeId);
    if (!mUniverse_PendingPlaces.contains(placeId))
        mUniverse_PendingPlaces.push_back(placeId);

    // Automatically set the first place added as Start Place when none is set yet.
    if (!mUniverse_StartPlaceId.has_value())
        mUniverse_StartPlaceId = placeId;

    Universe_SyncStartPlaceUi();
}

void ItemDialog::Universe_RemovePlaceFromList(int64_t placeId) {
    mUniverse_PlaceList->Remove(ItemType::Asset, placeId);
    if (!mUniverse_PendingDeletePlaces.contains(placeId))
        mUniverse_PendingDeletePlaces.push_back(placeId);
    mUniverse_PendingPlaces.removeAll(placeId);

    // Keep StartPlaceId valid when the current Start Place is removed.
    if (mUniverse_StartPlaceId.has_value() && *mUniverse_StartPlaceId == placeId) {
        std::optional<int64_t> replacement;
        if (mUniverse_PlaceList->count() > 0) {
            if (auto *first = dynamic_cast<ItemWidget*>(mUniverse_PlaceList->item(0)))
                replacement = first->GetId();
        }
        mUniverse_StartPlaceId = replacement;
    }

    Universe_SyncStartPlaceUi();
}

void ItemDialog::Universe_SyncStartPlaceUi() {
    if (mUniverse_PlaceList == nullptr || mUniverse_StartPlaceCombo == nullptr)
        return;

    const QString suffix = "\n(Start Place)";
    for (int i = 0; i < mUniverse_PlaceList->count(); i++) {
        auto *w = dynamic_cast<ItemWidget*>(mUniverse_PlaceList->item(i));
        if (w == nullptr)
            continue;
        QString text = w->text();
        if (text.endsWith(suffix))
            text.chop(suffix.length());
        if (mUniverse_StartPlaceId.has_value() && w->GetId() == *mUniverse_StartPlaceId)
            text += suffix;
        w->setText(text);
    }

    QSignalBlocker blocker(mUniverse_StartPlaceCombo);
    mUniverse_StartPlaceCombo->clear();
    if (mUniverse_PlaceList->count() == 0) {
        mUniverse_StartPlaceCombo->addItem("None (add a place below)", QVariant::fromValue<qlonglong>(0));
        mUniverse_StartPlaceCombo->setEnabled(false);
    } else {
        mUniverse_StartPlaceCombo->setEnabled(true);
        mUniverse_StartPlaceCombo->addItem("None", QVariant::fromValue<qlonglong>(0));
        int selectedIdx = 0;
        for (int i = 0; i < mUniverse_PlaceList->count(); i++) {
            auto *w = dynamic_cast<ItemWidget*>(mUniverse_PlaceList->item(i));
            if (w == nullptr)
                continue;
            const int64_t placeId = w->GetId();
            std::string name = GetDatabase()->GetItemName(ItemType::Asset, placeId).value_or("Untitled Place");
            QString label = QString("%1 (%2)").arg(QString::fromStdString(name)).arg(placeId);
            mUniverse_StartPlaceCombo->addItem(label, QVariant::fromValue<qlonglong>(placeId));
            if (mUniverse_StartPlaceId.has_value() && placeId == *mUniverse_StartPlaceId)
                selectedIdx = mUniverse_StartPlaceCombo->count() - 1;
        }
        mUniverse_StartPlaceCombo->setCurrentIndex(selectedIdx);
    }

    const bool hasSelection = !mUniverse_PlaceList->selectedItems().isEmpty();
    if (mUniverse_SetStartPlaceButton != nullptr)
        mUniverse_SetStartPlaceButton->setEnabled(hasSelection);
    if (mUniverse_RemovePlaceButton != nullptr)
        mUniverse_RemovePlaceButton->setEnabled(hasSelection);
}

void ItemDialog::Universe_AddSocialLinkRow(int linkType, const QString &title, const QString &url) {
    int row = mUniverse_SocialLinkTable->rowCount();
    mUniverse_SocialLinkTable->insertRow(row);

    auto *typeCombo = new QComboBox();
    for (int i = 0; i < Roblox::SocialLinkTypeCount; i++)
        typeCombo->addItem(Roblox::SocialLinkTypeAsTranslatableString(static_cast<Roblox::SocialLinkType>(i)), i);
    int typeIdx = typeCombo->findData(linkType);
    if (typeIdx != -1)
        typeCombo->setCurrentIndex(typeIdx);
    mUniverse_SocialLinkTable->setCellWidget(row, 0, typeCombo);

    mUniverse_SocialLinkTable->setItem(row, 1, new QTableWidgetItem(title));
    mUniverse_SocialLinkTable->setItem(row, 2, new QTableWidgetItem(url));
}

static constexpr const char* sTablesThatNeedToBeUpdated[] = {
    "UniversePlace",
    "UniverseMisc",
    "UniverseHistorical",
    "UniverseSocialLink"
};

bool ItemDialog::Universe_OnSave() {
    auto *db = GetDatabase();

    int64_t newId = mIdInput->text().toLongLong();
    int64_t oldId = mId.has_value() ? mId.value() : newId;
    bool idChanged = mId.has_value() && oldId != newId;

    if (idChanged) {
        // id changed, pls update these other tables!!!
        for (int i = 0; i < std::size(sTablesThatNeedToBeUpdated); i++) {
            Statement updateStmt = db->PrepareStatement(std::format("UPDATE {} SET Id = ? WHERE Id = ?;", sTablesThatNeedToBeUpdated[i]));
            updateStmt.Bind(1, newId);
            updateStmt.Bind(2, oldId);
            if (updateStmt.Step() != SQLITE_DONE) {
                QMessageBox::critical(this, "Cannot Save",
                    QString("Failed to update Id field in %1 table.\nLast error: %2")
                    .arg(sTablesThatNeedToBeUpdated[i])
                    .arg(QString::fromStdString(db->GetLastErrorMsg())));
                return false;
            }
        }
    }

    int64_t id = mIdInput->text().toLongLong();
    std::string name = mNameInput->text().toStdString();
    // If the universe has places but no Start Place was chosen, default to the first place so the game is immediately playable.
    if (!mUniverse_StartPlaceId.has_value() && mUniverse_PlaceList != nullptr && mUniverse_PlaceList->count() > 0) {
        if (auto *first = dynamic_cast<ItemWidget*>(mUniverse_PlaceList->item(0)))
            mUniverse_StartPlaceId = first->GetId();
    }
    std::optional<int64_t> startPlaceId = mUniverse_StartPlaceId;
    int64_t userId = mUniverse_UserId;
    int64_t groupId = mUniverse_GroupId;
    bool active = mUniverse_ActiveInput->isChecked();
    int64_t visits = mUniverse_VisitsInput->text().toLongLong();

    Statement stmt = db->PrepareStatement(R"(
        INSERT INTO Universe (Id, Name, Created, Updated, StartPlaceId, UserId, GroupId, Active, Visits) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)
        ON CONFLICT (Id) DO UPDATE SET
            LastRecorded = (unixepoch()),
            Name = excluded.Name,
            Created = excluded.Created,
            Updated = excluded.Updated,
            StartPlaceId = excluded.StartPlaceId,
            UserId = excluded.UserId,
            GroupId = excluded.GroupId,
            Active = excluded.Active,
            Visits = excluded.Visits;
    )");
    stmt.Bind(1, id);
    stmt.Bind(2, name);
    stmt.Bind(3, static_cast<int64_t>(mOwned_CreatedInput->dateTime().toSecsSinceEpoch()));
    stmt.Bind(4, static_cast<int64_t>(mOwned_UpdatedInput->dateTime().toSecsSinceEpoch()));
    if (startPlaceId.has_value())
        stmt.Bind(5, startPlaceId.value());
    else
        stmt.Bind(5); // bind as null
    stmt.Bind(6, userId);
    stmt.Bind(7, groupId);
    stmt.Bind(8, active);
    stmt.Bind(9, visits);

    if (stmt.Step() != SQLITE_DONE) {
        QMessageBox::critical(this, "Failed to Save Changes", QString("Saving changes to the database failed.\nLast error message: %1").arg(QString::fromStdString(db->GetLastErrorMsg())), QMessageBox::Ok);
        return false;
    }
    if (!SaveEngineFields("Universe", id))
        return false;

    int64_t favorites = mUniverse_FavoritesInput->text().toLongLong();
    int64_t likes = mUniverse_LikesInput->text().toLongLong();
    int64_t dislikes = mUniverse_DislikesInput->text().toLongLong();

    Statement histStmt = db->PrepareStatement(R"(
        INSERT INTO UniverseHistorical (Id, Favorites, Likes, Dislikes) VALUES (?, ?, ?, ?)
        ON CONFLICT (Id) DO UPDATE SET
            Favorites = excluded.Favorites,
            Likes = excluded.Likes,
            Dislikes = excluded.Dislikes;
    )");
    histStmt.Bind(1, id);
    histStmt.Bind(2, favorites);
    histStmt.Bind(3, likes);
    histStmt.Bind(4, dislikes);
    if (histStmt.Step() != SQLITE_DONE) {
        QMessageBox::critical(this, "Failed to Save Changes", QString("Saving changes to the database failed.\nLast error message: %1").arg(QString::fromStdString(db->GetLastErrorMsg())), QMessageBox::Ok);
        return false;
    }

    // Persist the universe settings (UniverseMisc table).
    int genre = mUniverse_GenreInput->currentData().toInt();
    int subgenre = mUniverse_SubgenreInput->currentData().toInt();
    int avatarType = mUniverse_AvatarTypeInput->currentData().toInt();
    int accessType = mUniverse_AccessTypeInput->currentData().toInt();
    int paymentType = mUniverse_PaymentTypeInput->currentData().toInt();
    int ageRating = mUniverse_AgeRatingInput->currentData().toInt();
    bool allowPrivateServers = mUniverse_AllowPrivateServersInput->isChecked();
    bool allowDirectAccess = mUniverse_AllowDirectAccessInput->isChecked();
    bool voiceChatEnabled = mUniverse_VoiceChatEnabledInput->isChecked();
    std::string supportedDevices = mUniverse_SupportedDevicesInput->text().toStdString();

    Statement miscStmt = db->PrepareStatement(R"(
        INSERT INTO UniverseMisc (Id, Genre, Subgenre, AvatarType, AccessType, PaymentType, AllowPrivateServers, AllowDirectAccessToPlaces, AgeRating, SupportedDevices, VoiceChatEnabled) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
        ON CONFLICT (Id) DO UPDATE SET
            Genre = excluded.Genre,
            Subgenre = excluded.Subgenre,
            AvatarType = excluded.AvatarType,
            AccessType = excluded.AccessType,
            PaymentType = excluded.PaymentType,
            AllowPrivateServers = excluded.AllowPrivateServers,
            AllowDirectAccessToPlaces = excluded.AllowDirectAccessToPlaces,
            AgeRating = excluded.AgeRating,
            SupportedDevices = excluded.SupportedDevices,
            VoiceChatEnabled = excluded.VoiceChatEnabled;
    )");
    miscStmt.Bind(1, id);
    miscStmt.Bind(2, genre);
    miscStmt.Bind(3, subgenre);
    miscStmt.Bind(4, avatarType);
    miscStmt.Bind(5, accessType);
    miscStmt.Bind(6, paymentType);
    miscStmt.Bind(7, allowPrivateServers);
    miscStmt.Bind(8, allowDirectAccess);
    miscStmt.Bind(9, ageRating);
    miscStmt.Bind(10, supportedDevices);
    miscStmt.Bind(11, voiceChatEnabled);
    if (miscStmt.Step() != SQLITE_DONE) {
        QMessageBox::critical(this, "Failed to Save Changes", QString("Saving changes to the database failed.\nLast error message: %1").arg(QString::fromStdString(db->GetLastErrorMsg())), QMessageBox::Ok);
        return false;
    }

    // Persist social links (UniverseSocialLink): replace the whole set with the table's contents.
    Statement delLinks = db->PrepareStatement("DELETE FROM UniverseSocialLink WHERE Id = ?;");
    delLinks.Bind(1, id);
    if (delLinks.Step() != SQLITE_DONE) {
        QMessageBox::critical(this, "Failed to Save Changes", QString("Saving changes to the database failed.\nLast error message: %1").arg(QString::fromStdString(db->GetLastErrorMsg())), QMessageBox::Ok);
        return false;
    }

    for (int row = 0; row < mUniverse_SocialLinkTable->rowCount(); row++) {
        QTableWidgetItem* titleItem = mUniverse_SocialLinkTable->item(row, 1);
        QTableWidgetItem* urlItem = mUniverse_SocialLinkTable->item(row, 2);
        std::string title = titleItem ? titleItem->text().toStdString() : "";
        std::string url = urlItem ? urlItem->text().toStdString() : "";
        if (title.empty() && url.empty())
            continue; // skip blank rows

        auto *typeCombo = qobject_cast<QComboBox*>(mUniverse_SocialLinkTable->cellWidget(row, 0));
        int linkType = typeCombo ? typeCombo->currentData().toInt() : 0;

        // INSERT OR REPLACE so that a duplicated link type keeps the last row instead of failing.
        Statement linkStmt = db->PrepareStatement("INSERT OR REPLACE INTO UniverseSocialLink (Id, LinkType, Url, Title) VALUES (?, ?, ?, ?);");
        linkStmt.Bind(1, id);
        linkStmt.Bind(2, linkType);
        linkStmt.Bind(3, url);
        linkStmt.Bind(4, title);
        if (linkStmt.Step() != SQLITE_DONE) {
            QMessageBox::critical(this, "Failed to Save Changes", QString("Saving changes to the database failed.\nLast error message: %1").arg(QString::fromStdString(db->GetLastErrorMsg())), QMessageBox::Ok);
            return false;
        }
    }

    // Delete removed places
    for (int64_t placeId : mUniverse_PendingDeletePlaces) {
        Statement del = db->PrepareStatement(
            "DELETE FROM UniversePlace WHERE Id = ? AND PlaceId = ?");
        del.Bind(1, id);
        del.Bind(2, placeId);
        if (del.Step() != SQLITE_DONE) {
            QMessageBox::critical(this, "Failed to Save Changes", QString("Saving changes to the database failed.\nLast error message: %1").arg(QString::fromStdString(db->GetLastErrorMsg())), QMessageBox::Ok);
            return false;
        }
    }

    // Insert new places
    for (int64_t placeId : mUniverse_PendingPlaces) {
        Statement ins = db->PrepareStatement(
            "INSERT OR IGNORE INTO UniversePlace (Id, PlaceId) VALUES (?, ?)");
        ins.Bind(1, id);
        ins.Bind(2, placeId);
        if (ins.Step() != SQLITE_DONE) {
            QMessageBox::critical(this, "Failed to Save Changes", QString("Saving changes to the database failed.\nLast error message: %1").arg(QString::fromStdString(db->GetLastErrorMsg())), QMessageBox::Ok);
            return false;
        }
    }
    return true;
}
