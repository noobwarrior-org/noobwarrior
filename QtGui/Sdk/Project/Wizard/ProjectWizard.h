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
// File: NewProjectWizard.h
// Started by: Hattozo
// Started on: 2/2/2026
// Description:
#pragma once
#include <QWizard>
#include <QWizardPage>
#include <QListWidget>
#include <QString>

namespace NoobWarrior {
class ProjectWizard : public QWizard {
    Q_OBJECT
public:
    enum class PageId {
        None,
        Intro,
        EmuDbNewGameIntro,
        EmuDbEmptyIntro,
        EmuDbRobloxBackupIntro,
        PluginEmptyIntro
    };

    ProjectWizard(QWidget *parent = nullptr, const QString &initialPlaceFile = QString());
    void SetPage(ProjectWizard::PageId id, QWizardPage* page);
private:
    void InitWidgets(const QString &initialPlaceFile);
};
}