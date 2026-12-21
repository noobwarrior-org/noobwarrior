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
// File: ItemDialog_Impl_Asset.cpp
// Started by: Hattozo
// Started on: 3/25/2026
// Description: An unholy abomination that implements the Asset type for ItemDialog
#include "ItemDialog.h"
#include "../../Style/FluentIcon.h"
#include "ItemOpenSaveDialog.h"
#include "AssetDataFileType.h"
#include "Sdk/CreatorInfoWidget.h"
#include "Sdk/GameCreator.h"
#include "Sdk/ModelViewerWidget.h"
#include <NoobWarrior/EmuDb/Item/Asset.h>
#include <NoobWarrior/Roblox/Api/Asset.h>
#include <NoobWarrior/Roblox/Api/Gear.h>
#include <NoobWarrior/Roblox/Api/Universe.h>

#include <QApplication>
#include <QDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QMenu>
#include <QRegularExpressionValidator>
#include <QUrl>
#include <QAudio>
#include <QDir>

#include <algorithm>
#include <cctype>

using namespace NoobWarrior;

static QString SanitizeFileName(const QString &name) {
    QString result;
    for (QChar c : name) {
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
            c == '"' || c == '<' || c == '>' || c == '|' || c.unicode() < 0x20)
            result += '_';
        else
            result += c;
    }
    result = result.trimmed();
    return result;
}

void ItemDialog::Asset_AddFields() {
    AddOwnedItemFields();
    Asset_AddFields_AssetType();
    Asset_AddFields_Data();
    Asset_AddFields_MediaPreview();

    bool isPublic = !mId.has_value();
    int64_t minMembership = 0;
    int64_t contentRating = 0;
    if (mId.has_value()) {
        Statement stmt = GetDatabase()->PrepareStatement("SELECT Public, MinimumMembershipLevel, ContentRatingTypeId FROM Asset WHERE Id = ?;");
        stmt.Bind(1, mId.value());
        if (stmt.Step() == SQLITE_ROW) {
            isPublic = stmt.GetIntFromColumnIndex(0);
            minMembership = stmt.GetInt64FromColumnIndex(1);
            contentRating = stmt.GetInt64FromColumnIndex(2);
        }
    }

    AddSectionHeader("Properties");

    mAsset_PublicInput = new QCheckBox();
    mAsset_PublicInput->setChecked(isPublic);
    mContentLayout->addRow("Public", mAsset_PublicInput);

    mAsset_MinMembershipInput = new QComboBox();
    for (int i = 0; i < Roblox::MembershipTypeCount; i++)
        mAsset_MinMembershipInput->addItem(Roblox::MembershipTypeAsTranslatableString(static_cast<Roblox::MembershipType>(i)), i);
    int minMembershipIdx = mAsset_MinMembershipInput->findData(static_cast<int>(minMembership));
    if (minMembershipIdx != -1)
        mAsset_MinMembershipInput->setCurrentIndex(minMembershipIdx);
    mContentLayout->addRow("Min. Membership Level", mAsset_MinMembershipInput);

    // ContentRatingTypeId is a flag indicating whether the item is marked 13+ in the catalog.
    mAsset_ContentRatingInput = new QCheckBox();
    mAsset_ContentRatingInput->setChecked(contentRating != 0);
    mContentLayout->addRow("Marked 13+", mAsset_ContentRatingInput);

    // Asset statistics live in the separate AssetHistorical table.
    bool isNew = false;
    int64_t sales = 0;
    int64_t favorites = 0;
    int64_t likes = 0;
    int64_t dislikes = 0;
    if (mId.has_value()) {
        Statement stmt = GetDatabase()->PrepareStatement("SELECT IsNew, Sales, Favorites, Likes, Dislikes FROM AssetHistorical WHERE Id = ?;");
        stmt.Bind(1, mId.value());
        if (stmt.Step() == SQLITE_ROW) {
            isNew = stmt.GetIntFromColumnIndex(0);
            sales = stmt.GetInt64FromColumnIndex(1);
            favorites = stmt.GetInt64FromColumnIndex(2);
            likes = stmt.GetInt64FromColumnIndex(3);
            dislikes = stmt.GetInt64FromColumnIndex(4);
        }
    }

    AddSectionHeader("Statistics");

    mAsset_IsNewInput = new QCheckBox();
    mAsset_IsNewInput->setChecked(isNew);
    mContentLayout->addRow("New", mAsset_IsNewInput);

    mAsset_SalesInput = new QLineEdit(QString::number(sales));
    mAsset_SalesInput->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9]*"), mAsset_SalesInput));
    mContentLayout->addRow("Sales", mAsset_SalesInput);

    mAsset_FavoritesInput = new QLineEdit(QString::number(favorites));
    mAsset_FavoritesInput->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9]*"), mAsset_FavoritesInput));
    mContentLayout->addRow("Favorites", mAsset_FavoritesInput);

    mAsset_LikesInput = new QLineEdit(QString::number(likes));
    mAsset_LikesInput->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9]*"), mAsset_LikesInput));
    mContentLayout->addRow("Likes", mAsset_LikesInput);

    mAsset_DislikesInput = new QLineEdit(QString::number(dislikes));
    mAsset_DislikesInput->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9]*"), mAsset_DislikesInput));
    mContentLayout->addRow("Dislikes", mAsset_DislikesInput);

    // Sale info lives in the separate AssetMicrotransaction table.
    int saleCurrency = static_cast<int>(Roblox::CurrencyType::Robux);
    int64_t salePrice = 0;
    int limitedType = static_cast<int>(Roblox::LimitedType::None);
    int64_t remaining = 0;
    if (mId.has_value()) {
        Statement stmt = GetDatabase()->PrepareStatement("SELECT CurrencyType, Price, LimitedType, Remaining FROM AssetMicrotransaction WHERE Id = ?;");
        stmt.Bind(1, mId.value());
        if (stmt.Step() == SQLITE_ROW) {
            saleCurrency = stmt.GetIntFromColumnIndex(0);
            salePrice = stmt.GetInt64FromColumnIndex(1);
            limitedType = stmt.GetIntFromColumnIndex(2);
            remaining = stmt.GetInt64FromColumnIndex(3);
        }
    }

    AddSectionHeader("Sale");

    mAsset_SaleCurrencyInput = new QComboBox();
    for (int i = 0; i <= static_cast<int>(Roblox::CurrencyType::Tix); i++)
        mAsset_SaleCurrencyInput->addItem(Roblox::CurrencyTypeAsTranslatableString(static_cast<Roblox::CurrencyType>(i)), i);
    int saleCurrencyIdx = mAsset_SaleCurrencyInput->findData(saleCurrency);
    if (saleCurrencyIdx != -1)
        mAsset_SaleCurrencyInput->setCurrentIndex(saleCurrencyIdx);
    mContentLayout->addRow("Currency", mAsset_SaleCurrencyInput);

    mAsset_SalePriceInput = new QLineEdit(QString::number(salePrice));
    mAsset_SalePriceInput->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9]*"), mAsset_SalePriceInput));
    mContentLayout->addRow("Price", mAsset_SalePriceInput);

    mAsset_LimitedTypeInput = new QComboBox();
    mAsset_LimitedTypeInput->addItem("None", static_cast<int>(Roblox::LimitedType::None));
    mAsset_LimitedTypeInput->addItem("Limited", static_cast<int>(Roblox::LimitedType::Limited));
    mAsset_LimitedTypeInput->addItem("Limited Unique", static_cast<int>(Roblox::LimitedType::LimitedUnique));
    int limitedTypeIdx = mAsset_LimitedTypeInput->findData(limitedType);
    if (limitedTypeIdx != -1)
        mAsset_LimitedTypeInput->setCurrentIndex(limitedTypeIdx);
    mContentLayout->addRow("Limited Type", mAsset_LimitedTypeInput);

    mAsset_RemainingInput = new QLineEdit(QString::number(remaining));
    mAsset_RemainingInput->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9]*"), mAsset_RemainingInput));
    mContentLayout->addRow("Remaining", mAsset_RemainingInput);
}

void ItemDialog::Asset_AddFields_Data() {
    AddSectionHeader("Data");

    auto *dataFrame = new QFrame();
    auto *dataLayout = new QVBoxLayout(dataFrame);

    mAsset_DataView = new QTreeView();
    mAsset_DataView->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    mAsset_DataView->setEditTriggers(QAbstractItemView::NoEditTriggers);

    mAsset_DataModel = new QStandardItemModel(mAsset_DataView);
    mAsset_DataModel->setColumnCount(4);
    mAsset_DataModel->setHorizontalHeaderLabels({"", "Version", "Hash", "Size"});
    mAsset_DataView->setModel(mAsset_DataModel);
    mAsset_DataView->setColumnHidden(0, true); // The first column cannot be reordered, so we just make it blank and hide it.

    mAsset_DataView->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(mAsset_DataView, &QTreeView::customContextMenuRequested, [this](const QPoint &point) {
        QModelIndex index = mAsset_DataView->indexAt(point);
        if (!index.isValid())
            return;

        QPoint globalPos = mAsset_DataView->viewport()->mapToGlobal(point);

        QMenu myMenu;
        QAction* save = myMenu.addAction(FluentIcon("arrow_download"), "Export");
        QAction* del = myMenu.addAction(FluentIcon("delete"), "Delete");

        connect(save, &QAction::triggered, [this, index]() {
            if (!mId.has_value()) {
                QMessageBox::critical(this, "Cannot Export Version", "Cannot export data when the item is not saved yet!");
                return;
            }
            int row = index.row();
            QStandardItem* versionColumn = mAsset_DataModel->item(row, 1);
            
            if (versionColumn->data(Qt::UserRole).toBool()) {
                QMessageBox::critical(this, "Cannot Export Version", "Cannot export a pending version. Save the item first.");
                return;
            }

            bool ok;
            int version = versionColumn->text().toInt(&ok);

            if (!ok) {
                QMessageBox::critical(this, "Cannot Export Version", "Failed to export because the version column is an invalid integer.");
                return;
            }

            std::vector<unsigned char> data;
            SqlDb::Response res = GetDatabase()->RetrieveAssetData(mId.value(), version, &data);
            if (res != SqlDb::Response::Success || data.empty()) {
                QMessageBox::critical(this, "Cannot Export Version", "Data for this asset version could not be retrieved.");
                return;
            }

            QString baseName;
            Statement nameStmt = GetDatabase()->PrepareStatement("SELECT Name FROM Asset WHERE Id = ?;");
            nameStmt.Bind(1, mId.value());
            if (nameStmt.Step() == SQLITE_ROW)
                baseName = SanitizeFileName(QString::fromStdString(nameStmt.GetStringFromColumnIndex(0)));
            if (baseName.isEmpty())
                baseName = QString::number(mId.value());

            QString ext = DetectAssetExtension(data);
            QString suggested = QString("%1_%2_%3.%4").arg(baseName).arg(mId.value()).arg(version).arg(ext);

            QString fullPath = QFileDialog::getSaveFileName(this,
                QString("Export Asset %1 Version %2").arg(mId.value()).arg(version), suggested, "All Files (*)");
            if (fullPath.isEmpty())
                return;

            QFile file(fullPath);
            if (!file.open(QIODevice::WriteOnly)) {
                QMessageBox::critical(this, "Cannot Export Version", "Failed to export because the file could not be opened.");
                return;
            }
            qint64 written = file.write(reinterpret_cast<const char*>(data.data()), static_cast<qint64>(data.size()));
            file.close();
            if (written != static_cast<qint64>(data.size())) {
                QMessageBox::critical(this, "Cannot Export Version", "Failed to export because the file could not be written to.");
                return;
            }
        });

        connect(del, &QAction::triggered, [this, index]() {
            QMessageBox::StandardButton button = QMessageBox::warning(this, "Delete Version", "Are you sure you want to delete this version of the item?", QMessageBox::Yes | QMessageBox::No);
            if (button != QMessageBox::Yes)
                return;

            int row = index.row();
            QStandardItem* versionColumn = mAsset_DataModel->item(row, 1);

            bool isPendingAdd = versionColumn->data(Qt::UserRole).toBool();
            if (isPendingAdd) {
                QString filePath = versionColumn->data(Qt::UserRole + 1).toString();
                auto it = std::find(mAsset_DataPendingFiles.begin(), mAsset_DataPendingFiles.end(), filePath);
                if (it != mAsset_DataPendingFiles.end())
                    mAsset_DataPendingFiles.erase(it);
                mAsset_MediaPreviewLoaded = false;
            } else {
                bool ok;
                int version = versionColumn->text().toInt(&ok);
                if (!ok) {
                    QMessageBox::critical(this, "Cannot Delete Version", "Failed to delete because the version column is an invalid integer.");
                    return;
                }

                mAsset_DataPendingDeleteVersions.push_back(version);
            }
            mAsset_DataModel->removeRow(row);
            Asset_RenumberPendingDataRows();
        });

        myMenu.exec(globalPos);
    });

    if (mId.has_value()) {
        Statement stmt = GetDatabase()->PrepareStatement("SELECT ImageId FROM Asset WHERE Id = ?;");
        stmt.Bind(1, mId.value());
        if (stmt.Step() == SQLITE_ROW) {
            int64_t imageId = stmt.GetInt64FromColumnIndex(0);
            mImageIdInput->setText(QString::number(imageId));
        }

        Statement dataInfoStmt = GetDatabase()->PrepareStatement("SELECT Version, DataHash FROM AssetData WHERE Id = ? ORDER BY Version DESC;");
        dataInfoStmt.Bind(1, mId.value());
        int res = dataInfoStmt.Step();
        if (res != SQLITE_DONE && res != SQLITE_ROW) {
            auto *label = new QLabel("Failed to retrieve information about data");
            dataLayout->addWidget(label);
        }
        while (res == SQLITE_ROW) {
            int version = dataInfoStmt.GetIntFromColumnIndex(0);
            std::string hash = dataInfoStmt.GetStringFromColumnIndex(1);

            auto *versionItem = new QStandardItem(QString::number(version));
            versionItem->setData(false, Qt::UserRole); // false = not a pending-add
            QList<QStandardItem*> row;
            row
                << new QStandardItem("")
                << versionItem
                << new QStandardItem(QString::fromStdString(hash))
                << new QStandardItem("N/A");
            mAsset_DataModel->appendRow(row);
            res = dataInfoStmt.Step();
        }
    }

    auto *dataButton = new QPushButton("Add Data");
    connect(dataButton, &QPushButton::clicked, [this]() {
        QString filePath = QFileDialog::getOpenFileName(this, "Add Data", QString(), "Anything (*.*)");
        if (!filePath.isEmpty())
            Asset_AddDataFile(filePath);
    });

    dataLayout->addWidget(mAsset_DataView);
    dataLayout->addWidget(dataButton);

    mAsset_AutoRenderThumbnailCheck = new QCheckBox("Render thumbnail automatically on save");
    mAsset_AutoRenderThumbnailCheck->setToolTip(
        "Automatically renders a 3D thumbnail (and wide place thumbnail) if no custom image or thumbnail is set.");
    mAsset_AutoRenderThumbnailCheck->setChecked(!mId.has_value() || !GetDatabase()->HasThumbnail(mId.value()));
    dataLayout->addWidget(mAsset_AutoRenderThumbnailCheck);

    // A saved asset can be looked at in 3D and given a rendered thumbnail.
    if (mId.has_value()) {
        auto *renderRow = new QHBoxLayout();
        auto *previewButton = new QPushButton(FluentIcon("eye"), "Preview in 3D");
        auto *thumbnailButton = new QPushButton(FluentIcon("camera"), "Render Thumbnail");
        thumbnailButton->setToolTip("Render this asset and keep the picture as its thumbnail");
        connect(previewButton, &QPushButton::clicked, [this]() {
            auto *dialog = new QDialog(this);
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            dialog->setWindowTitle(QString("Preview - %1").arg(mId.value()));
            dialog->resize(760, 640);
            auto *layout = new QVBoxLayout(dialog);
            layout->setContentsMargins(0, 0, 0, 0);
            auto *viewer = new ModelViewerWidget(dialog);
            layout->addWidget(viewer);
            viewer->SetAsset(GetDatabase(), mId.value());
            dialog->show();
        });
        connect(thumbnailButton, &QPushButton::clicked, [this]() {
            QApplication::setOverrideCursor(Qt::WaitCursor);
            const SqlDb::Response res = GetDatabase()->RenderThumbnailForAsset(mId.value());
            QApplication::restoreOverrideCursor();
            if (res == SqlDb::Response::Success)
                QMessageBox::information(this, "Render Thumbnail", "The thumbnail was rendered and saved.");
            else
                QMessageBox::warning(this, "Render Thumbnail",
                    "The asset could not be rendered. It needs saved data that is a place, model or mesh, "
                    "and the database has to allow changes.");
        });
        renderRow->addWidget(previewButton);
        renderRow->addWidget(thumbnailButton);
        dataLayout->addLayout(renderRow);
    }
    dataLayout->setContentsMargins(0, 0, 0, 0);

    mContentLayout->addRow(dataFrame);
}

void ItemDialog::Asset_AddDataFile(const QString &filePath) {
    if (filePath.isEmpty())
        return;

    mAsset_DataPendingFiles.push_back(filePath); // Push onto a list of pending files so that we can add them to the database when the user clicks Save.
    // Let the preview pick up this newly-added file the next time a media type is shown.
    mAsset_MediaPreviewLoaded = false;

    // Placeholder row to visualize what it will look like to the user before clicking Save.
    // The label is filled in by the renumber pass below.
    auto *versionItem = new QStandardItem();
    versionItem->setData(true, Qt::UserRole); // true = pending-add
    versionItem->setData(filePath, Qt::UserRole + 1); // also include file path
    QList<QStandardItem*> row;
    row
        << new QStandardItem("")
        << versionItem
        << new QStandardItem("N/A")
        << new QStandardItem("N/A");
    mAsset_DataModel->appendRow(row);
    Asset_RenumberPendingDataRows();

    // Auto-fill the Name from the file stem when creating a new asset and Name is blank.
    if (mNameInput->text().trimmed().isEmpty()) {
        QString stem = QFileInfo(filePath).completeBaseName();
        if (!stem.isEmpty())
            mNameInput->setText(stem);
    }

    // Auto set the Asset Type field to the appropriate type according to the file type.
    const std::filesystem::path stdPath(filePath.toStdString());
    Roblox::AssetType type = Asset_GetAssetTypeFromFileType(stdPath);
    if (type != Roblox::AssetType::None) {
        const int categoryIdx = MapAssetTypeToCategory(type) == AssetCategory::AvatarItem ? 1 : 0;
        if (mAsset_AssetCategoryInput->currentIndex() != categoryIdx)
            mAsset_AssetCategoryInput->setCurrentIndex(categoryIdx);
        int index = mAsset_AssetTypeInput->findData(QVariant::fromValue(type));
        if (index != -1)
            mAsset_AssetTypeInput->setCurrentIndex(index);
    }
}

void ItemDialog::Asset_AddFields_AssetType() {
    auto *db = GetDatabase();

    AddSectionHeader("Type");

    mAsset_AssetCategoryInput = new QComboBox();
    for (int i = 0; i < AssetCategoryCount; i++) {
        AssetCategory assetCategory = static_cast<AssetCategory>(i);
        std::string assetCategoryStr = AssetCategoryAsTranslatableString(assetCategory);
        mAsset_AssetCategoryInput->addItem(QString::fromStdString(assetCategoryStr));
    }
    mContentLayout->addRow("Category", mAsset_AssetCategoryInput);

    mAsset_AssetTypeInput = new QComboBox();
    connect(mAsset_AssetCategoryInput, &QComboBox::currentIndexChanged, [this](int index) {
        mAsset_AssetTypeInput->clear();
        AssetCategory assetCategory = static_cast<AssetCategory>(index);
        for (int i = 0; i < Roblox::AssetTypeCount; i++) {
            Roblox::AssetType assetType = static_cast<Roblox::AssetType>(i);
            std::string assetTypeStr = Roblox::AssetTypeAsTranslatableString(assetType);
            if (MapAssetTypeToCategory(assetType) == assetCategory && assetTypeStr.compare("None") != 0) {
                mAsset_AssetTypeInput->addItem(QString::fromStdString(assetTypeStr), QVariant::fromValue(assetType));
            }
        }
    });
    connect(mAsset_AssetTypeInput, &QComboBox::currentIndexChanged, [this](int index) {
        Roblox::AssetType assetType = mAsset_AssetTypeInput->itemData(index).value<Roblox::AssetType>();
        Asset_SetVisibilityOfAssetTypeWidgets(assetType);
    });
    mContentLayout->addRow("Type", mAsset_AssetTypeInput);

    Asset_AddFields_Place();

    // in order to fire the events we attached above without manual user intervention
    emit mAsset_AssetCategoryInput->currentIndexChanged(0);
    emit mAsset_AssetTypeInput->currentIndexChanged(0);

    Roblox::AssetType type = Roblox::AssetType::Model;

    // deserialize asset type
    if (mId.has_value()) {
        Statement stmt = db->PrepareStatement("SELECT Type FROM Asset WHERE Id = ?;");
        stmt.Bind(1, mId.value());
        if (stmt.Step() == SQLITE_ROW)
            type = static_cast<Roblox::AssetType>(stmt.GetIntFromColumnIndex(0));
    }

    if (MapAssetTypeToCategory(type) == AssetCategory::AvatarItem) {
        mAsset_AssetCategoryInput->setCurrentIndex(1); // 1 because that's where the avatar item category is
    }

    int index = mAsset_AssetTypeInput->findData(QVariant::fromValue(type));
    if (index != -1)
        mAsset_AssetTypeInput->setCurrentIndex(index);
}

void ItemDialog::Asset_AddFields_Place() {
    mAsset_Place_ThumbnailFrame = new QFrame();
    auto *thumbnailLayout = new QVBoxLayout(mAsset_Place_ThumbnailFrame);

    mAsset_Place_ThumbnailList = new QListWidget();
    mAsset_Place_ThumbnailList->setIconSize(QSize(64, 64));

    // Right-click a thumbnail to remove it.
    mAsset_Place_ThumbnailList->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(mAsset_Place_ThumbnailList, &QListWidget::customContextMenuRequested, [this](const QPoint &point) {
        QListWidgetItem* item = mAsset_Place_ThumbnailList->itemAt(point);
        if (item == nullptr)
            return;

        QMenu menu;
        QAction* del = menu.addAction(FluentIcon("dismiss"), "Remove Thumbnail");
        connect(del, &QAction::triggered, [this, item]() {
            int64_t thumbnailId = item->data(Qt::UserRole).toLongLong();
            bool isPendingAdd = item->data(Qt::UserRole + 1).toBool();
            if (isPendingAdd) {
                mAsset_Place_DataPendingThumbnails.removeAll(thumbnailId);
            } else {
                mAsset_Place_DataPendingDeleteThumbnails.push_back(thumbnailId);
            }
            delete mAsset_Place_ThumbnailList->takeItem(mAsset_Place_ThumbnailList->row(item));
        });
        menu.exec(mAsset_Place_ThumbnailList->viewport()->mapToGlobal(point));
    });

    // Populate the existing thumbnails for this place. Placeholder rows (a game with no thumbnails of
    // its own, carried as an AutogeneratedThumbnailHash blob) are auto-generated, not user-editable, so
    // they are excluded from the editor list.
    if (mId.has_value()) {
        Statement stmt = GetDatabase()->PrepareStatement("SELECT Thumbnail FROM AssetPlaceThumbnail WHERE Id = ? AND AutogeneratedThumbnailHash IS NULL;");
        stmt.Bind(1, mId.value());
        while (stmt.Step() == SQLITE_ROW) {
            if (stmt.IsColumnIndexNull(0))
                continue;
            Asset_AddThumbnailToList(stmt.GetInt64FromColumnIndex(0), false);
        }
    }

    mAsset_Place_UploadThumbnailButton = new QPushButton("Upload Thumbnail");
    connect(mAsset_Place_UploadThumbnailButton, &QPushButton::clicked, [this]() {
        QString filePath = QFileDialog::getOpenFileName(
            this,
            "Upload Thumbnail",
            QString(),
            "Image File (*.png *.jpg *.jpeg *.bmp *.gif)"
        );
        if (filePath.isEmpty())
            return;

        std::optional<int64_t> thumbnailId = CreateImageAssetFromFile(filePath);
        if (!thumbnailId.has_value())
            return;

        mAsset_Place_DataPendingThumbnails.push_back(thumbnailId.value());
        Asset_AddThumbnailToList(thumbnailId.value(), true);
    });

    mAsset_Place_AddThumbnailFromExistingImageButton = new QPushButton("Add Thumbnail From Existing Image");
    connect(mAsset_Place_AddThumbnailFromExistingImageButton, &QPushButton::clicked, [this]() {
        std::optional<int64_t> thumbnailId = ItemOpenSaveDialog::GetOpenId(this, GetDatabase(), ItemType::Asset, Roblox::AssetType::Image, true);
        if (!thumbnailId.has_value())
            return;

        // Don't allow the same image to be added twice (the table's key is (Id, Thumbnail)).
        if (mAsset_Place_DataPendingThumbnails.contains(thumbnailId.value())) {
            QMessageBox::information(this, "Already Added", "That image is already a thumbnail for this place.");
            return;
        }
        for (int i = 0; i < mAsset_Place_ThumbnailList->count(); i++) {
            if (mAsset_Place_ThumbnailList->item(i)->data(Qt::UserRole).toLongLong() == thumbnailId.value()) {
                QMessageBox::information(this, "Already Added", "That image is already a thumbnail for this place.");
                return;
            }
        }

        mAsset_Place_DataPendingThumbnails.push_back(thumbnailId.value());
        // If it was queued for deletion this session, adding it back cancels that.
        mAsset_Place_DataPendingDeleteThumbnails.removeAll(thumbnailId.value());
        Asset_AddThumbnailToList(thumbnailId.value(), true);
    });

    thumbnailLayout->addWidget(mAsset_Place_ThumbnailList);
    thumbnailLayout->addWidget(mAsset_Place_UploadThumbnailButton);
    thumbnailLayout->addWidget(mAsset_Place_AddThumbnailFromExistingImageButton);
    thumbnailLayout->setContentsMargins(0, 0, 0, 0);

    mContentLayout->addRow("Thumbnails", mAsset_Place_ThumbnailFrame);

    // ---- Place settings (AssetPlaceAttributes + AssetPlaceGearType) ----
    int64_t maxPlayers = mId.has_value() ? 0 : 16;
    bool allowDirectAccess = false;
    int gearGenrePermission = static_cast<int>(Roblox::GearGenreSetting::AllGenres);
    if (mId.has_value()) {
        Statement stmt = GetDatabase()->PrepareStatement("SELECT MaxPlayers, AllowDirectAccess, GearGenrePermission FROM AssetPlaceAttributes WHERE Id = ?;");
        stmt.Bind(1, mId.value());
        if (stmt.Step() == SQLITE_ROW) {
            maxPlayers = stmt.GetInt64FromColumnIndex(0);
            allowDirectAccess = stmt.GetIntFromColumnIndex(1);
            gearGenrePermission = stmt.GetIntFromColumnIndex(2);
        }
    }

    QList<int> enabledGearTypes;
    if (mId.has_value()) {
        Statement stmt = GetDatabase()->PrepareStatement("SELECT GearType FROM AssetPlaceGearType WHERE Id = ?;");
        stmt.Bind(1, mId.value());
        while (stmt.Step() == SQLITE_ROW)
            enabledGearTypes.push_back(stmt.GetIntFromColumnIndex(0));
    }

    mAsset_Place_AttributesGroup = new QGroupBox("Place Settings");
    auto *attrForm = new QFormLayout(mAsset_Place_AttributesGroup);

    mAsset_Place_UniverseCombo = nullptr;
    if (!mId.has_value()) {
        mAsset_Place_UniverseCombo = new QComboBox();
        mAsset_Place_UniverseCombo->setToolTip(
            "Games in noobWarrior are launched through a Universe. Choose an existing Universe or create one automatically with this Place as its Start Place.");
        mAsset_Place_UniverseCombo->addItem("Create new Universe with this name", QVariant::fromValue<qlonglong>(-1));
        mAsset_Place_UniverseCombo->addItem("None (standalone Place)", QVariant::fromValue<qlonglong>(0));

        Statement univStmt = GetDatabase()->PrepareStatement("SELECT Id, Name FROM Universe ORDER BY Created DESC;");
        while (univStmt.Step() == SQLITE_ROW) {
            int64_t uId = univStmt.GetInt64FromColumnIndex(0);
            QString uName = QString::fromStdString(univStmt.GetStringFromColumnIndex(1));
            mAsset_Place_UniverseCombo->addItem(QString("Add to: %1 (%2)").arg(uName).arg(uId), QVariant::fromValue<qlonglong>(uId));
        }

        if (mSuppressUniverseLink) {
            mAsset_Place_UniverseCombo->setCurrentIndex(1);
            mAsset_Place_UniverseCombo->setEnabled(false);
        }
        attrForm->addRow("Universe", mAsset_Place_UniverseCombo);
    }

    mAsset_Place_MaxPlayersInput = new QLineEdit(QString::number(maxPlayers));
    mAsset_Place_MaxPlayersInput->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9]*"), mAsset_Place_MaxPlayersInput));
    attrForm->addRow("Max Players", mAsset_Place_MaxPlayersInput);

    mAsset_Place_AllowDirectAccessInput = new QCheckBox();
    mAsset_Place_AllowDirectAccessInput->setChecked(allowDirectAccess);
    attrForm->addRow("Allow Direct Access", mAsset_Place_AllowDirectAccessInput);

    mAsset_Place_GearGenreInput = new QComboBox();
    mAsset_Place_GearGenreInput->addItem("All Genres", static_cast<int>(Roblox::GearGenreSetting::AllGenres));
    mAsset_Place_GearGenreInput->addItem("Matching Genre Only", static_cast<int>(Roblox::GearGenreSetting::MatchingGenreOnly));
    int gearGenreIdx = mAsset_Place_GearGenreInput->findData(gearGenrePermission);
    if (gearGenreIdx != -1)
        mAsset_Place_GearGenreInput->setCurrentIndex(gearGenreIdx);
    attrForm->addRow("Gear Genre", mAsset_Place_GearGenreInput);

    auto *gearGroup = new QGroupBox("Allowed Gear Types");
    auto *gearLayout = new QVBoxLayout(gearGroup);
    mAsset_Place_GearTypeChecks.clear();
    const std::pair<Roblox::GearType, const char*> gearTypeOptions[] = {
        {Roblox::GearType::MeleeWeapons, "Melee Weapons"},
        {Roblox::GearType::RangedWeapons, "Ranged Weapons"},
        {Roblox::GearType::Explosives, "Explosives"},
        {Roblox::GearType::PowerUps, "Power Ups"},
        {Roblox::GearType::NavigationEnhancers, "Navigation Enhancers"},
        {Roblox::GearType::MusicalInstruments, "Musical Instruments"},
        {Roblox::GearType::SocialItems, "Social Items"},
        {Roblox::GearType::BuildingTools, "Building Tools"},
        {Roblox::GearType::Transport, "Transport"},
    };
    for (const auto &[type, label] : gearTypeOptions) {
        auto *check = new QCheckBox(label);
        check->setProperty("gearType", static_cast<int>(type));
        check->setChecked(enabledGearTypes.contains(static_cast<int>(type)));
        gearLayout->addWidget(check);
        mAsset_Place_GearTypeChecks.push_back(check);
    }
    attrForm->addRow(gearGroup);

    mContentLayout->addRow(mAsset_Place_AttributesGroup);
    mContentLayout->addRow(MakeEngineGroup("Asset"));
}

void ItemDialog::Asset_RenumberPendingDataRows() {
    int highest = 0;
    for (int version : mAsset_DataPendingDeleteVersions)
        highest = std::max(highest, version);
    for (int row = 0; row < mAsset_DataModel->rowCount(); row++) {
        QStandardItem *item = mAsset_DataModel->item(row, 1);
        if (item->data(Qt::UserRole).toBool())
            continue; // Pending rows have no version number of their own yet.
        highest = std::max(highest, item->text().toInt());
    }

    int next = highest + 1;
    for (int row = 0; row < mAsset_DataModel->rowCount(); row++) {
        QStandardItem *item = mAsset_DataModel->item(row, 1);
        if (!item->data(Qt::UserRole).toBool())
            continue;
        item->setText("(Pending) " + QString::number(next));
        next++;
    }
}

void ItemDialog::Asset_AddThumbnailToList(int64_t thumbnailId, bool pendingAdd) {
    auto *listItem = new QListWidgetItem();
    listItem->setText(pendingAdd
        ? QString("(Pending) Image %1").arg(thumbnailId)
        : QString("Image %1").arg(thumbnailId));
    listItem->setData(Qt::UserRole, static_cast<qlonglong>(thumbnailId));
    listItem->setData(Qt::UserRole + 1, pendingAdd);

    std::vector<unsigned char> data = GetDatabase()->RetrieveImageData(ItemType::Asset, thumbnailId);
    QImage image;
    if (image.loadFromData(data))
        listItem->setIcon(QPixmap::fromImage(image));

    mAsset_Place_ThumbnailList->addItem(listItem);
}

void ItemDialog::Asset_SetVisibilityOfAssetTypeWidgets(Roblox::AssetType type) {
    // mAsset_Place_ThumbnailFrame->setVisible(type == Roblox::AssetType::Place);
    mUploadImageButton->setVisible(type == Roblox::AssetType::Place);
    mUseExistingImageButton->setVisible(type == Roblox::AssetType::Place);
    mContentLayout->setRowVisible(mImageIdInput, type == Roblox::AssetType::Place);
    mContentLayout->setRowVisible(mAsset_Place_ThumbnailFrame, type == Roblox::AssetType::Place);
    mContentLayout->setRowVisible(mAsset_Place_AttributesGroup, type == Roblox::AssetType::Place);
    if (mEngineGroup != nullptr)
        mContentLayout->setRowVisible(mEngineGroup, type == Roblox::AssetType::Place);

    if (mAsset_AutoRenderThumbnailCheck != nullptr) {
        bool renderable = type == Roblox::AssetType::Place
            || type == Roblox::AssetType::Model
            || type == Roblox::AssetType::Mesh
            || type == Roblox::AssetType::MeshPart;
        mAsset_AutoRenderThumbnailCheck->setVisible(renderable);
    }

    // The media preview frame may not exist yet (this runs once during the asset-type setup, before
    // Asset_AddFields_MediaPreview builds it); guard accordingly.
    if (mAsset_MediaFrame != nullptr) {
        bool isAudio = type == Roblox::AssetType::Audio;
        bool isVideo = type == Roblox::AssetType::Video;
        bool isMedia = isAudio || isVideo;

        mContentLayout->setRowVisible(mAsset_MediaFrame, isMedia);
        mAsset_MediaVideoWidget->setVisible(isVideo); // audio gets just the transport controls

        if (isMedia) {
            Asset_LoadMediaPreview();
        } else if (mAsset_MediaPlayer != nullptr) {
            mAsset_MediaPlayer->stop();
        }
    }
    RebuildSectionList();
}

void ItemDialog::Asset_AddFields_MediaPreview() {
    mAsset_PreviewHeader = AddSectionHeader("Preview");

    mAsset_MediaFrame = new QFrame();
    auto *layout = new QVBoxLayout(mAsset_MediaFrame);
    layout->setContentsMargins(0, 0, 0, 0);

    mAsset_MediaPlayer = new QMediaPlayer(this);
    mAsset_MediaAudioOutput = new QAudioOutput(this);
    mAsset_MediaPlayer->setAudioOutput(mAsset_MediaAudioOutput);
    mAsset_MediaAudioOutput->setVolume(1.0f);

    mAsset_MediaVideoWidget = new QVideoWidget();
    mAsset_MediaVideoWidget->setMinimumHeight(180);
    mAsset_MediaPlayer->setVideoOutput(mAsset_MediaVideoWidget);
    layout->addWidget(mAsset_MediaVideoWidget);

    // Transport controls: play/pause toggle, a seek slider (takes the spare width), and a volume slider.
    auto *controls = new QHBoxLayout();
    mAsset_MediaPlayButton = new QPushButton("Play");
    mAsset_MediaSeekSlider = new QSlider(Qt::Horizontal);
    mAsset_MediaSeekSlider->setRange(0, 0);

    auto *volumeIcon = new QLabel();
    volumeIcon->setPixmap(FluentIcon("speaker_2").pixmap(16, 16));
    mAsset_MediaVolumeSlider = new QSlider(Qt::Horizontal);
    mAsset_MediaVolumeSlider->setRange(0, 100);
    mAsset_MediaVolumeSlider->setValue(100);
    mAsset_MediaVolumeSlider->setFixedWidth(90);
    mAsset_MediaVolumeSlider->setToolTip("Volume");

    controls->addWidget(mAsset_MediaPlayButton);
    controls->addWidget(mAsset_MediaSeekSlider, 1);
    controls->addWidget(volumeIcon);
    controls->addWidget(mAsset_MediaVolumeSlider);
    layout->addLayout(controls);

    mAsset_MediaStatusLabel = new QLabel();
    mAsset_MediaStatusLabel->setWordWrap(true);
    layout->addWidget(mAsset_MediaStatusLabel);

    connect(mAsset_MediaPlayButton, &QPushButton::clicked, [this]() {
        if (mAsset_MediaPlayer->playbackState() == QMediaPlayer::PlayingState)
            mAsset_MediaPlayer->pause();
        else
            mAsset_MediaPlayer->play();
    });
    connect(mAsset_MediaPlayer, &QMediaPlayer::playbackStateChanged, [this](QMediaPlayer::PlaybackState state) {
        mAsset_MediaPlayButton->setText(state == QMediaPlayer::PlayingState ? "Pause" : "Play");
    });
    connect(mAsset_MediaPlayer, &QMediaPlayer::durationChanged, [this](qint64 duration) {
        mAsset_MediaSeekSlider->setRange(0, static_cast<int>(duration));
    });
    connect(mAsset_MediaPlayer, &QMediaPlayer::positionChanged, [this](qint64 position) {
        if (!mAsset_MediaSeekSlider->isSliderDown())
            mAsset_MediaSeekSlider->setValue(static_cast<int>(position));
    });
    connect(mAsset_MediaSeekSlider, &QSlider::sliderMoved, [this](int value) {
        mAsset_MediaPlayer->setPosition(value);
    });
    connect(mAsset_MediaVolumeSlider, &QSlider::valueChanged, [this](int value) {
        // Map the linear 0-100 slider onto a perceptual (logarithmic) volume curve.
        float linear = QAudio::convertVolume(value / 100.0f,
            QAudio::LogarithmicVolumeScale, QAudio::LinearVolumeScale);
        mAsset_MediaAudioOutput->setVolume(linear);
    });
    connect(mAsset_MediaPlayer, &QMediaPlayer::errorOccurred, [this](QMediaPlayer::Error error, const QString &errorString) {
        if (error != QMediaPlayer::NoError)
            mAsset_MediaStatusLabel->setText("Playback error: " + errorString);
    });

    mContentLayout->addRow(mAsset_MediaFrame);

    // The widgets exist now, so sync their visibility (and lazily load) to the current asset type.
    Asset_SetVisibilityOfAssetTypeWidgets(mAsset_AssetTypeInput->currentData().value<Roblox::AssetType>());
}

void ItemDialog::Asset_LoadMediaPreview() {
    if (mAsset_MediaPreviewLoaded || mAsset_MediaPlayer == nullptr)
        return;

    // A freshly-added, not-yet-saved file can be played straight from disk.
    if (!mAsset_DataPendingFiles.isEmpty()) {
        mAsset_MediaPlayer->setSource(QUrl::fromLocalFile(mAsset_DataPendingFiles.last()));
        mAsset_MediaStatusLabel->clear();
        mAsset_MediaPreviewLoaded = true;
        return;
    }

    if (!mId.has_value()) {
        mAsset_MediaStatusLabel->setText("Add data and save the asset to preview it.");
        return;
    }

    std::vector<unsigned char> data;
    SqlDb::Response res = GetDatabase()->RetrieveDecodedAssetData(mId.value(), 0, &data);
    if (res != SqlDb::Response::Success || data.empty()) {
        mAsset_MediaStatusLabel->setText("No data to preview.");
        return;
    }
    
    mAsset_MediaTempFile = new QTemporaryFile(this);
    mAsset_MediaTempFile->setFileTemplate(QDir::tempPath() + "/nwpreview_XXXXXX." + DetectAssetExtension(data));
    if (!mAsset_MediaTempFile->open()) {
        mAsset_MediaStatusLabel->setText("Failed to create a temporary file for preview.");
        return;
    }
    mAsset_MediaTempFile->write(reinterpret_cast<const char*>(data.data()), static_cast<qint64>(data.size()));
    mAsset_MediaTempFile->flush();
    mAsset_MediaTempFile->close();

    mAsset_MediaPlayer->setSource(QUrl::fromLocalFile(mAsset_MediaTempFile->fileName()));
    mAsset_MediaStatusLabel->clear();
    mAsset_MediaPreviewLoaded = true;
}

Roblox::AssetType ItemDialog::Asset_GetAssetTypeFromFileType(const std::filesystem::path &path) {
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    if (ext == ".rbxl" || ext == ".rbxlx")
        return Roblox::AssetType::Place;
    if (ext == ".rbxm" || ext == ".rbxmx")
        return Roblox::AssetType::Model;
    if (ext == ".mesh")
        return Roblox::AssetType::Mesh;
    if (ext == ".lua" || ext == ".luau")
        return Roblox::AssetType::Lua;
    if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".gif" ||
        ext == ".webp" || ext == ".tga" || ext == ".dds" || ext == ".ktx")
        return Roblox::AssetType::Image;
    if (ext == ".ogg" || ext == ".mp3" || ext == ".wav" || ext == ".flac")
        return Roblox::AssetType::Audio;
    if (ext == ".mp4" || ext == ".webm" || ext == ".mov")
        return Roblox::AssetType::Video;

    std::ifstream ifs(path, std::ios::binary);
    if (ifs.fail())
        return Roblox::AssetType::None;
    std::vector<unsigned char> buf(64);
    ifs.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    buf.resize(static_cast<size_t>(ifs.gcount()));
    if (buf.empty())
        return Roblox::AssetType::None;

    QString detected = DetectAssetExtension(buf);
    if (detected == "rbxm" || detected == "rbxmx")
        return Roblox::AssetType::Model;
    if (detected == "mesh")
        return Roblox::AssetType::Mesh;
    if (detected == "png" || detected == "jpg" || detected == "gif" || detected == "bmp" ||
        detected == "webp" || detected == "dds" || detected == "ktx")
        return Roblox::AssetType::Image;
    if (detected == "ogg" || detected == "mp3" || detected == "wav" || detected == "flac")
        return Roblox::AssetType::Audio;
    if (detected == "mp4" || detected == "webm")
        return Roblox::AssetType::Video;

    return Roblox::AssetType::None;
}

static constexpr const char* sTablesThatNeedToBeUpdated[] = {
    "AssetData",
    "AssetHistorical",
    "AssetMicrotransaction",
    "AssetPlaceAttributes",
    "AssetPlaceGearType",
    "AssetPlaceThumbnail"
};

bool ItemDialog::Asset_OnSave() {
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

    std::string name = mNameInput->text().toStdString();
    std::string description = mOwned_DescriptionInput->toPlainText().toStdString();
    int64_t imageId = mImageIdInput->text().toLongLong();
    bool isPublic = mAsset_PublicInput->isChecked();
    int minMembership = mAsset_MinMembershipInput->currentData().toInt();
    bool contentRating = mAsset_ContentRatingInput->isChecked();

    Statement stmt = db->PrepareStatement(R"(
        INSERT INTO Asset (Id, Name, Description, Created, Updated, ImageId, Type, Public, MinimumMembershipLevel, ContentRatingTypeId) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
        ON CONFLICT (Id) DO UPDATE SET
            LastRecorded = (unixepoch()),
            Name = excluded.Name,
            Description = excluded.Description,
            Created = excluded.Created,
            Updated = excluded.Updated,
            ImageId = excluded.ImageId,
            Type = excluded.Type,
            Public = excluded.Public,
            MinimumMembershipLevel = excluded.MinimumMembershipLevel,
            ContentRatingTypeId = excluded.ContentRatingTypeId;
    )");
    stmt.Bind(1, newId);
    stmt.Bind(2, name);
    stmt.Bind(3, description);
    stmt.Bind(4, static_cast<int64_t>(mOwned_CreatedInput->dateTime().toSecsSinceEpoch()));
    stmt.Bind(5, static_cast<int64_t>(mOwned_UpdatedInput->dateTime().toSecsSinceEpoch()));
    stmt.Bind(6, imageId);
    stmt.Bind(7, static_cast<int>(mAsset_AssetTypeInput->currentData().value<Roblox::AssetType>()));
    stmt.Bind(8, isPublic);
    stmt.Bind(9, minMembership);
    stmt.Bind(10, contentRating);
    if (stmt.Step() != SQLITE_DONE) {
        QMessageBox::critical(this, "Failed to Save Changes", QString("Saving changes to the database failed.\nLast error message: %1").arg(QString::fromStdString(db->GetLastErrorMsg())), QMessageBox::Ok);
        return false;
    }

    // Persist asset statistics into the AssetHistorical table.
    {
        bool isNew = mAsset_IsNewInput->isChecked();
        int64_t sales = mAsset_SalesInput->text().toLongLong();
        int64_t favorites = mAsset_FavoritesInput->text().toLongLong();
        int64_t likes = mAsset_LikesInput->text().toLongLong();
        int64_t dislikes = mAsset_DislikesInput->text().toLongLong();

        Statement histStmt = db->PrepareStatement(R"(
            INSERT INTO AssetHistorical (Id, IsNew, Sales, Favorites, Likes, Dislikes) VALUES (?, ?, ?, ?, ?, ?)
            ON CONFLICT (Id) DO UPDATE SET
                IsNew = excluded.IsNew,
                Sales = excluded.Sales,
                Favorites = excluded.Favorites,
                Likes = excluded.Likes,
                Dislikes = excluded.Dislikes;
        )");
        histStmt.Bind(1, newId);
        histStmt.Bind(2, isNew);
        histStmt.Bind(3, sales);
        histStmt.Bind(4, favorites);
        histStmt.Bind(5, likes);
        histStmt.Bind(6, dislikes);
        if (histStmt.Step() != SQLITE_DONE) {
            QMessageBox::critical(this, "Failed to Save Changes", QString("Saving changes to the database failed.\nLast error message: %1").arg(QString::fromStdString(db->GetLastErrorMsg())), QMessageBox::Ok);
            return false;
        }
    }

    // Persist sale info into the AssetMicrotransaction table.
    {
        int saleCurrency = mAsset_SaleCurrencyInput->currentData().toInt();
        int64_t salePrice = mAsset_SalePriceInput->text().toLongLong();
        int limitedType = mAsset_LimitedTypeInput->currentData().toInt();
        int64_t remaining = mAsset_RemainingInput->text().toLongLong();

        Statement saleStmt = db->PrepareStatement(R"(
            INSERT INTO AssetMicrotransaction (Id, CurrencyType, Price, LimitedType, Remaining) VALUES (?, ?, ?, ?, ?)
            ON CONFLICT (Id) DO UPDATE SET
                CurrencyType = excluded.CurrencyType,
                Price = excluded.Price,
                LimitedType = excluded.LimitedType,
                Remaining = excluded.Remaining;
        )");
        saleStmt.Bind(1, newId);
        saleStmt.Bind(2, saleCurrency);
        saleStmt.Bind(3, salePrice);
        saleStmt.Bind(4, limitedType);
        saleStmt.Bind(5, remaining);
        if (saleStmt.Step() != SQLITE_DONE) {
            QMessageBox::critical(this, "Failed to Save Changes", QString("Saving changes to the database failed.\nLast error message: %1").arg(QString::fromStdString(db->GetLastErrorMsg())), QMessageBox::Ok);
            return false;
        }
    }

    // Persist place-specific settings (only relevant for Place assets).
    if (mAsset_AssetTypeInput->currentData().value<Roblox::AssetType>() == Roblox::AssetType::Place) {
        if (!SaveEngineFields("Asset", newId))
            return false;
        int64_t maxPlayers = mAsset_Place_MaxPlayersInput->text().toLongLong();
        bool allowDirectAccess = mAsset_Place_AllowDirectAccessInput->isChecked();
        int gearGenrePermission = mAsset_Place_GearGenreInput->currentData().toInt();

        Statement attrStmt = db->PrepareStatement(R"(
            INSERT INTO AssetPlaceAttributes (Id, MaxPlayers, AllowDirectAccess, GearGenrePermission) VALUES (?, ?, ?, ?)
            ON CONFLICT (Id) DO UPDATE SET
                MaxPlayers = excluded.MaxPlayers,
                AllowDirectAccess = excluded.AllowDirectAccess,
                GearGenrePermission = excluded.GearGenrePermission;
        )");
        attrStmt.Bind(1, newId);
        attrStmt.Bind(2, maxPlayers);
        attrStmt.Bind(3, allowDirectAccess);
        attrStmt.Bind(4, gearGenrePermission);
        if (attrStmt.Step() != SQLITE_DONE) {
            QMessageBox::critical(this, "Failed to Save Changes", QString("Saving changes to the database failed.\nLast error message: %1").arg(QString::fromStdString(db->GetLastErrorMsg())), QMessageBox::Ok);
            return false;
        }

        // Replace the allowed gear types with the currently-checked set.
        Statement delGear = db->PrepareStatement("DELETE FROM AssetPlaceGearType WHERE Id = ?;");
        delGear.Bind(1, newId);
        if (delGear.Step() != SQLITE_DONE) {
            QMessageBox::critical(this, "Failed to Save Changes", QString("Saving changes to the database failed.\nLast error message: %1").arg(QString::fromStdString(db->GetLastErrorMsg())), QMessageBox::Ok);
            return false;
        }
        for (QCheckBox* check : mAsset_Place_GearTypeChecks) {
            if (!check->isChecked())
                continue;
            Statement insGear = db->PrepareStatement("INSERT OR IGNORE INTO AssetPlaceGearType (Id, GearType) VALUES (?, ?);");
            insGear.Bind(1, newId);
            insGear.Bind(2, check->property("gearType").toInt());
            if (insGear.Step() != SQLITE_DONE) {
                QMessageBox::critical(this, "Failed to Save Changes", QString("Saving changes to the database failed.\nLast error message: %1").arg(QString::fromStdString(db->GetLastErrorMsg())), QMessageBox::Ok);
                return false;
            }
        }
    }

    for (QString filePath : mAsset_DataPendingFiles) {
        std::filesystem::path fsPath(filePath.toStdString());
        std::string hashOutput;
        SqlDb::Response res = GetDatabase()->AddBlob(fsPath, &hashOutput);
        if (res != SqlDb::Response::Success && res != SqlDb::Response::DidNothing) {
            QString errMsg;
            switch (res) {
            default: errMsg = "The reason is unknown."; break;
            case SqlDb::Response::Busy: errMsg = "The database is busy."; break;
            case SqlDb::Response::Misuse: errMsg = "The SQLite API was misused."; break;
            case SqlDb::Response::ConstraintViolation: errMsg = "A constraint was violated."; break;
            case SqlDb::Response::BlobOpenFailed: errMsg = "Failed to open the blob."; break;
            case SqlDb::Response::BlobCompressionFailed: errMsg = "Failed to compress the given file."; break;
            }
            QMessageBox::critical(this, "Error", "Unable to add file to database\n" + errMsg);
            return false;
        }
        int nextVersion = db->GetLatestAssetVersion(newId).value_or(0) + 1;
        SqlDb::Response attachRes = db->AttachBlobHashToAsset(newId, nextVersion, hashOutput);
        if (attachRes != SqlDb::Response::Success) {
            QMessageBox::critical(this, "Failed to Save Changes",
                QString("Failed to add data.\nLast error: %1")
                    .arg(QString::fromStdString(db->GetLastErrorMsg())));
            return false;
        }
    }

    for (int version : mAsset_DataPendingDeleteVersions) {
        Statement delStmt = db->PrepareStatement("DELETE FROM AssetData WHERE Id = ? AND Version = ?;");
        delStmt.Bind(1, newId);
        delStmt.Bind(2, version);
        if (delStmt.Step() != SQLITE_DONE) {
            QMessageBox::critical(this, "Failed to Save Changes",
                QString("Failed to delete version %1.\nLast error: %2")
                    .arg(version)
                    .arg(QString::fromStdString(db->GetLastErrorMsg())));
            return false;
        }
    }

    // Persist place thumbnails (only relevant for Place assets, but harmless otherwise).
    for (int64_t thumbnailId : mAsset_Place_DataPendingDeleteThumbnails) {
        Statement delStmt = db->PrepareStatement("DELETE FROM AssetPlaceThumbnail WHERE Id = ? AND Thumbnail = ?;");
        delStmt.Bind(1, newId);
        delStmt.Bind(2, thumbnailId);
        if (delStmt.Step() != SQLITE_DONE) {
            QMessageBox::critical(this, "Failed to Save Changes",
                QString("Failed to remove thumbnail %1.\nLast error: %2")
                    .arg(thumbnailId)
                    .arg(QString::fromStdString(db->GetLastErrorMsg())));
            return false;
        }
    }

    for (int64_t thumbnailId : mAsset_Place_DataPendingThumbnails) {
        Statement insStmt = db->PrepareStatement("INSERT OR IGNORE INTO AssetPlaceThumbnail (Id, Thumbnail) VALUES (?, ?);");
        insStmt.Bind(1, newId);
        insStmt.Bind(2, thumbnailId);
        if (insStmt.Step() != SQLITE_DONE) {
            QMessageBox::critical(this, "Failed to Save Changes",
                QString("Failed to add thumbnail %1.\nLast error: %2")
                    .arg(thumbnailId)
                    .arg(QString::fromStdString(db->GetLastErrorMsg())));
            return false;
        }
    }

    const Roblox::AssetType savedAssetType = mAsset_AssetTypeInput->currentData().value<Roblox::AssetType>();

    // Optional automatic 3D thumbnail render when the asset has data and no custom image/thumbnail.
    if (mAsset_AutoRenderThumbnailCheck != nullptr && mAsset_AutoRenderThumbnailCheck->isVisible() &&
        mAsset_AutoRenderThumbnailCheck->isChecked() && db->GetLatestAssetVersion(newId).has_value() &&
        imageId == 0 && (mAsset_Place_ThumbnailList == nullptr || mAsset_Place_ThumbnailList->count() == 0)) {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        db->RenderThumbnailForAsset(newId);
        QApplication::restoreOverrideCursor();
    }

    // Link or create a Universe when saving a brand-new Place asset.
    if (!mId.has_value() && savedAssetType == Roblox::AssetType::Place &&
        mAsset_Place_UniverseCombo != nullptr && mAsset_Place_UniverseCombo->isEnabled()) {
        const int64_t choice = mAsset_Place_UniverseCombo->currentData().toLongLong();
        if (choice == -1) {
            const int64_t universeId = GameBuilder::GenerateUniqueItemId(db, ItemType::Universe);
            const int64_t createdTs = static_cast<int64_t>(mOwned_CreatedInput->dateTime().toSecsSinceEpoch());
            const int64_t updatedTs = static_cast<int64_t>(mOwned_UpdatedInput->dateTime().toSecsSinceEpoch());

            Statement univStmt = db->PrepareStatement(R"(
                INSERT INTO Universe (Id, Name, Created, Updated, StartPlaceId, UserId, GroupId, Active, Visits)
                VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?);
            )");
            univStmt.Bind(1, universeId);
            univStmt.Bind(2, name);
            univStmt.Bind(3, createdTs);
            univStmt.Bind(4, updatedTs);
            univStmt.Bind(5, newId);
            univStmt.Bind(6, static_cast<int64_t>(0));
            univStmt.Bind(7, static_cast<int64_t>(0));
            univStmt.Bind(8, true);
            univStmt.Bind(9, static_cast<int64_t>(0));
            if (univStmt.Step() == SQLITE_DONE) {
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
                miscStmt.Step();

                db->AddPlaceToUniverse(universeId, newId);
                mAsset_CreatedUniverseId = universeId;
            }
        } else if (choice > 0) {
            db->AddPlaceToUniverse(choice, newId);
            if (!db->GetStartPlaceIdForUniverse(choice).has_value()) {
                Statement setStartStmt = db->PrepareStatement("UPDATE Universe SET StartPlaceId = ? WHERE Id = ?;");
                setStartStmt.Bind(1, newId);
                setStartStmt.Bind(2, choice);
                setStartStmt.Step();
            }
        }
    }
    return true;
}
