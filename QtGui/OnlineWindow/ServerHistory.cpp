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
// File: ServerHistory.cpp
// Started by: Hattozo
// Started on: 12/31/2026
// Description: Persists favorite and recently joined servers without storing credentials.
#include "ServerHistory.h"
#include "../Application.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUrl>
#include <QUrlQuery>

namespace NoobWarrior::ServerHistory {
namespace {
constexpr int kMaxRecentEntries = 50;

QString StoragePath(bool favorites) {
    const char *filename = favorites ? "favorites.json" : "recents.json";
    return QString::fromStdString((gApp->GetCore()->GetUserDataDir() / filename).string());
}

void SaveEntries(const QString &target, const QString &label, bool favorites) {
    QJsonArray rows;
    if (!favorites || !Favorite(target)) {
        rows.append(QJsonObject {
            {"target", target},
            {"label", label.isEmpty() ? target : label},
        });
    }
    for (const QJsonValue &row : List(favorites)) {
        if (row.toObject()["target"].toString() != target)
            rows.append(row);
        if (!favorites && rows.size() >= kMaxRecentEntries)
            break;
    }

    QSaveFile file(StoragePath(favorites));
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(rows).toJson());
        file.commit();
    }
}
} // namespace

QString Link(const QString &master, const QString &room) {
    QUrl url("noobwarrior://join");
    QUrlQuery query;
    query.addQueryItem("v", "3");
    query.addQueryItem("master", master);
    query.addQueryItem("room", room);
    url.setQuery(query);
    return url.toString(QUrl::FullyEncoded);
}

QJsonArray List(bool favorites) {
    QFile file(StoragePath(favorites));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).array();
}

bool Favorite(const QString &target) {
    for (const QJsonValue &row : List(true)) {
        if (row.toObject()["target"].toString() == target)
            return true;
    }
    return false;
}

void Remember(const QString &target, const QString &label) {
    SaveEntries(target, label, false);
}

void Toggle(const QString &target, const QString &label) {
    SaveEntries(target, label, true);
}

void Join(const QString &target) {
    if (target.startsWith("noobwarrior://join?")) {
        gApp->HandleLaunchUrl(target);
        return;
    }
    const int colonPos = target.lastIndexOf(':');
    const uint16_t port = target.mid(colonPos + 1).toUShort();
    if (colonPos > 0 && port != 0)
        gApp->ConnectToServer(target.left(colonPos).toStdString(), port);
}
} // namespace NoobWarrior::ServerHistory
