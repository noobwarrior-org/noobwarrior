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
// File: ProblemsDockWidget.cpp
// Started by: Hattozo
// Started on: 12/21/2026
// Description: Dock listing the problems found in the focused plugin project
#include "ProblemsDockWidget.h"

#include <QHeaderView>
#include <QLabel>
#include <QStackedWidget>
#include <QStyle>
#include <QTreeWidget>

#include <algorithm>

using namespace NoobWarrior;

static constexpr int RoleFile = Qt::UserRole;
static constexpr int RoleLine = Qt::UserRole + 1;

ProblemsDockWidget::ProblemsDockWidget(QWidget *parent) : QDockWidget("Problems", parent) {
    setObjectName("SdkProblemsDock");
    setAllowedAreas(Qt::AllDockWidgetAreas);

    mPages = new QStackedWidget(this);
    mEmptyLabel = new QLabel(mPages);
    mEmptyLabel->setAlignment(Qt::AlignCenter);
    mEmptyLabel->setWordWrap(true);
    mEmptyLabel->setForegroundRole(QPalette::PlaceholderText);
    mPages->addWidget(mEmptyLabel);

    mTree = new QTreeWidget(mPages);
    mTree->setHeaderLabels({ "Problem", "File", "Line" });
    mTree->setRootIsDecorated(false);
    mTree->setUniformRowHeights(true);
    mTree->setAlternatingRowColors(true);
    mTree->header()->setStretchLastSection(false);
    mTree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    mTree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    mTree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    connect(mTree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item, int) {
        emit problemActivated(item->data(0, RoleFile).toString(), item->data(0, RoleLine).toInt());
    });
    mPages->addWidget(mTree);
    setWidget(mPages);

    SetProblems(nullptr);
}

void ProblemsDockWidget::SetProblems(const std::vector<PluginProblem> *problems) {
    mTree->clear();
    const std::size_t count = problems != nullptr ? problems->size() : 0;
    setWindowTitle(count > 0 ? QString("Problems (%1)").arg(count) : QString("Problems"));
    if (count == 0) {
        mEmptyLabel->setText(problems != nullptr ? "No problems found in this plugin." : "Open a plugin to see problems with its manifest and scripts.");
        mPages->setCurrentWidget(mEmptyLabel);
        return;
    }

    std::vector<PluginProblem> sorted = *problems;
    std::ranges::stable_sort(sorted, {}, &PluginProblem::Level);
    for (const PluginProblem &problem : sorted) {
        const bool isError = problem.Level == PluginProblem::Severity::Error;
        const QString message = QString::fromStdString(problem.Message);
        auto *item = new QTreeWidgetItem(mTree, { message, QString::fromStdString(problem.File), problem.Line > 0 ? QString::number(problem.Line) : QString() });
        item->setIcon(0, style()->standardIcon(isError ? QStyle::SP_MessageBoxCritical : QStyle::SP_MessageBoxWarning));
        item->setToolTip(0, QString("%1: %2").arg(isError ? "Error" : "Warning", message));
        item->setData(0, RoleFile, QString::fromStdString(problem.File));
        item->setData(0, RoleLine, problem.Line);
    }
    mPages->setCurrentWidget(mTree);
}
