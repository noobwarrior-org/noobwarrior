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
// File: ProblemsDockWidget.h
// Started by: Hattozo
// Started on: 12/21/2026
// Description: Dock listing the problems found in the focused plugin project
#pragma once
#include <NoobWarrior/PluginManifestCheck.h>

#include <QDockWidget>

#include <vector>

class QLabel;
class QStackedWidget;
class QTreeWidget;

namespace NoobWarrior {
class ProblemsDockWidget : public QDockWidget {
    Q_OBJECT
public:
    explicit ProblemsDockWidget(QWidget *parent = nullptr);

    // Null when no plugin is focused.
    void SetProblems(const std::vector<PluginProblem> *problems);
signals:
    void problemActivated(const QString &file, int line);
private:
    QStackedWidget *mPages { nullptr };
    QLabel *mEmptyLabel { nullptr };
    QTreeWidget *mTree { nullptr };
};
}
