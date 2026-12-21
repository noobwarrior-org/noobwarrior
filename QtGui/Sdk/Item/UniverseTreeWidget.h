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
// File: UniverseTreeWidget.h
// Started by: Hattozo
// Started on: 5/6/2026
// Description:
#pragma once
#include <NoobWarrior/EmuDb/EmuDb.h>
#include <QTreeWidget>
#include <optional>

namespace NoobWarrior {
class UniverseTreeWidget : public QTreeWidget {
    Q_OBJECT
public:
    enum Role {
        PlaceIdRole = Qt::UserRole,
        IssueRole = Qt::UserRole + 1,
        UniverseIdRole = Qt::UserRole + 2,
        PlaceCountRole = Qt::UserRole + 3
    };

    enum class Issue {
        None = 0,
        NoPlaces = 1,
        NoStartPlace = 2
    };

    UniverseTreeWidget(QWidget *parent = nullptr);
    void Populate(EmuDb* db);
    std::optional<int64_t> GetSelectedPlaceId();
    std::optional<int64_t> GetSelectedUniverseId();
    Issue GetSelectedIssue();
    int GetSelectedPlaceCount();
    bool SelectPlace(int64_t placeId);
};
}