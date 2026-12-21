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
// File: NewProjectWizard.cpp
// Started by: Hattozo
// Started on: 2/2/2026
// Description:
#include "ProjectWizard.h"
#include "Sdk/Project/Wizard/ProjectWizardIntroPage.h"
#include "Sdk/Project/Wizard/Template/EmuDbNewGame.h"
#include "Sdk/Project/Wizard/Template/EmuDbEmpty.h"
#include "Sdk/Project/Wizard/Template/EmuDbRobloxBackup.h"
#include "Sdk/Project/Wizard/Template/PluginEmpty.h"
#include "Sdk/Project/Wizard/Template/WipPage.h"

#include <QListWidget>
#include <QLabel>
#include <QTextEdit>
#include <QVBoxLayout>
#include <qnamespace.h>

using namespace NoobWarrior;

ProjectWizard::ProjectWizard(QWidget *parent, const QString &initialPlaceFile) : QWizard(parent) {
    setWindowTitle("New Project");
    setWizardStyle(QWizard::ClassicStyle);
    InitWidgets(initialPlaceFile);
}

void ProjectWizard::InitWidgets(const QString &initialPlaceFile) {
    auto *intro = new ProjectWizardIntroPage();
    SetPage(PageId::Intro, intro);

    auto *newGamePage = new EmuDbNewGameIntroPage();
    intro->AddTemplate(PageId::EmuDbEmptyIntro, new EmuDbEmptyIntroPage);
    intro->AddTemplate(PageId::EmuDbNewGameIntro, newGamePage);
    intro->AddTemplate(PageId::EmuDbRobloxBackupIntro, new EmuDbRobloxBackupIntroPage);
    // intro->AddTemplate(PageId::PluginEmptyIntro, new PluginEmptyIntroPage);
    intro->AddTemplate(PageId::PluginEmptyIntro, new WipPage);

    if (!initialPlaceFile.isEmpty()) {
        newGamePage->SetInitialPlaceFile(initialPlaceFile);
        setStartId(static_cast<int>(PageId::EmuDbNewGameIntro));
    }
}

void ProjectWizard::SetPage(ProjectWizard::PageId id, QWizardPage* page) {
    setPage(static_cast<int>(id), page);
}
