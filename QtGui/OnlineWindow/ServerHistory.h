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
// File: ServerHistory.h
// Started by: Hattozo
// Started on: 12/31/2026
// Description: Persists favorite and recently joined servers without storing credentials.
#pragma once

#include <QJsonArray>
#include <QString>

namespace NoobWarrior::ServerHistory {
QString Link(const QString &master, const QString &room);
void Remember(const QString &target, const QString &label = {});
void Toggle(const QString &target, const QString &label);
bool Favorite(const QString &target);
QJsonArray List(bool favorites);
void Join(const QString &target);
} // namespace NoobWarrior::ServerHistory
