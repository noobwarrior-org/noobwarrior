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
// File: EmuDbNewGame.h
// Description: Wizard page for creating a playable game database (Universe + Start Place) in one step.
#pragma once
#include "TemplatePage.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace NoobWarrior {
class EmuDbNewGameIntroPage : public TemplatePage {
    Q_OBJECT
public:
    EmuDbNewGameIntroPage(QWidget *parent = nullptr);

    void SetInitialPlaceFile(const QString &filePath);

    bool validatePage() override;
    bool isComplete() const override;
    int nextId() const override;

    QString GetName() override;
    QString GetDescription() override;
    QIcon GetIcon() override;
private:
    void UpdatePathFromTitle();

    QVBoxLayout *mMainLayout { nullptr };
    QFormLayout *mFormLayout { nullptr };

    QLineEdit *mTitleEdit { nullptr };
    QLineEdit *mPathEdit { nullptr };
    QLineEdit *mPlaceFileEdit { nullptr };
    QPlainTextEdit *mDescriptionEdit { nullptr };
    QLineEdit *mImageEdit { nullptr };
    QCheckBox *mAutoRenderCheck { nullptr };
    QCheckBox *mBackupAssetsCheck { nullptr };
    QCheckBox *mMountCheck { nullptr };

    bool mPathEditedManually { false };
};
}
