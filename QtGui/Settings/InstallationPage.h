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
// File: InstallationPage.h
// Started by: Hattozo
// Started on: 8/8/2025
// Description:
#pragma once
#include "SettingsPage.h"

#include <NoobWarrior/Engine.h>

#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QTreeWidget>

#include <deque>
#include <vector>

namespace NoobWarrior {
class InstallationPage : public SettingsPage {
public:
    InstallationPage(QWidget *parent = nullptr);
    void InitWidgets();
    void Refresh();

    const QString GetTitle() override;
    const QString GetDescription() override;
    const QIcon GetIcon() override;
protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
private:
    void QueueImport(const QString &path);
    void StartNextImport();
    void FinishImport(const std::optional<Engine> &engine, const QString &error);
    void RemoveSelected();
    void OpenSelectedFolder();
    void UpdateHint();
    void UpdateButtons();
    void InitSupportedTree();
    void CopySupportedHash();

    QTreeWidget *mTree;
    QTreeWidget *mSupportedTree;
    QLabel *mHintLabel;
    QLabel *mProgressLabel;
    QProgressBar *mProgressBar;
    QPushButton *mAddButton;
    QPushButton *mOpenButton;
    QPushButton *mRemoveButton;

    std::vector<Engine> mEngines;
    std::deque<QString> mPendingImports;
    bool mImporting;
    bool mDragging;
};
}
