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
// File: UniverseTreeWidget.cpp
// Started by: Hattozo
// Started on: 5/6/2026
// Description:
#include "UniverseTreeWidget.h"
#include <QPainter>
#include <QStyledItemDelegate>
#include <algorithm>
#include <qnamespace.h>

using namespace NoobWarrior;

namespace {
class UniverseItemDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        size.setHeight(size.height() + 8);
        return size;
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        QStyledItemDelegate::paint(painter, option, index);
        const bool isDark = option.palette.color(QPalette::Base).lightness() < 128;
        const QColor sep = isDark ? QColor(255, 255, 255, 28) : QColor(0, 0, 0, 28);
        painter->save();
        painter->setPen(sep);
        painter->drawLine(option.rect.bottomLeft(), option.rect.bottomRight());
        painter->restore();
    }
};
}

UniverseTreeWidget::UniverseTreeWidget(QWidget *parent) : QTreeWidget(parent) {
    setSelectionMode(QAbstractItemView::SingleSelection);
    setHeaderLabel("Name");
    setIconSize(QSize(48, 48));
    setItemDelegate(new UniverseItemDelegate(this));
}

void UniverseTreeWidget::Populate(EmuDb* db) {
    clear();
    if (db == nullptr)
        return;

    Statement universePlacesStmt = db->PrepareStatement("SELECT Id, StartPlaceId, Name FROM Universe;");
    while (universePlacesStmt.Step() == SQLITE_ROW) {
        int64_t id = universePlacesStmt.GetInt64FromColumnIndex(0);
        bool hasStartPlaceColumn = !universePlacesStmt.IsColumnIndexNull(1);
        int64_t startPlaceId = hasStartPlaceColumn ? universePlacesStmt.GetInt64FromColumnIndex(1) : 0;
        QString name = QString::fromStdString(universePlacesStmt.GetStringFromColumnIndex(2));

        std::vector<unsigned char> iconData = db->RetrieveImageData(ItemType::Universe, id);
        QPixmap pixmap;
        pixmap.loadFromData(iconData.data(), static_cast<uint>(iconData.size()));
        QIcon icon = pixmap;

        auto *universeItem = new QTreeWidgetItem(this);
        universeItem->setData(0, PlaceIdRole, QVariant::fromValue<int64_t>(startPlaceId));
        universeItem->setData(0, IssueRole, static_cast<int>(Issue::None));
        universeItem->setData(0, UniverseIdRole, QVariant::fromValue<int64_t>(id));
        universeItem->setText(0, name);
        universeItem->setIcon(0, icon);

        std::vector<int64_t> placeIds;
        Statement getPlaceIdStmt = db->PrepareStatement("SELECT PlaceId FROM UniversePlace WHERE Id = ?;");
        getPlaceIdStmt.Bind(1, id);
        while (getPlaceIdStmt.Step() == SQLITE_ROW) {
            placeIds.push_back(getPlaceIdStmt.GetInt64FromColumnIndex(0));
        }

        // If StartPlaceId is set and valid but wasn't listed in UniversePlace, still include it so the tree matches runtime behavior.
        if (hasStartPlaceColumn && startPlaceId != 0 &&
            std::find(placeIds.begin(), placeIds.end(), startPlaceId) == placeIds.end() &&
            db->DoesItemExist(ItemType::Asset, startPlaceId)) {
            placeIds.insert(placeIds.begin(), startPlaceId);
        }

        bool startPlaceValid = hasStartPlaceColumn && startPlaceId != 0 && db->DoesItemExist(ItemType::Asset, startPlaceId);

        for (int64_t placeId : placeIds) {
            auto *placeItem = new QTreeWidgetItem();
            placeItem->setData(0, PlaceIdRole, QVariant::fromValue<int64_t>(placeId));
            placeItem->setData(0, IssueRole, static_cast<int>(Issue::None));
            placeItem->setData(0, UniverseIdRole, QVariant::fromValue<int64_t>(id));
            placeItem->setData(0, PlaceCountRole, 1);
            universeItem->addChild(placeItem);

            Statement getPlaceNameStmt = db->PrepareStatement("SELECT Name FROM Asset WHERE Id = ?;");
            getPlaceNameStmt.Bind(1, placeId);
            int res = getPlaceNameStmt.Step();

            if (res == SQLITE_ROW) {
                std::vector<unsigned char> placeIconData = db->RetrieveImageData(ItemType::Asset, placeId);
                QPixmap placePixmap;
                placePixmap.loadFromData(placeIconData.data(), static_cast<uint>(placeIconData.size()));
                QIcon placeIcon = placePixmap;

                QString placeName = QString::fromStdString(getPlaceNameStmt.GetStringFromColumnIndex(0));
                if (startPlaceValid && placeId == startPlaceId) {
                    QFont bold = placeItem->font(0);
                    bold.setBold(true);
                    placeItem->setFont(0, bold);
                    placeItem->setToolTip(0, "Start Place");
                }
                placeItem->setText(0, placeName);
                placeItem->setIcon(0, placeIcon);
            } else {
                placeItem->setText(0, "Missing Place");
            }
        }

        const int placeCount = static_cast<int>(placeIds.size());
        universeItem->setData(0, PlaceCountRole, placeCount);

        if (placeCount == 0) {
            universeItem->setData(0, PlaceIdRole, QVariant::fromValue<int64_t>(0));
            universeItem->setData(0, IssueRole, static_cast<int>(Issue::NoPlaces));
            universeItem->setToolTip(0, "This universe does not contain any places.");
        } else if (!startPlaceValid) {
            universeItem->setData(0, IssueRole, static_cast<int>(Issue::NoStartPlace));
            if (placeCount == 1) {
                // Fall back to the single place so the user isn't blocked or shown a false "No place found" card.
                universeItem->setData(0, PlaceIdRole, QVariant::fromValue<int64_t>(placeIds[0]));
                universeItem->setToolTip(0, "No Start Place is set; using the universe's only place.");
            } else {
                universeItem->setData(0, PlaceIdRole, QVariant::fromValue<int64_t>(0));
                universeItem->setToolTip(0, "This universe has multiple places, but no Start Place is set.");
            }
        }
    }
}

std::optional<int64_t> UniverseTreeWidget::GetSelectedPlaceId() {
    QList<QTreeWidgetItem*> items = selectedItems();
    if (items.isEmpty())
        return std::nullopt;

    QTreeWidgetItem* item = items.at(0);
    int64_t placeId = item->data(0, PlaceIdRole).toLongLong();
    if (placeId == 0)
        return std::nullopt;
    return placeId;
}

std::optional<int64_t> UniverseTreeWidget::GetSelectedUniverseId() {
    QList<QTreeWidgetItem*> items = selectedItems();
    if (items.isEmpty())
        return std::nullopt;

    int64_t universeId = items.at(0)->data(0, UniverseIdRole).toLongLong();
    if (universeId == 0)
        return std::nullopt;
    return universeId;
}

UniverseTreeWidget::Issue UniverseTreeWidget::GetSelectedIssue() {
    QList<QTreeWidgetItem*> items = selectedItems();
    if (items.isEmpty())
        return Issue::None;
    return static_cast<Issue>(items.at(0)->data(0, IssueRole).toInt());
}

int UniverseTreeWidget::GetSelectedPlaceCount() {
    QList<QTreeWidgetItem*> items = selectedItems();
    if (items.isEmpty())
        return 0;
    return items.at(0)->data(0, PlaceCountRole).toInt();
}

bool UniverseTreeWidget::SelectPlace(int64_t placeId) {
    for (int i = 0; i < topLevelItemCount(); i++) {
        QTreeWidgetItem* universeItem = topLevelItem(i);
        if (universeItem->data(0, PlaceIdRole).toLongLong() == placeId) {
            setCurrentItem(universeItem);
            scrollToItem(universeItem);
            return true;
        }
        for (int j = 0; j < universeItem->childCount(); j++) {
            QTreeWidgetItem* child = universeItem->child(j);
            if (child->data(0, PlaceIdRole).toLongLong() == placeId) {
                universeItem->setExpanded(true);
                setCurrentItem(child);
                scrollToItem(child);
                return true;
            }
        }
    }
    return false;
}
