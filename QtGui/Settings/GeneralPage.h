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
// File: GeneralPage.h
// Started by: Hattozo
// Started on: 7/24/2025
// Description:
#pragma once
#include "SettingsPage.h"

#include <QLabel>
#include <QComboBox>

namespace NoobWarrior {
class GeneralPage : public SettingsPage {
public:
    GeneralPage(QWidget *parent = nullptr);
    void InitWidgets();
    const QString GetTitle() override;
    const QString GetDescription() override;
    const QIcon GetIcon() override;
    void Deserialize(Registry* reg) override;
    void Serialize(Registry* reg) override;
private:
    QString GetThemeBase(const std::string &themeId);
    QComboBox* mTheme;
    QComboBox* mColorScheme;
    QComboBox* mEmuWebStyle;
    QComboBox* mMasterWebStyle;
    QComboBox* mMaxFps;
};
}

